"""Compare the native pipeline's landmarks with Google's MediaPipe reference on the same image.

Usage (from native/):
    tools/.venv/Scripts/python -I tests/compare_reference.py tests/data/pose.jpg
Requires the app to be built (build-native/VMagicAllBody.exe) and mediapipe installed in the venv.
"""
import json
import os
import subprocess
import sys
from pathlib import Path

import mediapipe as mp
import numpy as np

NATIVE = Path(__file__).resolve().parent.parent
EXE = NATIVE.parent / "build-native" / "VMagicAllBody.exe"
QT_BIN = Path(os.environ.get("QT_DIR", r"C:\Qt\6.10.3\msvc2022_64")) / "bin"
SRC = NATIVE / "models" / "src"
KEY_POSE = {0: "nose", 11: "L shoulder", 12: "R shoulder", 13: "L elbow", 14: "R elbow", 15: "L wrist",
            16: "R wrist", 23: "L hip", 24: "R hip", 25: "L knee", 26: "R knee", 27: "L ankle", 28: "R ankle"}


def native(image: Path) -> dict:
    env = dict(os.environ, PATH=f"{QT_BIN};{os.environ['PATH']}")
    out = subprocess.run([str(EXE), "--image", str(image), "--frames", "8"], capture_output=True, text=True, env=env)
    line = [l for l in out.stdout.splitlines() if l.startswith("{")]
    if not line:
        raise SystemExit(f"native run failed: {out.stdout}\n{out.stderr}")
    return json.loads(line[-1])


def reference(image: Path) -> dict:
    vision = mp.tasks.vision
    base = mp.tasks.BaseOptions
    img = mp.Image.create_from_file(str(image))
    res = {}
    with vision.PoseLandmarker.create_from_options(vision.PoseLandmarkerOptions(
            base_options=base(model_asset_path=str(SRC / "pose_landmarker_full.task")))) as lm:
        r = lm.detect(img)
        if r.pose_landmarks:
            res["pose"] = [[p.x, p.y] for p in r.pose_landmarks[0]]
            res["world"] = [[p.x, p.y, p.z] for p in r.pose_world_landmarks[0]]
    with vision.HandLandmarker.create_from_options(vision.HandLandmarkerOptions(
            base_options=base(model_asset_path=str(SRC / "hand_landmarker.task")), num_hands=2)) as lm:
        r = lm.detect(img)
        res["hands"] = [[[p.x, p.y] for p in h] for h in r.hand_landmarks]
    with vision.FaceLandmarker.create_from_options(vision.FaceLandmarkerOptions(
            base_options=base(model_asset_path=str(SRC / "face_landmarker.task")), output_face_blendshapes=True)) as lm:
        r = lm.detect(img)
        if r.face_landmarks:
            res["face"] = {i: [r.face_landmarks[0][i].x, r.face_landmarks[0][i].y] for i in (1, 33, 263, 10, 152, 13, 14, 61, 291)}
            res["blendshapes"] = {c.category_name: c.score for c in r.face_blendshapes[0]}
    return res


def main() -> int:
    image = Path(sys.argv[1]).resolve()
    n, ref = native(image), reference(image)
    w, h = n["size"]
    print(f"{image.name}: {w}x{h}, native device {n['device']}, timings {n['timingsMs']}")
    ok = True
    if "pose" in ref and "pose" in n:
        errs = []
        for i, name in KEY_POSE.items():
            a, b = np.array(n["pose"]["image"][i][:2]) * [w, h], np.array(ref["pose"][i]) * [w, h]
            errs.append(np.linalg.norm(a - b))
            print(f"  pose {name:11s} err {errs[-1]:6.1f}px  vis {n['pose']['image'][i][3]:.2f}")
        wdiff = np.abs(np.array(n["pose"]["world"])[list(KEY_POSE)] - np.array(ref["world"])[list(KEY_POSE)]).max()
        torso = np.linalg.norm((np.array(ref["pose"][11]) - np.array(ref["pose"][24])) * [w, h])
        print(f"  pose median err {np.median(errs):.1f}px ({100 * np.median(errs) / torso:.1f}% of torso), "
              f"world max diff {wdiff * 100:.1f}cm")
        ok &= np.median(errs) < 0.05 * torso
    else:
        print(f"  pose: native={'pose' in n} reference={'pose' in ref}")
        ok &= ("pose" in n) == ("pose" in ref)
    print(f"  hands: native {sum(n[k] is not None for k in ('leftHand', 'rightHand'))}, reference {len(ref['hands'])}")
    for side in ("leftHand", "rightHand"):
        if n[side] and ref["hands"]:
            nw = np.array(n[side]["image"][0][:2]) * [w, h]
            best = min(ref["hands"], key=lambda hh: np.linalg.norm(np.array(hh[0]) * [w, h] - nw))
            errs = [np.linalg.norm((np.array(n[side]["image"][i][:2]) - np.array(best[i])) * [w, h]) for i in range(21)]
            size = np.linalg.norm((np.array(best[0]) - np.array(best[9])) * [w, h])
            print(f"  {side}: median err {np.median(errs):.1f}px ({100 * np.median(errs) / size:.0f}% of palm length)")
    if "face" in n and "face" in ref:
        errs = [np.linalg.norm((np.array(p[1:]) - np.array(ref["face"][p[0]])) * [w, h]) for p in n["face"]["points"]]
        eye = np.linalg.norm((np.array(ref["face"][33]) - np.array(ref["face"][263])) * [w, h])
        print(f"  face: median err {np.median(errs):.1f}px ({100 * np.median(errs) / eye:.1f}% of eye distance)")
        if "blendshapes" in n["face"] and "blendshapes" in ref:
            names = list(ref["blendshapes"])
            diffs = {k: abs(n["face"]["blendshapes"][i] - ref["blendshapes"][k]) for i, k in enumerate(names)}
            worst = max(diffs, key=diffs.get)
            top = sorted(names, key=lambda k: -ref["blendshapes"][k])[:4]
            print(f"  blendshapes: mean diff {np.mean(list(diffs.values())):.3f}, largest {diffs[worst]:.3f} ({worst}); "
                  + ", ".join(f"{k} {ref['blendshapes'][k]:.2f}/{n['face']['blendshapes'][names.index(k)]:.2f}" for k in top))
            ok &= np.mean(list(diffs.values())) < 0.05
        else:
            print(f"  blendshapes: native={'blendshapes' in n['face']} reference={'blendshapes' in ref}")
            ok = False
    else:
        print(f"  face: native={'face' in n} reference={'face' in ref}")
    print("RESULT", "OK" if ok else "MISMATCH")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
