// Solver self-test: builds synthetic MediaPipe results from the avatar's own skeleton
// (so the expected answer is known), runs the solver, and checks the resulting pose.
// This verifies the solver's internal conventions; it cannot verify MediaPipe's real output.
import * as THREE from 'three';
import { AvatarSolver, FINGER_DEFS } from './solver.js';

const POSE_BONES = {
  11: 'leftUpperArm', 12: 'rightUpperArm', 13: 'leftLowerArm', 14: 'rightLowerArm',
  15: 'leftHand', 16: 'rightHand', 17: 'leftLittleProximal', 18: 'rightLittleProximal',
  19: 'leftIndexProximal', 20: 'rightIndexProximal', 21: 'leftThumbProximal', 22: 'rightThumbProximal',
  23: 'leftUpperLeg', 24: 'rightUpperLeg', 25: 'leftLowerLeg', 26: 'rightLowerLeg',
  27: 'leftFoot', 28: 'rightFoot', 31: 'leftToes', 32: 'rightToes',
};

const BASE_OPTS = { mirror: false, hands: true, face: true, legs: true, moveRoot: true, ground: true };

function freshSolver(vrm) {
  vrm.humanoid.resetNormalizedPose();
  vrm.scene.updateMatrixWorld(true);
  return new AvatarSolver(vrm);
}

/** Canonical (avatar-space) rest positions of every bone, relative to the hip centre. */
function captureRest(solver) {
  const P = {};
  const names = new Set([...Object.values(POSE_BONES), 'head']);
  for (const s of ['left', 'right']) {
    names.add(`${s}Hand`);
    for (const f of FINGER_DEFS) for (const seg of f.segs) names.add(`${s}${f.name}${seg}`);
  }
  const hipC = solver.node('leftUpperLeg').getWorldPosition(new THREE.Vector3())
    .add(solver.node('rightUpperLeg').getWorldPosition(new THREE.Vector3())).multiplyScalar(0.5);
  for (const n of names) {
    const node = solver.node(n);
    if (node) P[n] = node.getWorldPosition(new THREE.Vector3()).sub(hipC).applyQuaternion(solver.basisQInv);
  }
  return P;
}

const toMP = (c) => ({ x: c.x, y: -c.y, z: -c.z, visibility: 1 });
const toImg = (c) => ({ x: 0.5 + c.x * 0.25, y: 0.55 - c.y * 0.25, z: 0, visibility: 1 });

function buildResults(P) {
  const nose = P.head.clone().add(new THREE.Vector3(0, 0.05, 0.1));
  const pts = Array.from({ length: 33 }, () => nose.clone());
  for (const [i, n] of Object.entries(POSE_BONES)) if (P[n]) pts[i] = P[n].clone();
  if (!P.leftToes) pts[31] = P.leftFoot.clone().add(new THREE.Vector3(0, -0.07, 0.12));
  if (!P.rightToes) pts[32] = P.rightFoot.clone().add(new THREE.Vector3(0, -0.07, 0.12));
  pts[29] = P.leftFoot.clone().add(new THREE.Vector3(0, -0.07, -0.04));
  pts[30] = P.rightFoot.clone().add(new THREE.Vector3(0, -0.07, -0.04));

  const hands = { landmarks: [], worldLandmarks: [], handedness: [] };
  for (const s of ['left', 'right']) {
    const h = new Array(21);
    const wrist = P[`${s}Hand`];
    h[0] = wrist;
    for (const f of FINGER_DEFS) {
      const [a, b, c] = f.segs.map((seg) => P[`${s}${f.name}${seg}`]);
      if (!a || !b || !c) return { pose: null, hands: null };
      h[f.lm[0]] = a;
      h[f.lm[1]] = b;
      h[f.lm[2]] = c;
      h[f.lm[3]] = c.clone().add(c.clone().sub(b).multiplyScalar(0.8));
    }
    hands.worldLandmarks.push(h.map((p) => toMP(p.clone().sub(wrist))));
    hands.landmarks.push(h.map(toImg));
    hands.handedness.push([{ categoryName: s === 'left' ? 'Right' : 'Left', score: 1 }]);
  }

  return {
    pose: { worldLandmarks: [pts.map(toMP)], landmarks: [pts.map(toImg)] },
    hands,
    face: null,
    width: 1280,
    height: 720,
  };
}

function run(vrm, solver, res, opts) {
  for (let i = 0; i < 30; i++) solver.solve(res, 1 / 30, opts);
  solver.tick(10);
  vrm.scene.updateMatrixWorld(true);
}

function maxBoneAngle(solver) {
  let worst = { name: '', deg: 0 };
  for (const b of Object.values(solver.bones)) {
    const deg = THREE.MathUtils.radToDeg(2 * Math.acos(Math.min(1, Math.abs(b.node.quaternion.w))));
    if (deg > worst.deg) worst = { name: b.name, deg };
  }
  return worst;
}

function boneDir(solver, from, to) {
  const a = solver.node(from).getWorldPosition(new THREE.Vector3());
  const b = solver.node(to).getWorldPosition(new THREE.Vector3());
  return b.sub(a).normalize();
}

