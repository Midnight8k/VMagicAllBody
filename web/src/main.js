import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { VRMLoaderPlugin, VRMUtils } from '@pixiv/three-vrm';
import { Tracker } from './tracker.js';
import { AvatarSolver } from './solver.js';
import { drawOverlay } from './overlay.js';
import { runSelfTest } from './selftest.js';

const SAMPLE_VRM =
  'https://cdn.jsdelivr.net/gh/pixiv/three-vrm@v3.1.0/packages/three-vrm/examples/models/VRM1_Constraint_Twist_Sample.vrm';

const $ = (id) => document.getElementById(id);
const ui = {
  viewport: $('viewport'),
  vrmFile: $('vrmFile'),
  sampleBtn: $('sampleBtn'),
  avatarName: $('avatarName'),
  cameraSelect: $('cameraSelect'),
  startBtn: $('startBtn'),
  stopBtn: $('stopBtn'),
  videoFile: $('videoFile'),
  preview: $('preview'),
  video: $('video'),
  overlay: $('overlay'),
  calibrateBtn: $('calibrateBtn'),
  bgColor: $('bgColor'),
  smoothing: $('optSmoothing'),
  poseModel: $('optPoseModel'),
  gates: $('gates'),
  status: $('status'),
  selfTestBtn: $('selfTestBtn'),
  testOut: $('testOut'),
};

const opt = () => ({
  mirror: $('optMirror').checked,
  hands: $('optHands').checked,
  face: $('optFace').checked,
  legs: $('optLegs').checked,
  moveRoot: $('optMoveRoot').checked,
  ground: $('optGround').checked,
  stagger: $('optStagger').checked,
});

// ---------------------------------------------------------------- scene
const renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
renderer.setPixelRatio(window.devicePixelRatio);
renderer.outputColorSpace = THREE.SRGBColorSpace;
ui.viewport.appendChild(renderer.domElement);

const scene = new THREE.Scene();
scene.background = new THREE.Color(ui.bgColor.value);

const camera = new THREE.PerspectiveCamera(30, 1, 0.1, 50);
camera.position.set(0, 1.25, 4.2);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 0.95, 0);
controls.update();

scene.add(new THREE.HemisphereLight(0xffffff, 0x444455, 1.6));
const sun = new THREE.DirectionalLight(0xffffff, 1.8);
sun.position.set(1, 2, 2);
scene.add(sun);
const grid = new THREE.GridHelper(6, 24, 0x3a3f49, 0x2a2e36);
scene.add(grid);

function resize() {
  const { clientWidth: w, clientHeight: h } = ui.viewport;
  renderer.setSize(w, h, false);
  camera.aspect = w / Math.max(h, 1);
  camera.updateProjectionMatrix();
}
new ResizeObserver(resize).observe(ui.viewport);
resize();

// ---------------------------------------------------------------- state
const state = {
  vrm: null,
  solver: null,
  tracker: new Tracker(),
  trackerModel: null,
  running: false,
  stream: null,
  lastVideoTime: -1,
  lastSolveT: performance.now(),
  lastResults: null,
  fps: 0,
  frames: 0,
  fpsT: performance.now(),
  timings: {},
};
window.app = state;

function setStatus(text) {
  ui.status.textContent = text;
}

// ---------------------------------------------------------------- VRM loading
const loader = new GLTFLoader();
loader.register((parser) => new VRMLoaderPlugin(parser));

async function loadVRM(url, label) {
  setStatus(`Loading ${label}…`);
  try {
    const gltf = await loader.loadAsync(url);
    const vrm = gltf.userData.vrm;
    if (!vrm) throw new Error('File is not a VRM');
    VRMUtils.removeUnnecessaryVertices(gltf.scene);
    if (VRMUtils.combineSkeletons) VRMUtils.combineSkeletons(gltf.scene);
    VRMUtils.rotateVRM0(vrm);
    vrm.scene.traverse((o) => (o.frustumCulled = false));

    if (state.vrm) {
      scene.remove(state.vrm.scene);
      VRMUtils.deepDispose(state.vrm.scene);
    }
    scene.add(vrm.scene);
    if (vrm.lookAt) vrm.lookAt.target = camera;
    state.vrm = vrm;
    state.solver = new AvatarSolver(vrm);
    state.solver.setSmoothing(parseFloat(ui.smoothing.value));
    const meta = vrm.meta;
    ui.avatarName.textContent = `${meta?.name ?? meta?.title ?? label} (VRM ${meta?.metaVersion ?? '?'})`;
    setStatus(`Loaded ${label}`);
  } catch (e) {
    console.error(e);
    setStatus(`Failed to load avatar: ${e.message}`);
  }
}

