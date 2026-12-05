# VMagicMirror hand tracking: reverse-engineering notes

Target: `C:\Program Files (x86)\VMagicMirror\VMagicMirror.exe`. Unity 2022-era player, **Mono** scripting backend (not IL2CPP), so the game logic is in plain .NET assemblies under `VMagicMirror_Data\Managed\`.

Method: static only. The assemblies were loaded in a .NET *reflection-only* context, which never runs target code. Types, fields, constants and method bodies were dumped, and IL was decoded to list string literals, float constants and call targets. The REA MCP tools named in the skill are not installed in this environment, so its routing step for a managed PE ("inspect managed artifact") was done with this custom dumper. The skill's evidence rules still apply: each claim below is tagged **[O]** observed, **[I]** inferred, or **[?]** unknown. Nothing here was observed at runtime.

Evidence files (scratchpad, regenerable with `tools/Dump.cs`):
- `out/blazepalm.txt` and `out/handlandmark.txt`: full dumps of the two MediaPipe assemblies
- `out/acs_hand_il.txt`: types in `Assembly-CSharp.dll` related to hands, IK and tracking, with IL references
- `out/acs_types.txt` and `out/firstpass_types.txt`: full type inventories

---

## 1. The tracking stack at a glance

| Layer | What it uses | Evidence |
|---|---|---|
| Camera | Unity `WebCamTexture`, shared with the face tracker | [O] `BarracudaHand.SetWebcamTexture` is subscribed to `FaceTracker.WebCamTextureInitialized` |
| Palm detection | MediaPipe **BlazePalm** on Unity **Barracuda** (GPU compute) | [O] `MediaPipe.BlazePalm.Runtime.dll`, asset `palm_detection_barracuda` |
| Hand landmarks | MediaPipe **Hand Landmark** (21 keypoints) on Barracuda | [O] `MediaPipe.HandLandmark.Runtime.dll`, asset `hand_landmark` |
| Pipeline glue | `MediaPipe.HandPose.HandPipeline`, compiled into Assembly-CSharp | [O] |
| Hand pose to avatar | `BarracudaHandIK`, `BarracudaHandIkCalculator`, `BarracudaHandFinger` | [O] |
| Arbitration | `HandIKIntegrator` switches between about 12 hand-motion sources | [O] |
| IK solver | RootMotion **Final IK** `FullBodyBipedIK` in `Assembly-CSharp-firstpass.dll` | [O] |
| Face | dlib 68-point (`sp_human_face_17.dat`), OpenCV `YuFaceDetectNet.onnx`, iFacialMocap (iPhone) | [O] StreamingAssets and type names |
| Legacy hand mode | OpenCV skin-colour blob plus convexity defects (`HandTracker`, `HandAreaDetector`) | [O] |
| External | VMC Protocol receiver (`VMCPHandIkGenerator`, `VMCPFingerController`) | [O] |

The type names (`PalmDetector`, `HandLandmarkDetector`, `HandPipeline`, compute-shader params `_spad_*`, `_bbox_*`, `_crop_*`, `_post_*`) match keijiro's open-source **BlazePalmBarracuda**, **HandLandmarkBarracuda** and **HandPoseBarracuda** Unity packages **[I]**. VMagicMirror's own source is also published on GitHub (malaybaku/VMagicMirror) **[I, not fetched]**.

**No body-pose model is bundled.** The asset strings show only palm, hand-landmark and face models. The torso, elbows and legs are procedural (Final IK plus head pose plus idle motion). **[O, bounded search:** strings in `sharedassets0.assets`, `resources.assets` and `level0`, plus type names in Assembly-CSharp].

---

## 2. Frame-by-frame pipeline (MediaPipe mode)

```
WebCamTexture (shared w/ FaceTracker)
   │  BarracudaHand.BlitTextures()  — only when didUpdateThisFrame
   ├─► _leftTexture  (crop of left  ~60% of frame width)  ─► HandPipeline #L
   └─► _rightTexture (crop of right ~60% of frame width)  ─► HandPipeline #R
                                   │
        HandPipeline (all GPU, Barracuda + one ComputeShader):
        1. _spad   : letterbox/pad to square, write input tensor
        2. BlazePalm.ProcessImage(threshold = 0.75)  → ≤64 detections
           (center, extent, wrist, index, middle, ring, pinky, thumb, score)
        3. _bbox   : pick palm → rotated ROI, temporally smoothed with dt
        4. _crop   : warp ROI to 224×224
        5. HandLandmark.ProcessImage → Identity(21×3), Identity_1(score), Identity_2(handedness)
        6. _post   : map back to image space, smoothed with dt
        7. readback 21 × float4 = 336 bytes (sync GetData or AsyncGPUReadback)
                                   │
   BarracudaHand.Update*HandAfter() → Vector3[21] per side → BarracudaHandIK.Update{Left,Right}Hand()
