// Retargets MediaPipe landmarks onto a VRM's normalized humanoid rig.
//
// Conventions
//  - "Canonical" avatar space: +X = avatar's left, +Y = up, +Z = avatar forward (toward the camera).
//    It is measured from the loaded model's rest pose, so VRM0 / VRM1 / rotated scenes all work.
//  - MediaPipe world landmarks: x = image right, y = down, z = away from camera (metres).
//    Person faces the camera, so image-right is the person's left  =>  canonical = (x, -y, -z).
//  - Mirror mode: the user's right side drives the avatar's left side (x negated, L/R swapped).
//  - Normalized VRM bones have identity rest rotations, so every bone is solved as a world-space
//    delta applied on top of its parent's current world rotation.
//
// Robustness ideas borrowed from VMagicMirror: N-frame confidence gate before a part takes over,
// short hold on loss, then fade to a rest pose (arms down) instead of freezing.
import * as THREE from 'three';
import { LandmarkFilter, OneEuro } from './oneEuro.js';

const POSE_SWAP = (() => {
  const s = Array.from({ length: 33 }, (_, i) => i);
  const pairs = [[1, 4], [2, 5], [3, 6], [7, 8], [9, 10]];
  for (let i = 11; i <= 31; i += 2) pairs.push([i, i + 1]);
  for (const [a, b] of pairs) {
    s[a] = b;
    s[b] = a;
  }
  return s;
})();

const SIDE = {
  left: { shoulder: 11, elbow: 13, wrist: 15, pinky: 17, index: 19, hip: 23, knee: 25, ankle: 27, foot: 31 },
  right: { shoulder: 12, elbow: 14, wrist: 16, pinky: 18, index: 20, hip: 24, knee: 26, ankle: 28, foot: 32 },
};

export const FINGER_DEFS = [
  { name: 'Thumb', segs: ['Metacarpal', 'Proximal', 'Distal'], lm: [1, 2, 3, 4] },
  { name: 'Index', segs: ['Proximal', 'Intermediate', 'Distal'], lm: [5, 6, 7, 8] },
  { name: 'Middle', segs: ['Proximal', 'Intermediate', 'Distal'], lm: [9, 10, 11, 12] },
  { name: 'Ring', segs: ['Proximal', 'Intermediate', 'Distal'], lm: [13, 14, 15, 16] },
  { name: 'Little', segs: ['Proximal', 'Intermediate', 'Distal'], lm: [17, 18, 19, 20] },
];

const GATE_NAMES = ['torso', 'head', 'leftArm', 'rightArm', 'leftHand', 'rightHand', 'leftFingers', 'rightFingers', 'leftLeg', 'rightLeg'];

const V = () => new THREE.Vector3();
const Q = () => new THREE.Quaternion();

/** Rotation whose X axis = a and Y axis = b (orthogonalised against a). */
function basisQuat(a, b) {
  const x = a.clone().normalize();
  const y = b.clone().addScaledVector(x, -b.dot(x));
  if (y.lengthSq() < 1e-10) return Q().setFromUnitVectors(new THREE.Vector3(1, 0, 0), x);
  y.normalize();
  const z = V().crossVectors(x, y);
  return Q().setFromRotationMatrix(new THREE.Matrix4().makeBasis(x, y, z));
}

function smoothstep(e0, e1, x) {
  const t = Math.min(1, Math.max(0, (x - e0) / (e1 - e0)));
  return t * t * (3 - 2 * t);
}

const remap = (v, a, b) => Math.min(1, Math.max(0, (v - a) / (b - a)));
const mid = (a, b) => a.clone().add(b).multiplyScalar(0.5);

/** Confidence gate: needs `enterFrames` good frames to engage, holds `holdTime` s after loss, then fades out. */
class Gate {
  constructor(enterFrames = 3, holdTime = 0.25) {
    this.enterFrames = enterFrames;
    this.holdTime = holdTime;
    this.count = 0;
    this.lost = Infinity;
    this.active = false;
    this.weight = 0;
  }