function loadVRMFile(file) {
  const url = URL.createObjectURL(file);
  loadVRM(url, file.name).finally(() => URL.revokeObjectURL(url));
}

ui.vrmFile.addEventListener('change', () => ui.vrmFile.files[0] && loadVRMFile(ui.vrmFile.files[0]));
ui.sampleBtn.addEventListener('click', () => loadVRM(SAMPLE_VRM, 'sample avatar'));

ui.viewport.addEventListener('dragover', (e) => {
  e.preventDefault();
  ui.viewport.classList.add('dragging');
});
ui.viewport.addEventListener('dragleave', () => ui.viewport.classList.remove('dragging'));
ui.viewport.addEventListener('drop', (e) => {
  e.preventDefault();
  ui.viewport.classList.remove('dragging');
  const file = [...e.dataTransfer.files].find((f) => f.name.toLowerCase().endsWith('.vrm'));
  if (file) loadVRMFile(file);
});

// ---------------------------------------------------------------- camera / video
async function ensureTracker() {
  const model = ui.poseModel.value;
  if (state.tracker.ready && state.trackerModel === model) return;
  if (state.tracker.ready) state.tracker.close();
  await state.tracker.init({ poseModel: model, onStatus: setStatus });
  state.trackerModel = model;
}

async function listCameras() {
  const devices = await navigator.mediaDevices.enumerateDevices();
  const cams = devices.filter((d) => d.kind === 'videoinput');
  const current = ui.cameraSelect.value;
  ui.cameraSelect.innerHTML = '<option value="">Default camera</option>';
  cams.forEach((c, i) => {
    const o = document.createElement('option');
    o.value = c.deviceId;
    o.textContent = c.label || `Camera ${i + 1}`;
    ui.cameraSelect.appendChild(o);
  });
  ui.cameraSelect.value = current;
}

function stopSource() {
  state.running = false;
  state.stream?.getTracks().forEach((t) => t.stop());
  state.stream = null;
  ui.video.pause();
  ui.video.removeAttribute('src');
  ui.video.srcObject = null;
  ui.stopBtn.disabled = true;
  ui.startBtn.disabled = false;
}

async function startWebcam() {
  try {
    ui.startBtn.disabled = true;
    stopSource();
    ui.startBtn.disabled = true;
    const deviceId = ui.cameraSelect.value;
    state.stream = await navigator.mediaDevices.getUserMedia({
      video: { width: { ideal: 1280 }, height: { ideal: 720 }, frameRate: { ideal: 30 }, ...(deviceId ? { deviceId: { exact: deviceId } } : {}) },
      audio: false,
    });
    ui.video.srcObject = state.stream;
    await ui.video.play();
    listCameras().catch(() => {});
    await ensureTracker();
    beginTracking();
  } catch (e) {
    console.error(e);
    setStatus(`Camera error: ${e.message}`);
    stopSource();
  }
}

async function startVideoFile(file) {
  try {
    stopSource();
    ui.video.src = URL.createObjectURL(file);
    ui.video.loop = true;
    await ui.video.play();
    await ensureTracker();
    beginTracking();
  } catch (e) {
    console.error(e);
    setStatus(`Video error: ${e.message}`);
    stopSource();
  }
}

function beginTracking() {
  state.running = true;
  state.lastVideoTime = -1;
  ui.stopBtn.disabled = false;
  ui.startBtn.disabled = true;
  state.solver?.calibrate();
}

