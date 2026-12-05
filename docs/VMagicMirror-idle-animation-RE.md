# VMagicMirror: how the avatar is kept alive (blinks, eyes, idle motion)

**Method:** static only, the same reflection-only dumper as the hand-tracking report (`docs/VMagicMirror-hand-tracking-RE.md`). VMagicMirror's `Assembly-CSharp.dll` was loaded without running anything. Fields, method calls and float constants were read from the IL.

**Evidence tags:**
- **[O]** observed in the code.
- **[I]** inferred. Mostly constructor defaults matched to `[SerializeField]` fields by order. Unity can override serialized defaults in the scene, so the shipped values may differ.
- **[?]** unknown.

## 1. Blinking

**`VRMAutoBlink`:** the automatic blink. **[O]** It counts down a random interval, then closes the eyes, holds them, and opens them. Some blinks are doubled.

| Field | Default | |
|---|---|---|
| `closeDuration` | 0.05 s | [I] |
| `closeKeepDuration` | 0.04 s | [I] |
| `openDuration` | 0.10 s | [I] |
| `minInterval` / `maxInterval` | 3 s / 12 s, uniform random | [I] |
| `doubleBlinkPossibility` | 0.2 | [I] |

The closing curve is `Clamp01(rate)`; the opening curve is `1 - Clamp01(rate)`. **[O]**

**`BehaviorBasedAutoBlinkAdjust`:** extra blinks driven by behaviour, as people blink when they move. **[O]** Each trigger calls `VRMAutoBlink.ForceStartBlink()` with a probability:

| Trigger | Threshold | Probability | |
|---|---|---|---|
| Head rotation (measured at end of frame) | 25°, reset speed 10 | 1.0 | [I] |
| Fast eye movement (saccade) | rate speed 2.5 | 0.7 | [I] |
| Start of speech (lip-sync viseme on/off counters) | viseme 0.1 | 0.3 | [I] |
| Cooldown between behaviour blinks | 2 s | | [I] |

User settings: `EnableHeadRotationBasedBlinkAdjust`, `EnableLipSyncBasedBlinkAdjust`. **[O]**

**`FaceControlManager.Accumulate`:** picks the blink source. **[O]**
- **External tracker** (for example an iPhone): that tracker's blinks.
- **Webcam tracking:** the camera's blinks (`ImageBasedBlinkController`), unless the user setting **`AutoBlinkDuringFaceTracking`** prefers the automatic blink.
- **No face tracking:** `VRMAutoBlink`.

**`ImageBasedBlinkController`:** smooths camera blinks. **[O]** Values 0.04 / 0.1 per 16 ms, jump threshold 0.35 **[I]**. Eyes may close fast but open at a limited speed, so a flickery detection doesn't make the eyelids flutter.

**`BlinkTriggerDetector`:** turns tracked eyelid values into blink events. **[O]**
- Closed above 0.8, open again below 0.6.
- 0.2 s reserve, 0.5 s limit.

**`EyeDownMotionController`:** while the eyelids are closed, the eyeballs rotate slightly downward (`eyeDownRateWhenEyeClosed` = 1), as real eyes do. **[O/I]**

## 2. Eye movement

**`EyeJitter`:** small random eye movements (micro-saccades). **[O]** Every 0.4–2 s it picks a new random target. The target is within ±0.5 horizontal and ±0.3 vertical, in "rate" units. The eyes move toward it with `Lerp`, at speed factor 11. **[I]**

**`EyeBoneAngleSetter`:** applies all eye sources to the eyes. **[O]**
1. It sums the rates and clamps the total to 1.2.
2. Rate becomes an angle at **35° per unit**, clamped to ±80°.
3. A scale is applied: `factorWhenMapDisable` 0.2 **[I]**, or the VRM's own look-at curve map when enabled.
4. The result goes to the **eye bones** (VRM `leftEye`/`rightEye`) or to the **LookLeft/Right/Up/Down expressions**, depending on the model's look-at type.

It also feeds the eye speed back to the blink adjuster, which drives the saccade-triggered blinks.

`FaceControlManager.Update` turns `EyeJitter` on whenever no external tracker supplies eye direction, so it also runs under webcam tracking. **[O]**

**`EyeLookAt`:** the eyes look at a target. **[O]** The options are `Fixed`, `MousePointer` and `MainCamera` (setting `LookAtStyle`). It computes yaw and pitch from the head to the target with `Atan2`/`Asin`, times a weight.