export function runSelfTest(vrm) {
  const out = [];
  const check = (name, pass, detail) => out.push({ name, pass, detail });
  try {
    let solver = freshSolver(vrm);
    const rest = captureRest(solver);
    const clone = () => Object.fromEntries(Object.entries(rest).map(([k, v]) => [k, v.clone()]));
    if (!buildResults(rest).pose) throw new Error('avatar is missing finger bones; test needs a full humanoid');

    // 1. Rest pose in -> rest pose out
    for (const mirror of [false, true]) {
      solver = freshSolver(vrm);
      run(vrm, solver, buildResults(rest), { ...BASE_OPTS, mirror });
      const w = maxBoneAngle(solver);
      check(`rest pose stays at rest (mirror ${mirror ? 'on' : 'off'})`, w.deg < 3, `max ${w.deg.toFixed(2)}° on ${w.name}`);
    }

    // 2. Person's left forearm points at the camera
    const fore = clone();
    const len = rest.leftHand.distanceTo(rest.leftLowerArm);
    fore.leftHand = fore.leftLowerArm.clone().add(new THREE.Vector3(0, 0, len));
    const shift = fore.leftHand.clone().sub(rest.leftHand);
    for (const k of Object.keys(fore)) if (k.startsWith('left') && /Thumb|Index|Middle|Ring|Little/.test(k)) fore[k].add(shift);
    for (const [mirror, side] of [[false, 'left'], [true, 'right']]) {
      solver = freshSolver(vrm);
      run(vrm, solver, buildResults(fore), { ...BASE_OPTS, mirror });
      const d = boneDir(solver, `${side}LowerArm`, `${side}Hand`).dot(solver.fwd);
      const other = side === 'left' ? 'right' : 'left';
      const o = boneDir(solver, `${other}LowerArm`, `${other}Hand`).dot(solver.fwd);
      check(`forearm forward drives avatar ${side} arm (mirror ${mirror ? 'on' : 'off'})`, d > 0.95 && Math.abs(o) < 0.2, `dot(fwd) ${side}=${d.toFixed(3)} ${other}=${o.toFixed(3)}`);
      const n = boneDir(solver, `${side}UpperArm`, `${side}LowerArm`).dot(side === 'left' ? solver.left : solver.left.clone().negate());
      check(`  upper ${side} arm stays sideways`, n > 0.95, `dot=${n.toFixed(3)}`);
    }

    // 3. Arms raised overhead
    const up = clone();
    for (const s of ['left', 'right']) {
      const sh = rest[`${s}UpperArm`];
      const ua = rest[`${s}LowerArm`].distanceTo(sh);
      const fa = rest[`${s}Hand`].distanceTo(rest[`${s}LowerArm`]);
      up[`${s}LowerArm`] = sh.clone().add(new THREE.Vector3(0, ua, 0));
      const newHand = sh.clone().add(new THREE.Vector3(0, ua + fa, 0));
      const delta = newHand.clone().sub(rest[`${s}Hand`]);
      up[`${s}Hand`] = newHand;
      for (const k of Object.keys(up)) if (k.startsWith(s) && /Thumb|Index|Middle|Ring|Little/.test(k)) up[k] = rest[k].clone().add(delta);
    }
    solver = freshSolver(vrm);
    run(vrm, solver, buildResults(up), BASE_OPTS);
    const ud = boneDir(solver, 'leftUpperArm', 'leftLowerArm').dot(solver.up);
    check('arms overhead', ud > 0.95, `dot(up)=${ud.toFixed(3)}`);

    // 4. Left knee bent (shin swings back), feet kept on floor
    const knee = clone();
    const shin = rest.leftFoot.distanceTo(rest.leftLowerLeg);
    // ankle exactly 45° behind the knee (rest shins are not always vertical)
    const newFoot = rest.leftLowerLeg.clone().add(new THREE.Vector3(0, -shin * Math.SQRT1_2, -shin * Math.SQRT1_2));
    const footDelta = newFoot.clone().sub(rest.leftFoot);
    knee.leftFoot.add(footDelta);
    if (knee.leftToes) knee.leftToes.add(footDelta);
    solver = freshSolver(vrm);
    run(vrm, solver, buildResults(knee), BASE_OPTS);
    const kd = boneDir(solver, 'leftLowerLeg', 'leftFoot').dot(solver.fwd);
    check('knee bends backward 45°', Math.abs(kd + Math.SQRT1_2) < 0.02, `shin dot(fwd)=${kd.toFixed(3)} (expect -0.707)`);
    const minUp = Math.min(...solver.footNames.map((n) => solver.node(n).getWorldPosition(new THREE.Vector3()).dot(solver.up)));
    check('  grounding keeps lowest foot on floor', Math.abs(minUp - solver.restFootMin) < 0.01, `error ${((minUp - solver.restFootMin) * 100).toFixed(2)} cm`);

    // 5. Left index finger curled toward the palm
    const curl = clone();
    const a = rest.leftIndexProximal;
    const l1 = rest.leftIndexIntermediate.distanceTo(a);
    const l2 = rest.leftIndexDistal.distanceTo(rest.leftIndexIntermediate);
    curl.leftIndexIntermediate = a.clone().add(new THREE.Vector3(0, -l1, 0));
    curl.leftIndexDistal = curl.leftIndexIntermediate.clone().add(new THREE.Vector3(0, -l2, 0));
    solver = freshSolver(vrm);
    run(vrm, solver, buildResults(curl), BASE_OPTS);
    const fd = boneDir(solver, 'leftIndexProximal', 'leftIndexIntermediate').dot(solver.up);
    check('index finger curls toward palm', fd < -0.9, `dot(up)=${fd.toFixed(3)}`);
  } catch (e) {
    check('test harness', false, e.message);
  } finally {
    vrm.humanoid.resetNormalizedPose();
  }
  const passed = out.filter((r) => r.pass).length;
  const text = out.map((r) => `${r.pass ? 'PASS' : 'FAIL'}  ${r.name}\n      ${r.detail}`).join('\n') + `\n${passed}/${out.length} passed`;
  return { passed, total: out.length, results: out, text };
}