  update(ok, dt) {
    if (ok) {
      this.count++;
      this.lost = 0;
      if (this.count >= this.enterFrames) this.active = true;
    } else {
      this.count = 0;
      this.lost += dt;
      if (this.lost > this.holdTime) this.active = false;
    }
    const target = this.active ? 1 : 0;
    const speed = target > this.weight ? 5 : 2.5;
    const diff = target - this.weight;
    this.weight += Math.sign(diff) * Math.min(Math.abs(diff), speed * dt);
    return this.weight;
  }
}

export class AvatarSolver {
  constructor(vrm) {
    this.vrm = vrm;
    const humanoid = vrm.humanoid;
    const root = humanoid.normalizedHumanBonesRoot;
    if (root && !root.parent) vrm.scene.add(root);
    vrm.scene.updateMatrixWorld(true);

    this.node = (n) => humanoid.getNormalizedBoneNode(n);
    const wp = (n) => this.node(n)?.getWorldPosition(V()) ?? null;

    // ---- canonical basis from the rest pose
    const hipsW = wp('hips');
    const left = wp('leftUpperLeg').sub(wp('rightUpperLeg')).normalize();
    const up = (wp('neck') ?? wp('head')).sub(hipsW);
    up.addScaledVector(left, -up.dot(left)).normalize();
    const fwd = V().crossVectors(left, up).normalize();
    this.left = left;
    this.up = up;
    this.fwd = fwd;
    this.basisQ = Q().setFromRotationMatrix(new THREE.Matrix4().makeBasis(left, up, fwd));
    this.basisQInv = this.basisQ.clone().invert();

    // ---- bones
    const childOf = { hips: null, spine: null, chest: null, upperChest: null, neck: null, head: null };
    for (const s of ['left', 'right']) {
      Object.assign(childOf, {
        [`${s}UpperArm`]: `${s}LowerArm`,
        [`${s}LowerArm`]: `${s}Hand`,
        [`${s}Hand`]: `${s}MiddleProximal`,
        [`${s}UpperLeg`]: `${s}LowerLeg`,
        [`${s}LowerLeg`]: `${s}Foot`,
        [`${s}Foot`]: `${s}Toes`,
      });
      for (const f of FINGER_DEFS) {
        f.segs.forEach((seg, k) => {
          childOf[`${s}${f.name}${seg}`] = k < 2 ? `${s}${f.name}${f.segs[k + 1]}` : 'PARENT_DIR';
        });
      }
    }

    this.bones = {};
    for (const [name, child] of Object.entries(childOf)) {
      const node = this.node(name);
      if (!node) continue;
      const restWorldQ = node.getWorldQuaternion(Q());
      const inv = restWorldQ.clone().invert();
      const p = node.getWorldPosition(V());
      let dirW = null;
      if (child === 'PARENT_DIR') {
        dirW = p.clone().sub(node.parent.getWorldPosition(V()));
      } else if (child) {
        const cp = wp(child);
        if (cp) dirW = cp.sub(p);
      }
      if (dirW && dirW.lengthSq() < 1e-12) dirW = null;
      this.bones[name] = {
        name,
        node,
        restWorldQ,
        restDirLocal: dirW ? dirW.normalize().applyQuaternion(inv) : null,
        restNormalLocal: null,
        restSideLocal: null,
        fallback: Q(),
        solved: Q(),
        hasSolved: false,
        target: node.quaternion.clone(),
        current: node.quaternion.clone(),
      };
    }

    // ---- limb pole normals, hand side axes, arms-down fallback
    const down = up.clone().negate();
    for (const s of ['left', 'right']) {
      const toLocal = (b, vW) => vW.clone().applyQuaternion(b.restWorldQ.clone().invert());
      const toWorld = (b, vL) => vL.clone().applyQuaternion(b.restWorldQ);

      const ua = this.bones[`${s}UpperArm`];
      if (ua?.restDirLocal) {
        const d = toWorld(ua, ua.restDirLocal);
        // elbow flexes forward from a T-pose
        ua.restNormalLocal = toLocal(ua, V().crossVectors(d, fwd).normalize());
        const axis = V().crossVectors(d, down).normalize();
        const parentRest = ua.node.parent.getWorldQuaternion(Q());
        const rw = Q().setFromAxisAngle(axis, THREE.MathUtils.degToRad(70));
        ua.fallback = parentRest.clone().invert().multiply(rw).multiply(ua.restWorldQ);
      }
      const la = this.bones[`${s}LowerArm`];
      if (la?.restDirLocal) {
        const d = toWorld(la, la.restDirLocal);
        const axis = V().crossVectors(d, fwd).normalize();
        // rotating about cross(dir, fwd) by +10° swings the forearm forward (a natural relaxed elbow)
        la.fallback = Q().setFromAxisAngle(toLocal(la, axis), THREE.MathUtils.degToRad(10));
      }
      const ul = this.bones[`${s}UpperLeg`];
      if (ul?.restDirLocal) {
        const d = toWorld(ul, ul.restDirLocal);
        // knee flexes backward
        ul.restNormalLocal = toLocal(ul, V().crossVectors(d, fwd.clone().negate()).normalize());
      }
      const hand = this.bones[`${s}Hand`];
      const ip = wp(`${s}IndexProximal`);
      const lp = wp(`${s}LittleProximal`);
      if (hand && ip && lp) hand.restSideLocal = toLocal(hand, ip.sub(lp).normalize());
    }

    // ---- torso rest bases
    const shoulderLine = wp('leftUpperArm').sub(wp('rightUpperArm')).normalize();
    this.restHipsBasisInv = basisQuat(left, up).invert();
    this.restChestBasisInv = basisQuat(shoulderLine, up).invert();

    // ---- root / grounding
    this.hipsRestWorld = hipsW.clone();
    this.hipsRestLocal = this.bones.hips.node.position.clone();
    this.hipsTargetPos = this.hipsRestLocal.clone();
    this.hipsCurrentPos = this.hipsRestLocal.clone();
    this.footNames = ['leftFoot', 'rightFoot', 'leftToes', 'rightToes'].filter((n) => this.node(n));
    this.restFootMin = Math.min(...this.footNames.map((n) => wp(n).dot(up)));

    // ---- state
    this.gates = Object.fromEntries(GATE_NAMES.map((k) => [k, new Gate()]));
    this.poseFilter = new LandmarkFilter(33);
    this.handFilter = { left: new LandmarkFilter(21), right: new LandmarkFilter(21) };
    this.handPerson = { left: null, right: null };
    this.headFilter = [0, 1, 2, 3].map(() => new OneEuro());
    this.rootFilter = [new OneEuro(), new OneEuro()];
    this.lastHeadQ = null;
    this.lastHeadCanon = null;
    this.headNeutral = Q();
    this.rootRef = null;
    this.exprTarget = {};
    this.exprCurrent = {};
    this.time = 0;
    this.setSmoothing(0.5);
  }