**`FaceAngleToEyeRot`:** adds a small eye rotation from the head angle (pitch × 0.02, yaw × 0.04). **[I]**

## 3. Head and body when idle

**`NonImageBasedMotion`:** applies **only when the face is not tracked by the camera** (`UpdateShouldApply` checks the face control mode). **[O]**
- **Head:** a damped random head turn from the generic `Jitter` class, applied 50% to the neck and 50% to the head and limited to 40° (`NonImageBasedMotionApplier`). **[O]**
- **Two jitter sets:**
  - an *inactive* set
  - an *active* set while talking, with the setting `EnableVoiceBasedMotion`, using the microphone's voice on/off **[O]**
- **Eyes lead the head:** at each new head target, the eyes pick a direction toward it (cos/sin of a random angle), and sometimes return to centre. **[O/I]**
- **`Jitter` defaults:**
  - target changes every 1.5–6 s **[I]**
  - angle range 8° yaw, 3° pitch **[I]**
  - goal speed 12, damping 10, position factor 50 **[I]**
- **Active (talking) set:** 4°, 6–15 s **[I, order-matched, low confidence]**.

**`WaitingBodyMotion`:** the "waiting" or breathing motion. **[O]**
- `Phase += dt · 2π / duration`, with `duration` default 10 s **[I]**.
- `Offset = motionSize · sin(Phase)`, a slow periodic body offset. **[O]**
- `motionSize` has no code default: it comes from the scene or the user's setting. **[?]**

**`FaceAngleToBodyAngle`:** the body follows the head a little. **[O]**
- The head's yaw, pitch and roll are converted into a damped, smaller **body lean or twist**:
  - yaw: time factor 0.15, damping 0.98
  - pitch: goal rate −0.05, damping 0.95
  - roll: time factor 0.3
- Setting: `EnableTwistBodyMotion`.

**Also present, out of scope here:** `HeadMotionClipPlayer` (nod and shake clips) and `CustomMotionPlayer`/`VrmaMotionPlayer`, which play animation files on request rather than as idle animation.

## 4. Compared with VMagicAllBody today

| Behaviour | VMagicMirror | VMagicAllBody now |
|---|---|---|
| Blink while the face is tracked | camera blink (auto optional) | camera blink ✓ |
| Blink when the face is **not** tracked | auto blink, 3–12 s, 20% double | **none: eyes stay open** |
| Blink on head turn, saccade or speech start | yes (probabilistic, 2 s cooldown) | none |
| Eyes look down while closed | yes | none |
| Random eye movement (micro-saccades) | yes, also under webcam tracking | **none: eyes fixed straight ahead** |
| Eyes look at camera or mouse | yes (setting) | none |
| VRM eye bones / look-at expressions | yes | **not supported by the renderer** |
| Idle head motion when the face is lost | damped jitter, eyes lead | head eases to rest and stays |
| Breathing / waiting motion | sinusoidal body offset, ~10 s | none |
| Body follows head (lean/twist) | yes | own torso solve (Full body); seated: forward/back lean from the face's distance, no sideways sway or twist |

## 5. How to add this without losing tracking (implemented: `native/src/solver/IdleAnimator`)

All idle animation is a **fallback or a small additive layer**; it never replaces a tracked value:
- **Blinks:** `max(camera blink, automatic blink)`. Automatic blinks fill gaps and can't hide a tracked blink. When the face is tracked, automatic blinking stays off unless the user enables it (VMagicMirror's `AutoBlinkDuringFaceTracking`).
- **Eye jitter and look-at:** added to the eye bones or look-at expressions. Today no tracking writes them (there is no iris tracking), so nothing is overwritten.
- **Idle head jitter:** only while the head is not tracked (head gate off). It fades out when tracking returns.
- **Breathing:** a small additive spine/chest rotation, about 1°, on top of the solved pose. In Full body mode the tracked torso still wins because the offset is tiny and additive. VMagicAllBody goes further than `WaitingBodyMotion`: breaths vary in length and depth, with an eased in-breath, a slowing out-breath, a pause and an occasional sigh. The neck and upper arms take the opposite rotation, so the head and arms keep their tracked direction.
- **Settings:** each part gets its own on/off setting, on by default except auto-blink while tracked.
