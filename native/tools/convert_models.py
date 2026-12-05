"""Convert MediaPipe .tflite models into ONNX models for the native app.

Usage (from native/):
    tools/.venv/Scripts/python -I tools/convert_models.py

Inputs : models/src/*.tflite  (from https://storage.googleapis.com/mediapipe-assets/), plus the palm
         detector, extracted from models/src/hand_landmarker.task, and the face mesh and blendshape
         models, extracted from models/src/face_landmarker.task
Outputs: models/*.onnx and models/models.json (input/output names + shapes)

Two tf2onnx 1.16 / TF 2.17 workarounds live here:
  * The TFLite interpreter is only used by tf2onnx to refine tensor shapes, and it hard-crashes
    (access violation) on these models on Windows. We make it raise, so tf2onnx falls back to the
    static flatbuffer shapes.
  * pose_detection.tflite stores weights as *sparse* fp16 tensors followed by DENSIFY -> DEQUANTIZE.
    tf2onnx cannot read sparse constants nor convert DENSIFY, so we decode the sparse tensors to
    dense arrays ourselves and register DENSIFY as Identity.
"""
import json
import sys
from pathlib import Path

import numpy as np
import onnx
import onnxruntime as ort
import tensorflow as tf
import tf2onnx
from tf2onnx import tflite_utils
from tf2onnx.handler import tfl_op
from tf2onnx.tflite.Int32Vector import Int32Vector
from tf2onnx.tflite.Model import Model
from tf2onnx.tflite.SparseIndexVector import SparseIndexVector
from tf2onnx.tflite.TensorType import TensorType
from tf2onnx.tflite.Uint16Vector import Uint16Vector
from tf2onnx.tflite.Uint8Vector import Uint8Vector

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "models" / "src"
OUT = ROOT / "models"

# (source tflite, output onnx)
JOBS = [
    ("pose_detection.tflite", "pose_detector.onnx"),
    ("pose_landmark_lite.tflite", "pose_landmarks_lite.onnx"),
    ("pose_landmark_full.tflite", "pose_landmarks_full.onnx"),
    ("pose_landmark_heavy.tflite", "pose_landmarks_heavy.onnx"),
    ("hand_landmark_full.tflite", "hand_landmarks.onnx"),
    # Palm detector for Seated mode: finds hands without the body pose (taken from hand_landmarker.task).
    ("palm_detection_full.tflite", "palm_detector.onnx"),
    # Face mesh with irises (478 points) and the blendshape model that reads it (52 ARKit-style face
    # expression scores), both from face_landmarker.task. Unlike the older "with_attention" model they
    # use only standard ops.
    ("face_landmarks_detector.tflite", "face_landmarks.onnx"),
    ("face_blendshapes.tflite", "face_blendshapes.onnx"),
]


# --------------------------------------------------------------------------- workaround 1
class _NoInterpreter:
    def __init__(self, *args, **kwargs):
        raise RuntimeError("TFLite interpreter disabled; using flatbuffer shapes")


tf.lite.Interpreter = _NoInterpreter


# --------------------------------------------------------------------------- workaround 2
@tfl_op("TFL_DENSIFY", tf_op="Identity")
class TflDensify:
    @classmethod
    def to_tf(cls, ctx, node, **kwargs):
        pass


_NP_TYPES = {TensorType.FLOAT32: np.float32, TensorType.FLOAT16: np.float16, TensorType.INT8: np.int8,
             TensorType.UINT8: np.uint8, TensorType.INT32: np.int32}


def _index_vector(kind, table):
    cls = {SparseIndexVector.Int32Vector: Int32Vector, SparseIndexVector.Uint16Vector: Uint16Vector,
           SparseIndexVector.Uint8Vector: Uint8Vector}[kind]
    vec = cls()
    vec.Init(table.Bytes, table.Pos)
    return vec.ValuesAsNumpy().astype(np.int64)


def _densify(tensor, raw: bytes) -> np.ndarray:
    """Decode a TFLite sparse tensor (DENSE / SPARSE_CSR dims, identity traversal, no blocks)."""
    sp = tensor.Sparsity()
    shape = tensor.ShapeAsNumpy().tolist()
    order = sp.TraversalOrderAsNumpy().tolist()
    if order != list(range(len(shape))) or sp.BlockMapLength():
        raise NotImplementedError("block-sparse / permuted sparse tensors are not supported")
    values = np.frombuffer(raw, dtype=_NP_TYPES[tensor.Type()])
    dense = np.zeros(int(np.prod(shape)), dtype=values.dtype)
    dims = [sp.DimMetadata(i) for i in range(sp.DimMetadataLength())]
    meta = []
    for d in dims:
        if d.Format() == 0:  # DENSE
            meta.append(("dense", d.DenseSize(), None, None))
        else:  # SPARSE_CSR
            meta.append(("csr", None, _index_vector(d.ArraySegmentsType(), d.ArraySegments()),
                         _index_vector(d.ArrayIndicesType(), d.ArrayIndices())))
    strides = np.cumprod([1] + shape[::-1][:-1])[::-1]
    cursor = 0
    coords = [0] * len(shape)

    def populate(level, prev_idx):
        nonlocal cursor
        if level == len(shape):
            dense[int(np.dot(coords, strides))] = values[cursor]
            cursor += 1
            return
        kind, size, segs, idxs = meta[level]
        if kind == "dense":
            for i in range(size):
                coords[level] = i
                populate(level + 1, prev_idx * size + i)
        else:
            for i in range(segs[prev_idx], segs[prev_idx + 1]):
                coords[level] = int(idxs[i])
                populate(level + 1, i)

    populate(0, 0)
    if cursor != len(values):
        raise ValueError(f"sparse decode consumed {cursor} of {len(values)} values")
    return dense.reshape(shape)