  /** s in [0,1]: 0 = responsive, 1 = very smooth. */
  setSmoothing(s) {
    const minCutoff = THREE.MathUtils.lerp(5, 0.4, s);
    const beta = THREE.MathUtils.lerp(10, 3, s);
    this.poseFilter.setParams(minCutoff, beta);
    this.handFilter.left.setParams(minCutoff, beta * 2);
    this.handFilter.right.setParams(minCutoff, beta * 2);
    for (const f of [...this.headFilter, ...this.rootFilter]) {
      f.minCutoff = minCutoff;
      f.beta = beta * 0.3;
    }
    this.rotFollow = THREE.MathUtils.lerp(40, 14, s);
  }

  calibrate() {
    if (this.lastHeadCanon) this.headNeutral.copy(this.lastHeadCanon);
    this.rootRef = null;
  }

  gateWeights() {
    return Object.fromEntries(Object.entries(this.gates).map(([k, g]) => [k, g.weight]));
  }

  // MediaPipe (x right, y down, z away) -> world, honouring mirror.
  _toWorld(p, mirror) {
    return new THREE.Vector3(mirror ? -p.x : p.x, -p.y, -p.z).applyQuaternion(this.basisQ);
  }

  _parentQ(b) {
    return b.node.parent.getWorldQuaternion(Q());
  }

