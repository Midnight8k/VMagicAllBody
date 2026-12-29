# VMagic All Body: web prototype

> **This is the first prototype, kept for reference.** To use VMagic All Body, get the [desktop app](../README.md), which has replaced it.

Full-body webcam tracking for VRM avatars in the browser. It tracks body, arms, legs, hands and fingers, plus head and facial expressions.

## Run

From the root of the repository:

```powershell
python -m http.server 8080 --bind 127.0.0.1 --directory web
```

1. Open http://localhost:8080. Browsers allow the camera only over `localhost` or `https`.
2. Click **Start webcam**, or pick a **Video file…** to test with a recording.
3. Load your own avatar with **Open VRM…**, or drag a `.vrm` onto the 3D view. VRM 0.x and 1.0 both work.

## Stack
- **three.js 0.169** with **@pixiv/three-vrm 3.1** for rendering and the normalized humanoid rig
- **MediaPipe Tasks Vision 0.10.14** (GPU delegate, CPU fallback):
  - Pose Landmarker: 33 points with metric world coordinates
  - Hand Landmarker: 21 points per hand
  - Face Landmarker: 52 blendshapes plus a head transform matrix

Everything loads from CDNs, so there is no build step.

## How it works (`src/solver.js`)
1. **Coordinates.** MediaPipe world landmarks (x right, y down, z away) are converted to avatar space (left, up, forward). That space is measured from the loaded model's rest pose. Mirror mode negates x and swaps the left/right landmarks.
2. **Torso.** The hips and chest get orthonormal bases from the hip line, the shoulder line, and the hip→shoulder up vector. The spine takes half of the twist.
3. **Arms and legs.** Each bone is aimed at its landmark segment, measured from its parent's current rotation. For the upper bones, the twist comes from the bend plane (cross of upper and lower segments), so elbows hinge forward and knees backward.
4. **Hands.** The palm basis is wrist→middle knuckle plus pinky→index knuckle. If no hand is detected, the pose model's wrist, index and pinky points give a coarse fallback. Each finger bone is aimed along its landmark segment.
5. **Head and face.** The face transform matrix sets the head rotation (split between neck and head, with a calibration offset). Blendshapes map to the VRM `blink*`, `aa`, `ou`, `oh` and `happy` expressions.
6. **Root.** The hips follow the person's sideways movement in the image, scaled to metres by shoulder width. "Keep feet on floor" lifts or lowers the hips so the lowest foot stays at floor height.
7. **Robustness, borrowed from VMagicMirror.** One Euro filtering on every landmark. A body part only takes control after 3 confident frames. On loss it holds for 0.25 s, then eases back to a rest pose (arms down). Hands are matched to the pose's wrists instead of trusting the handedness label. Hands and face can optionally alternate frames to save time.

## Verify
**Run solver self-test** (Status panel) builds synthetic landmarks from the avatar's own skeleton. It checks:
- the rest pose stays at rest (mirror on and off)
- forearm forward, arms overhead, knee bend and finger curl
- grounding keeps the feet on the floor

## Known limits
- One person only. Depth from a single camera is noisy, especially forearms pointing at the camera.
- MediaPipe's left/right blendshape naming is not verified against a real face. Blinks are linked when similar, which hides most of this.
- No eye gaze from blendshapes yet. The eyes look at the camera.
- No VMC Protocol output, since browsers can't send UDP. The desktop app has it.