ui.startBtn.addEventListener('click', startWebcam);
ui.stopBtn.addEventListener('click', stopSource);
ui.videoFile.addEventListener('change', () => ui.videoFile.files[0] && startVideoFile(ui.videoFile.files[0]));
ui.cameraSelect.addEventListener('change', () => state.stream && startWebcam());
ui.poseModel.addEventListener('change', async () => {
  if (!state.running) return;
  state.running = false;
  await ensureTracker();
  state.running = true;
});

// ---------------------------------------------------------------- options
ui.calibrateBtn.addEventListener('click', () => state.solver?.calibrate());
ui.smoothing.addEventListener('input', () => state.solver?.setSmoothing(parseFloat(ui.smoothing.value)));
ui.bgColor.addEventListener('input', () => scene.background.set(ui.bgColor.value));
const syncMirror = () => ui.preview.classList.toggle('mirrored', $('optMirror').checked);
$('optMirror').addEventListener('change', syncMirror);
syncMirror();

ui.selfTestBtn.addEventListener('click', () => {
  if (!state.vrm) {
    ui.testOut.textContent = 'Load an avatar first.';
    return;
  }
  const wasRunning = state.running;
  state.running = false;
  try {
    const report = runSelfTest(state.vrm);
    ui.testOut.textContent = report.text;
    console.log(report);
  } finally {
    state.solver = new AvatarSolver(state.vrm);
    state.solver.setSmoothing(parseFloat(ui.smoothing.value));
    state.running = wasRunning;
  }
});

// ---------------------------------------------------------------- loop
const gateLabels = {
  torso: 'Torso', head: 'Head', leftArm: 'L arm', rightArm: 'R arm', leftHand: 'L hand', rightHand: 'R hand',
  leftFingers: 'L fingers', rightFingers: 'R fingers', leftLeg: 'L leg', rightLeg: 'R leg',
};
const gateEls = Object.fromEntries(
  Object.entries(gateLabels).map(([k, label]) => {
    const el = document.createElement('span');
    el.className = 'gate';
    el.textContent = label;
    ui.gates.appendChild(el);
    return [k, el];
  }),
);

const clock = new THREE.Clock();
let uiT = 0;

renderer.setAnimationLoop(() => {
  const dt = Math.min(clock.getDelta(), 0.1);
  const now = performance.now();
  const o = opt();

  if (state.solver) {
    const video = ui.video;
    if (state.running && state.tracker.ready && video.readyState >= 2 && video.currentTime !== state.lastVideoTime) {
      state.lastVideoTime = video.currentTime;
      const res = state.tracker.detect(video, now, o);
      res.width = video.videoWidth;
      res.height = video.videoHeight;
      state.timings = res.timings;
      state.solver.solve(res, (now - state.lastSolveT) / 1000, o);
      state.lastSolveT = now;
      state.lastResults = res;
      state.frames++;
      drawOverlay(ui.overlay, video, res);
    } else if (!state.running) {
      state.solver.solve(null, dt, o);
      state.lastSolveT = now;
    }
    state.solver.tick(dt);
  }
  state.vrm?.update(dt);
  renderer.render(scene, camera);

  if (now - state.fpsT > 500) {
    state.fps = (state.frames * 1000) / (now - state.fpsT);
    state.frames = 0;
    state.fpsT = now;
  }
  uiT += dt;
  if (uiT > 0.2 && state.solver) {
    uiT = 0;
    const w = state.solver.gateWeights();
    for (const [k, el] of Object.entries(gateEls)) el.style.setProperty('--w', `${Math.round((w[k] ?? 0) * 100)}%`);
    if (state.running) {
      const t = state.timings;
      const f = (v) => (v === undefined ? '  -' : v.toFixed(1).padStart(5));
      setStatus(
        `tracking ${state.fps.toFixed(0)} fps  (${state.tracker.delegate})\n` +
          `pose ${f(t.pose)} ms  hands ${f(t.hands)} ms  face ${f(t.face)} ms`,
      );
    }
  }
});

if (!navigator.mediaDevices?.getUserMedia) {
  setStatus('Camera API unavailable: open this page over http://localhost or https.');
  ui.startBtn.disabled = true;
}

loadVRM(SAMPLE_VRM, 'sample avatar');