  /** Local rotation that points the bone along dirW (minimal arc), optionally fixing twist with a bend-plane normal. */
  _aim(name, dirW, poleW = null, poleWeight = 0) {
    const b = this.bones[name];
    if (!b?.restDirLocal || !dirW || dirW.lengthSq() < 1e-10) return null;
    const parentQ = this._parentQ(b);
    const a0 = b.restDirLocal.clone().applyQuaternion(parentQ);
    const d = dirW.clone().normalize();
    const q = Q().setFromUnitVectors(a0, d).multiply(parentQ);
    if (poleW && poleWeight > 0 && b.restNormalLocal && poleW.lengthSq() > 1e-10) {
      const n0 = b.restNormalLocal.clone().applyQuaternion(parentQ);
      const qp = basisQuat(d, poleW).multiply(basisQuat(a0, n0).invert()).multiply(parentQ);
      q.slerp(qp, poleWeight);
    }
    return parentQ.invert().multiply(q);
  }

  /** Local rotation aligning the bone's (forward, side) rest axes with (a, b). */
  _alignBasis(name, a, b) {
    const bone = this.bones[name];
    if (!bone?.restDirLocal || !bone.restSideLocal) return null;
    const parentQ = this._parentQ(bone);
    const a0 = bone.restDirLocal.clone().applyQuaternion(parentQ);
    const b0 = bone.restSideLocal.clone().applyQuaternion(parentQ);
    const q = basisQuat(a, b).multiply(basisQuat(a0, b0).invert()).multiply(parentQ);
    return parentQ.invert().multiply(q);
  }

  /** Local rotation that gives the bone world rotation Rw * rest. */
  _fromWorldDelta(name, Rw) {
    const b = this.bones[name];
    if (!b) return null;
    const desired = Rw.clone().multiply(b.restWorldQ);
    return this._parentQ(b).invert().multiply(desired);
  }

  /** Write fallback→solved blend into the node (target state). local=null keeps the last solved value. */
  _set(name, local, w) {
    const b = this.bones[name];
    if (!b) return;
    if (local) {
      b.solved.copy(local);
      b.hasSolved = true;
    }
    const out = b.fallback.clone();
    if (b.hasSolved && w > 0) out.slerp(b.solved, w);
    b.node.quaternion.copy(out);
  }

  _filterQuat(q, t) {
    if (this.lastHeadQ && this.lastHeadQ.dot(q) < 0) q.set(-q.x, -q.y, -q.z, -q.w);
    const c = [q.x, q.y, q.z, q.w].map((v, i) => this.headFilter[i].filter(v, t));
    const out = Q().set(c[0], c[1], c[2], c[3]).normalize();
    this.lastHeadQ = out.clone();
    return out;
  }

