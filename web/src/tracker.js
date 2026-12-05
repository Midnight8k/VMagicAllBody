// MediaPipe Tasks wrapper: pose (33 pts, metric world coords), hands (21 pts each), face (blendshapes + head matrix).
import {
  FilesetResolver,
  PoseLandmarker,
  HandLandmarker,
  FaceLandmarker,
} from 'https://cdn.jsdelivr.net/npm/@mediapipe/tasks-vision@0.10.14/vision_bundle.mjs';

const WASM_ROOT = 'https://cdn.jsdelivr.net/npm/@mediapipe/tasks-vision@0.10.14/wasm';
const MODEL_ROOT = 'https://storage.googleapis.com/mediapipe-models';

export const MODELS = {
  pose: {
    lite: `${MODEL_ROOT}/pose_landmarker/pose_landmarker_lite/float16/1/pose_landmarker_lite.task`,
    full: `${MODEL_ROOT}/pose_landmarker/pose_landmarker_full/float16/1/pose_landmarker_full.task`,
    heavy: `${MODEL_ROOT}/pose_landmarker/pose_landmarker_heavy/float16/1/pose_landmarker_heavy.task`,
  },
  hand: `${MODEL_ROOT}/hand_landmarker/hand_landmarker/float16/1/hand_landmarker.task`,
  face: `${MODEL_ROOT}/face_landmarker/face_landmarker/float16/1/face_landmarker.task`,
};

export class Tracker {
  constructor() {
    this.pose = null;
    this.hand = null;
    this.face = null;
    this.delegate = null;
    this.frame = 0;
    this.last = { hands: null, face: null };
  }

  get ready() {
    return !!(this.pose && this.hand && this.face);
  }

  async init({ poseModel = 'full', onStatus = () => {} } = {}) {
    onStatus('Loading MediaPipe runtime…');
    const fileset = await FilesetResolver.forVisionTasks(WASM_ROOT);

    const create = async (Cls, label, options) => {
      onStatus(`Loading ${label} model…`);
      for (const delegate of ['GPU', 'CPU']) {
        try {
          const task = await Cls.createFromOptions(fileset, {
            ...options,
            baseOptions: { ...options.baseOptions, delegate },
          });
          this.delegate ??= delegate;
          return task;
        } catch (e) {
          console.warn(`${label} landmarker failed on ${delegate}`, e);
          if (delegate === 'CPU') throw e;
        }
      }
    };

    this.pose = await create(PoseLandmarker, 'pose', {
      baseOptions: { modelAssetPath: MODELS.pose[poseModel] ?? MODELS.pose.full },
      runningMode: 'VIDEO',
      numPoses: 1,
      minPoseDetectionConfidence: 0.5,
      minPosePresenceConfidence: 0.5,
      minTrackingConfidence: 0.5,
    });
    this.hand = await create(HandLandmarker, 'hand', {
      baseOptions: { modelAssetPath: MODELS.hand },
      runningMode: 'VIDEO',
      numHands: 2,
      minHandDetectionConfidence: 0.5,
      minHandPresenceConfidence: 0.5,
      minTrackingConfidence: 0.5,
    });
    this.face = await create(FaceLandmarker, 'face', {
      baseOptions: { modelAssetPath: MODELS.face },
      runningMode: 'VIDEO',
      numFaces: 1,
      outputFaceBlendshapes: true,
      outputFacialTransformationMatrixes: true,
    });
    onStatus(`Models ready (${this.delegate})`);
  }

  /**
   * Run the models on the current video frame.
   * stagger: hands on even frames, face on odd frames (like VMagicMirror's LR frame-skip), pose every frame.
   */
  detect(source, tMs, { hands = true, face = true, stagger = false } = {}) {
    this.frame++;
    const timings = {};
    let t0 = performance.now();
    const pose = this.pose.detectForVideo(source, tMs);
    timings.pose = performance.now() - t0;

    const doHands = hands && (!stagger || this.frame % 2 === 0);
    const doFace = face && (!stagger || this.frame % 2 === 1);

    if (doHands) {
      t0 = performance.now();
      this.last.hands = this.hand.detectForVideo(source, tMs);
      timings.hands = performance.now() - t0;
    } else if (!hands) this.last.hands = null;

    if (doFace) {
      t0 = performance.now();
      this.last.face = this.face.detectForVideo(source, tMs);
      timings.face = performance.now() - t0;
    } else if (!face) this.last.face = null;

    return { pose, hands: this.last.hands, face: this.last.face, timings };
  }

  close() {
    this.pose?.close();
    this.hand?.close();
    this.face?.close();
    this.pose = this.hand = this.face = null;
  }
}