_dense_by_content: dict[bytes, np.ndarray] = {}
_make_ndarray = tflite_utils.tensor_util.MakeNdarray


class _TensorUtilShim:
    """Stands in for tensor_util inside tflite_utils so sparse constants come back dense."""

    def __getattr__(self, item):
        return getattr(_real_tensor_util, item)

    @staticmethod
    def MakeNdarray(t):  # noqa: N802 (TF naming)
        dense = _dense_by_content.get(t.tensor_content)
        return dense if dense is not None else _make_ndarray(t)


_real_tensor_util = tflite_utils.tensor_util
tflite_utils.tensor_util = _TensorUtilShim()


def register_sparse_tensors(path: Path) -> int:
    buf = bytearray(path.read_bytes())
    model = Model.GetRootAsModel(buf, 0)
    count = 0
    for gi in range(model.SubgraphsLength()):
        g = model.Subgraphs(gi)
        for ti in range(g.TensorsLength()):
            t = g.Tensors(ti)
            if t.Sparsity() is None:
                continue
            b = model.Buffers(t.Buffer())
            if b.DataIsNone():
                continue
            raw = b.DataAsNumpy().tobytes()
            dense = _densify(t, raw)
            # tf2onnx builds the TensorProto with tensor_content = raw bytes and the declared (dense) shape.
            _dense_by_content[raw] = dense
            count += 1
    return count


# --------------------------------------------------------------------------- conversion
def describe(model_path: Path) -> dict:
    sess = ort.InferenceSession(str(model_path), providers=["CPUExecutionProvider"])
    info = {
        "inputs": [{"name": i.name, "shape": i.shape, "type": i.type} for i in sess.get_inputs()],
        "outputs": [{"name": o.name, "shape": o.shape, "type": o.type} for o in sess.get_outputs()],
    }
    feeds = {}
    rng = np.random.default_rng(0)
    for i in sess.get_inputs():
        shape = [d if isinstance(d, int) and d > 0 else 1 for d in i.shape]
        # Random rather than constant: the blendshape model normalizes its points by their spread.
        feeds[i.name] = rng.uniform(0.0, 1.0, shape).astype(np.float32)
    outs = sess.run(None, feeds)
    info["smoke"] = [{"shape": list(o.shape), "min": float(np.min(o)), "max": float(np.max(o))} for o in outs]
    return info


def extract(bundle_name: str, member: str, dst_name: str) -> None:
    """Copies one model out of a MediaPipe .task bundle (a zip), unless an identical copy is already there."""
    import zipfile

    dst = SRC / dst_name
    bundle = SRC / bundle_name
    if not bundle.exists():
        return
    with zipfile.ZipFile(bundle) as z:
        data = z.read(member)
    if dst.exists() and dst.read_bytes() == data:
        return
    dst.write_bytes(data)
    print(f"extracted {dst.name} from {bundle.name}", flush=True)


def extract_bundled_models() -> None:
    extract("hand_landmarker.task", "hand_detector.tflite", "palm_detection_full.tflite")
    extract("face_landmarker.task", "face_landmarks_detector.tflite", "face_landmarks_detector.tflite")
    extract("face_landmarker.task", "face_blendshapes.tflite", "face_blendshapes.tflite")


def main() -> int:
    extract_bundled_models()
    report = {}
    for src_name, out_name in JOBS:
        src = SRC / src_name
        if not src.exists():
            print(f"missing {src}", file=sys.stderr)
            return 1
        sparse = register_sparse_tensors(src)
        dst = OUT / out_name
        print(f"converting {src_name} -> {dst.name} (sparse tensors densified: {sparse})", flush=True)
        model_proto, _ = tf2onnx.convert.from_tflite(str(src), opset=17, output_path=str(dst))
        onnx.checker.check_model(model_proto)
        report[out_name] = describe(dst)
        print(json.dumps(report[out_name]), flush=True)
    (OUT / "models.json").write_text(json.dumps(report, indent=1))
    print("done")
    return 0


if __name__ == "__main__":
    sys.exit(main())