  /**
   * Solve target pose from one set of tracker results. res may be null (tracking stopped).
   * opts: { mirror, hands, face, legs, moveRoot, ground }
   */
  solve(res, dt, opts) {
    dt = Math.min(Math.max(dt, 1e-3), 0.25);
    this.time += dt;
    const t = this.time;
    const mirror = !!opts.mirror;
    const bones = Object.values(this.bones);

    // Work in target state so the chain is consistent; current (smoothed) state is restored at the end.
    for (const b of bones) b.node.quaternion.copy(b.target);
    const hipsNode = this.bones.hips.node;
    hipsNode.position.copy(this.hipsTargetPos);

    // ---------- pose
    const poseW = res?.pose?.worldLandmarks?.[0];
    const poseI = res?.pose?.landmarks?.[0];
    let M = null;
    let vis = null;
    if (poseW && poseI) {
      const f = this.poseFilter.apply(poseW, t);
      M = new Array(33);
      vis = new Array(33);
      for (let i = 0; i < 33; i++) {
        const src = mirror ? POSE_SWAP[i] : i;
        M[i] = this._toWorld(f[src], mirror);
        vis[i] = poseI[src].visibility ?? 1;
      }
    } else {
      this.poseFilter.reset();
    }
    const ok = (thr, ...idx) => !!vis && idx.every((i) => vis[i] > thr);

    // ---------- torso
    const torsoOk = ok(0.5, 11, 12);
    const wTorso = this.gates.torso.update(torsoOk, dt);
    if (torsoOk) {
      const hipsOk = ok(0.5, 23, 24);
      const upT = hipsOk ? mid(M[11], M[12]).sub(mid(M[23], M[24])) : this.up.clone();
      const Rchest = basisQuat(M[11].clone().sub(M[12]), upT).multiply(this.restChestBasisInv);
      const Rhips = hipsOk ? basisQuat(M[23].clone().sub(M[24]), upT).multiply(this.restHipsBasisInv) : Q();
      this._set('hips', this._fromWorldDelta('hips', Rhips), wTorso);
      this._set('spine', this._fromWorldDelta('spine', Rhips.clone().slerp(Rchest, 0.5)), wTorso);
      this._set('chest', this._fromWorldDelta('chest', Rchest), wTorso);
    } else {
      for (const n of ['hips', 'spine', 'chest']) this._set(n, null, wTorso);
    }

    // ---------- arms
    for (const s of ['left', 'right']) {
      const S = SIDE[s];
      const armOk = ok(0.5, S.shoulder, S.elbow, S.wrist);
      const w = this.gates[`${s}Arm`].update(armOk, dt);
      if (armOk) {
        const u = M[S.elbow].clone().sub(M[S.shoulder]);
        const l = M[S.wrist].clone().sub(M[S.elbow]);
        const pole = V().crossVectors(u, l);
        const pw = smoothstep(0.15, 0.45, pole.length() / (u.length() * l.length() + 1e-9));
        this._set(`${s}UpperArm`, this._aim(`${s}UpperArm`, u, pole, pw), w);
        this._set(`${s}LowerArm`, this._aim(`${s}LowerArm`, l), w);
      } else {
        this._set(`${s}UpperArm`, null, w);
        this._set(`${s}LowerArm`, null, w);
      }
    }

    // ---------- hands + fingers
    const handsBySide = this._assignHands(res?.hands, poseI, mirror, opts.hands);
    for (const s of ['left', 'right']) {
      const S = SIDE[s];
      const hs = handsBySide[s];
      let H = null;
      const filt = this.handFilter[s];
      if (hs) {
        if (this.handPerson[s] !== hs.person) filt.reset();
        this.handPerson[s] = hs.person;
        H = filt.apply(hs.world, t).map((p) => this._toWorld(p, mirror));
      } else {
        filt.reset();
        this.handPerson[s] = null;
      }
      const poseHandOk = ok(0.5, S.wrist, S.index, S.pinky);
      const wh = this.gates[`${s}Hand`].update(!!H || poseHandOk, dt);
      let local = null;
      if (H) local = this._alignBasis(`${s}Hand`, H[9].clone().sub(H[0]), H[5].clone().sub(H[17]));
      else if (poseHandOk)
        local = this._alignBasis(`${s}Hand`, mid(M[S.index], M[S.pinky]).sub(M[S.wrist]), M[S.index].clone().sub(M[S.pinky]));
      this._set(`${s}Hand`, local, wh);

      const wf = this.gates[`${s}Fingers`].update(!!H, dt);
      for (const f of FINGER_DEFS) {
        for (let k = 0; k < 3; k++) {
          const name = `${s}${f.name}${f.segs[k]}`;
          const l = H ? this._aim(name, H[f.lm[k + 1]].clone().sub(H[f.lm[k]])) : null;
          this._set(name, l, wf);
        }
      }
    }

    // ---------- legs
    for (const s of ['left', 'right']) {
      const S = SIDE[s];
      const legOk = !!opts.legs && ok(0.6, S.hip, S.knee, S.ankle);
      const w = this.gates[`${s}Leg`].update(legOk, dt);
      if (legOk) {
        const u = M[S.knee].clone().sub(M[S.hip]);
        const l = M[S.ankle].clone().sub(M[S.knee]);
        const pole = V().crossVectors(u, l);
        const pw = smoothstep(0.15, 0.45, pole.length() / (u.length() * l.length() + 1e-9));
        this._set(`${s}UpperLeg`, this._aim(`${s}UpperLeg`, u, pole, pw), w);
        this._set(`${s}LowerLeg`, this._aim(`${s}LowerLeg`, l), w);
        const footOk = ok(0.5, S.ankle, S.foot);
        this._set(`${s}Foot`, footOk ? this._aim(`${s}Foot`, M[S.foot].clone().sub(M[S.ankle])) : null, w);
      } else {
        for (const n of ['UpperLeg', 'LowerLeg', 'Foot']) this._set(`${s}${n}`, null, w);
      }
    }

    // ---------- head + expressions
    const faceRes = opts.face ? res?.face : null;
    const mat = faceRes?.facialTransformationMatrixes?.[0];
    const wHead = this.gates.head.update(!!mat, dt);
    if (mat) {
      const qc = Q();
      new THREE.Matrix4().fromArray(mat.data).decompose(V(), qc, V());
      if (mirror) {
        qc.y = -qc.y;
        qc.z = -qc.z;
      }
      const qf = this._filterQuat(qc, t);
      this.lastHeadCanon = qf.clone();
      const rel = qf.clone().multiply(this.headNeutral.clone().invert());
      const Rhead = this.basisQ.clone().multiply(rel).multiply(this.basisQInv);
      const neck = this.bones.neck;
      if (neck) {
        const parentDelta = this._parentQ(neck).multiply(neck.restWorldQ.clone().invert());
        this._set('neck', this._fromWorldDelta('neck', parentDelta.slerp(Rhead, 0.5)), wHead);
      }
      this._set('head', this._fromWorldDelta('head', Rhead), wHead);
      this._solveExpressions(faceRes.faceBlendshapes?.[0]?.categories, mirror);
    } else {
      this._set('neck', null, wHead);
      this._set('head', null, wHead);
      if (wHead < 0.01) this.exprTarget = {};
    }

    // ---------- root translation + grounding
    this._solveRoot(res, poseI, M, vis, torsoOk, mirror, opts, t);

    // Store targets, restore smoothed state.
    for (const b of bones) {
      b.target.copy(b.node.quaternion);
      b.node.quaternion.copy(b.current);
    }
    hipsNode.position.copy(this.hipsCurrentPos);
  }