```

Key observations:
- **One pipeline per hand, one hand per half-image [O].** The camera frame is split into two overlapping crops (`textureWidthRateForOneHand`, ctor constant `0.6` **[I]** for the mapping), and each crop runs its own detector. This avoids handling multi-hand detection and handedness, which is simple and robust.
- **Load spreading [O].** `FrameSkipStyles { BothOnSingleFrame, LR, LLRR }`. Each hand update is split into `UpdateXHandBefore` (palm detect) and `UpdateXHandAfter` (landmarks). With `LR` or `LLRR`, the L and R hands, and the detect and landmark stages, alternate across frames.
- **The palm detector runs every cycle [O].** `RunDetectPalm` is called each time. There is no "track from previous landmarks, skip detection" ROI reuse like full MediaPipe; smoothing is done in the `_bbox_dt` and `_post_dt` compute passes instead.
- **Confidence gate [O].** `scoreThreshold` (SerializeField) is compared against `HandPipeline.Score`, and `TrackingStartCount = 3` consecutive good frames are needed before the hand takes over the avatar.
- `DisableHorizontalFlip` (IPC command `DisableHandTrackingHorizontalFlip`) swaps the mirror logic. IPC commands from the WPF ConfigApp include `EnableImageBasedHandTracking` and `EnableSendHandTrackingResult` [O].

---

## 3. From 21 landmarks to an avatar hand

### 3.1 Wrist rotation: `BarracudaHandIkCalculator.Calculate{Left,Right}HandRotation` [O]
IL: `Vector3 subtract → normalize → Cross → Quaternion.LookRotation → new RotationAndCoordVectors(rot, forward, up)`.
[I] It builds a palm frame from the landmarks: forward = wrist→middle-root (or the index/pinky average), side = index-root→pinky-root, up = cross(forward, side). `LookRotation(forward, up)` gives the hand orientation. Then:
- it multiplies by `AngleAxis(±90°, up)` to convert from the camera-facing frame to the VRM hand-bone frame (L uses +90, R uses −90) [O constants]
- it clamps with `ImageBaseHandRotLimiter` (a ScriptableObject `ImageBaseHandLimitSetting`) [O]

### 3.2 Wrist position: `BarracudaHandIK.UpdateLeftHand` [O]
`(keypoint − reference) × motionScale (+ flip) + LeftHandOffset/rightHandOffset + commonAdditionalOffset`, then `MathUtil.Mul` (component-wise scale).
- **Arm-length normalisation [O]:** `InitializeArmLengthFactor` measures UpperArm→Hand distance on the loaded VRM and divides by `ReferenceArmLength = 0.378 m`. Motion scales with the avatar's size.
- **Head coupling [O]:** `headOffsetToHandFactor` × (current head position − default head position) is added, so hands follow when the user leans.
- Depth comes from the landmark z (relative) and fixed offsets [I]. There is no metric 3D.

### 3.3 Smoothing and loss handling: `LerpIKPose`, `UpdateLostMotion` [O]
- Position: `Vector3.Lerp(cur, target, positionSmoothFactor·dt)` plus a `positionMaxSpeed` clamp. Rotation: `Quaternion.Slerp(…, rotationSmoothFactor·dt)`.
- When tracking is lost for longer than `lostCount`, the hand plays a short arc (`Atan2` + `AngleAxis(forward)` around the shoulder) toward the `AlwaysDownHandIkGenerator` rest pose over `lostMotionDuration`. Re-entry has a `StateEnterRequestCooldownAfterQuit = 0.6 s` cooldown.
- Inferred ctor defaults **[I, field order]:** rightHandOffset (0.25,0,0), positionSmoothFactor ≈ 12, rotationSmoothFactor ≈ 1–12, lost-motion constants 0.3 and 3.

### 3.4 Fingers: `BarracudaHandFinger` [O]
- **Bend:** `GetBendAngle(u,v) = clamp(acos(dot(u,v))·57.29578, 0, 90)` between consecutive bone vectors. The non-thumb root joint uses `asin(dot(bone, −palmNormal))`, clamped 0–90 and scaled by about 120.
- **Spread:** `sign(cross(...)) × magnitude`, clamped to **±30°**.
- Applied through `FingerController.Hold/HoldOpen`, which writes Humanoid **muscle** values (`FingerMuscleSetter.BendFinger(ref HumanPose …)`), not bone rotations. This is avatar-agnostic and needs no per-model tuning.

### 3.5 Final composition
`HandIKIntegrator` owns the generators (Typing, Mouse, Gamepad, ArcadeStick, Midi, Presentation, CarHandle, PenTablet, Clap, AlwaysDown, **Barracuda image hand**, **VMCP**). It cross-fades the active one per hand (`HandIkToggleDuration = 0.25 s`, `HandIkTypeChangeCoolDown = 0.3 s`, cubic ease) into the IK target transforms (`IKTargetTransforms`: lookAt, hands, body, feet). Final IK `FullBodyBipedIK` then solves the arm chain, with `ElbowMotionModifier` and `ShoulderRotationModifier` as post-tweaks [O].

### 3.6 Legacy "image based" mode (pre-MediaPipe) [O]
`HandAreaDetector` samples skin colour from the dlib face rectangle and builds an HSV `ColorBlobDetector`. It blacks out the face area and over-large blobs, takes the largest contour, then runs `minAreaRect`, `convexHull` and `convexityDefects`. The defect count and aspect ratio choose a rock or paper `HandShapeTypes`, and the blob centre (relative to the face, ×0.5) drives the hand IK. It is very coarse and only matters as history.

---

## 4. What this means for a full-body app

VMagicMirror's design is pragmatic: **2D webcam landmarks → heuristic mapping → IK targets → a full-body IK solver**, with heavy smoothing and graceful fallback poses. It never estimates body pose. To track the full body you add a pose model and solve the torso and legs too.

### Recommended stack (Unity, closest to VMagicMirror)
| Concern | Choice |
|---|---|
| VRM | **UniVRM 1.0** (`VRM10`), with Humanoid `Animator` |
| Inference | **Unity Sentis / Inference Engine** (Barracuda's successor). Or **homuler/MediaPipeUnityPlugin** for the official graphs |
| Models | MediaPipe **Pose Landmarker** (BlazePose GHUM, 33 pts **with metric world coordinates**), **Hand Landmarker** (21 pts), **Face Landmarker** (478 pts plus **52 ARKit blendshapes** plus head matrix) |
| ROI strategy | Pose first. Derive hand ROIs from pose wrist, index and pinky points (that's how MediaPipe Holistic works), so you need no palm detector and get correct handedness |
| Solver | Option A: direct bone rotations from landmark vectors (Kalidokit-style), using `FromToRotation` on rest-pose bone directions. Option B: analytic two-bone IK for arms and legs plus hips and spine from the shoulder and hip midpoints. Option C: Final IK `VRIK` (paid) |
| Fingers | Copy VMagicMirror's idea: landmark angles → **Humanoid muscles** via `HumanPoseHandler` |
| Filtering | **One Euro filter** per landmark plus visibility-weighted hold. Use a VMagicMirror-style fade-to-rest when tracking is lost |
| Interop | Send **VMC Protocol** (OSC/UDP) out, so VSeeFace, VNyan, Warudo, and VMagicMirror itself (it has a VMCP receiver) can drive the same avatar |

### Fastest prototype (if you don't need Unity)
Browser: **three.js + @pixiv/three-vrm + MediaPipe Tasks (Holistic or Pose+Hand+Face) + Kalidokit**. A working full-body VRM puppet takes about a day, and the solver logic ports to Unity later.

### Pitfalls VMagicMirror already solved that you should copy
1. Normalise motion by **avatar arm length** (ref 0.378 m).
2. Require **N consecutive confident frames** before handing control to tracking, and add a cooldown before re-entry.
3. On loss, **animate to a rest pose** instead of freezing.
4. **Mirror handling** as an explicit flag.
5. **Stagger inference** across frames (LR or LLRR) to keep frame time steady.
6. Run pre- and post-processing **on the GPU** and use `AsyncGPUReadback`.

### Licensing cautions
- Final IK is a paid Asset Store package. Don't extract it from this install.
- The MediaPipe models and keijiro's Barracuda ports are Apache-2.0 **[I, verify per repo]**.
- VMagicMirror's source is public. Reading it is cleaner than lifting decompiled code; check its license before reusing any.

---

## 5. Question checklist
| Question | Status |
|---|---|
| Which models and libraries track hands? | **Answered**: BlazePalm + HandLandmark (MediaPipe) on Barracuda. Legacy mode: OpenCV skin blob |
| How are frames fed in? | **Answered**: shared WebCamTexture, split L/R crops, one pipeline per side |
| How do landmarks become wrist pose? | **Answered (structure); constants partially inferred**: cross-product palm frame, offsets, arm-length scale, head coupling |
| How are fingers animated? | **Answered**: joint angles → Humanoid muscles, bend clamp 0–90°, spread ±30° |
| How is the final pose solved? | **Answered**: HandIKIntegrator blend → Final IK FullBodyBipedIK |
| Does it track the body? | **Answered (bounded)**: no pose model found; the body is procedural |
| Exact serialized tuning values (scenes/prefabs) | **Unresolved**: these sit in `level0` and `sharedassets`. They need a Unity asset parser (e.g. UnityPy) to read |
| Compute-shader math (`_bbox`, `_post` filters) | **Unresolved**: compiled shader blobs, not inspected |