  _assignHands(handRes, poseI, mirror, enabled) {
    const out = { left: null, right: null };
    if (!enabled || !handRes?.worldLandmarks?.length) return out;
    for (let i = 0; i < handRes.worldLandmarks.length; i++) {
      const wrist = handRes.landmarks[i][0];
      let person;
      let d = 0;
      if (poseI) {
        const dl = Math.hypot(wrist.x - poseI[15].x, wrist.y - poseI[15].y);
        const dr = Math.hypot(wrist.x - poseI[16].x, wrist.y - poseI[16].y);
        person = dl < dr ? 'left' : 'right';
        d = Math.min(dl, dr);
        if (d > 0.25) continue; // hand far from either pose wrist: probably someone else's
      } else {
        // MediaPipe handedness assumes a mirrored (selfie) image; our input is not mirrored.
        person = handRes.handedness?.[i]?.[0]?.categoryName === 'Left' ? 'right' : 'left';
      }
      const side = mirror ? (person === 'left' ? 'right' : 'left') : person;
      if (!out[side] || d < out[side].d) out[side] = { world: handRes.worldLandmarks[i], d, person };
    }
    return out;
  }

  _solveExpressions(categories, mirror) {
    if (!categories) return;
    const bs = {};
    for (const c of categories) bs[c.categoryName] = c.score;
    let bl = bs.eyeBlinkLeft ?? 0;
    let br = bs.eyeBlinkRight ?? 0;
    if (mirror) [bl, br] = [br, bl];
    let blinkL = remap(bl, 0.35, 0.7);
    let blinkR = remap(br, 0.35, 0.7);
    if (Math.abs(blinkL - blinkR) < 0.3) blinkL = blinkR = Math.max(blinkL, blinkR);
    const ou = remap(bs.mouthPucker ?? 0, 0.25, 0.75);
    const oh = remap(bs.mouthFunnel ?? 0, 0.1, 0.5);
    const aa = remap(bs.jawOpen ?? 0, 0.05, 0.55) * (1 - 0.6 * Math.max(ou, oh));
    const happy = remap(((bs.mouthSmileLeft ?? 0) + (bs.mouthSmileRight ?? 0)) / 2, 0.35, 0.85);
    this.exprTarget = { blinkLeft: blinkL, blinkRight: blinkR, aa, ou, oh, happy };
  }

  _solveRoot(res, poseI, M, vis, torsoOk, mirror, opts, t) {
    const hipsNode = this.bones.hips.node;
    let dx = 0;
    let dy = 0;
    if (opts.moveRoot && poseI && torsoOk) {
      const W = res.width || 1;
      const H = res.height || 1;
      const hipsVisible = vis[23] > 0.5 && vis[24] > 0.5;
      const [ia, ib] = hipsVisible ? [23, 24] : [11, 12];
      const cx = ((poseI[ia].x + poseI[ib].x) / 2) * W;
      const cy = ((poseI[ia].y + poseI[ib].y) / 2) * H;
      const swPx = Math.hypot((poseI[11].x - poseI[12].x) * W, (poseI[11].y - poseI[12].y) * H);
      const mpp = M[11].distanceTo(M[12]) / Math.max(swPx, 1);
      if (!this.rootRef || this.rootRef.anchor !== ia) {
        this.rootRef = { cx, cy, anchor: ia };
        this.rootFilter.forEach((f) => f.reset());
      }
      dx = THREE.MathUtils.clamp((cx - this.rootRef.cx) * mpp * (mirror ? -1 : 1), -1.5, 1.5);
      dy = THREE.MathUtils.clamp(-(cy - this.rootRef.cy) * mpp, -1, 1);
      dx = this.rootFilter[0].filter(dx, t);
      dy = this.rootFilter[1].filter(dy, t);
    }
    const legW = Math.max(this.gates.leftLeg.weight, this.gates.rightLeg.weight);
    const target = this.hipsRestWorld.clone().addScaledVector(this.left, dx).addScaledVector(this.up, dy * (1 - legW));

    if (opts.ground && legW > 0 && this.footNames.length) {
      hipsNode.position.copy(hipsNode.parent.worldToLocal(target.clone()));
      const minUp = Math.min(...this.footNames.map((n) => this.node(n).getWorldPosition(V()).dot(this.up)));
      target.addScaledVector(this.up, (this.restFootMin - minUp) * legW);
    }
    this.hipsTargetPos = hipsNode.parent.worldToLocal(target.clone());
  }

  /** Per render frame: ease current pose toward target, push expressions. */
  tick(dt) {
    const a = 1 - Math.exp(-dt * this.rotFollow);
    for (const b of Object.values(this.bones)) {
      b.current.slerp(b.target, a);
      b.node.quaternion.copy(b.current);
    }
    this.hipsCurrentPos.lerp(this.hipsTargetPos, a);
    this.bones.hips.node.position.copy(this.hipsCurrentPos);

    const em = this.vrm.expressionManager;
    if (em) {
      const ea = 1 - Math.exp(-dt * 25);
      const keys = new Set([...Object.keys(this.exprCurrent), ...Object.keys(this.exprTarget)]);
      for (const k of keys) {
        const v = THREE.MathUtils.lerp(this.exprCurrent[k] ?? 0, this.exprTarget[k] ?? 0, ea);
        this.exprCurrent[k] = v;
        if (em.getExpression(k)) em.setValue(k, v);
      }
    }
  }
}
