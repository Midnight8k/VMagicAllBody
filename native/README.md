# VMagic All Body: developer guide

How the Windows app is built, how it works inside, and how it is tested and released. It is written in C++20 with Qt 6.

**Only want to use the app?** Read the [user guide](../docs/user-guide.md).

## Contents

**Build**
- [Build from source](#build-from-source)
- [Command-line options](#command-line-options)
- [Where things are](#where-things-are)

**How it works**
- [Overview](#how-it-works)
- [Steady tracking](#steady-tracking)
- [Seated mode](#seated-mode)
- [Face](#face): expressions, gaze, blinks and eyebrows
- [Idle animation](#idle-animation)
- [Lip sync](#lip-sync)
- [Avatar rendering](#avatar-rendering-srcavatar)
- [Interface](#interface)
- [Control channels](#control-channels)

**Test and release**
- [Which check to run](#which-check-to-run)
- [Unit tests and coverage](#unit-tests-and-coverage)
- [Measured results](#verification)
- [Package](#distribution-standalone-exe)
- [Make a release](#make-a-release)
- [Known limits](#known-limits)

## Build from source

Run every command from the root of the repository, in PowerShell.

### You need

| Tool | For |
|---|---|
| Visual Studio Build Tools 2022 or newer, with the C++ desktop workload (MSVC) | Building |
| CMake 3.21 or newer, and Ninja | Building |
| Qt 6.10 for MSVC 2022 64-bit, with the **Multimedia** and **WebSockets** modules | Building. Expected at `C:\Qt\6.10.3\msvc2022_64`; set the `QT_DIR` environment variable if it is somewhere else |
| Python 3.12, with [uv](https://github.com/astral-sh/uv) or `venv` | Converting the tracking models, once |
| Node.js 22 or newer | The Stream Deck and extension checks only |
| [Inno Setup 6](https://jrsoftware.org/isinfo.php) | The installer only |

### 1. Fetch the native dependencies (once)

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\fetch_deps.ps1
```

This downloads ONNX Runtime 1.24.4 (DirectML build), DirectML 1.15.4 and miniz into `native\third_party\`.

### 2. Convert the tracking models (once)

The app runs Google's MediaPipe models, converted to ONNX. They aren't stored in the repository.

1. Download these files into `native\models\src\`:

   | File | Used for |
   |---|---|
   | [pose_detection.tflite](https://storage.googleapis.com/mediapipe-assets/pose_detection.tflite) | Finding the person |
   | [pose_landmark_lite.tflite](https://storage.googleapis.com/mediapipe-assets/pose_landmark_lite.tflite), [pose_landmark_full.tflite](https://storage.googleapis.com/mediapipe-assets/pose_landmark_full.tflite) and [pose_landmark_heavy.tflite](https://storage.googleapis.com/mediapipe-assets/pose_landmark_heavy.tflite) | The body, one for each **Pose model** setting |
   | [hand_landmark_full.tflite](https://storage.googleapis.com/mediapipe-assets/hand_landmark_full.tflite) | Hands and fingers |
   | [hand_landmarker.task](https://storage.googleapis.com/mediapipe-models/hand_landmarker/hand_landmarker/float16/latest/hand_landmarker.task) | The palm detector. Without it, Seated mode finds hands from the pose only |
   | [face_landmarker.task](https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/latest/face_landmarker.task) | The 478-point face mesh and the blendshape model |

2. Create the converter's environment:

   ```powershell
   uv venv --python 3.12 native\tools\.venv
   ```

   ```powershell
   uv pip install --python native\tools\.venv\Scripts\python.exe tensorflow==2.17.1 tf2onnx==1.16.1 onnx==1.17.0 onnxruntime==1.20.1 "numpy<2" "protobuf<5"
   ```

3. Convert:

   ```powershell
   native\tools\.venv\Scripts\python -I native\tools\convert_models.py
   ```

The converted models are written to `native\models\`, with a `models.json` that records what each one takes and returns.

### 3. Build and run

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\build.ps1
```

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\run.ps1
```

The first build sets up `build-native\` with `qt-cmake` and Ninja. `run.ps1` starts the app with Qt's DLLs on `PATH`, and passes any options on to it.

The build you make and an installed copy share the same saved settings.

## Command-line options

Pass these to `VMagicAllBody.exe` or `native\tools\run.ps1`. The [user guide](../docs/user-guide.md#start-up-options) has the options for everyday use.

| Option | What it does |
|---|---|
| `--selftest` | Runs the solver self-test |
| `--jitter` | Runs the jitter benchmark |
| `--image <photo> [--frames N] [--seated] [--cpu]` | Tracks a still image and prints the landmarks as JSON |
| `--render <file.vrm> --out <png> --pose <name>` | Draws the avatar to a file, in a [test pose](#draw-an-avatar-to-a-file) |
| `--voice <file.wav> [--calibrate <vowels.wav>]` | Prints the speech and vowels found in a 16-bit WAV file. The second file calibrates first: a, i, u, e and o, separated by pauses |
| `--probe-cameras` | Prints each camera's frame format and orientation |
| `--probe-mics` | Opens each microphone for a second and prints its level. Nothing is recorded |
| `--check-extension <file.vmabext>` | Checks an extension package without installing it |
| `--install-extension <file.vmabext>` | Asks whether to install this extension |
| `--crash-test` | Crashes on purpose, to check that a crash report is written |

All of them exit when they are done, except `--install-extension`.

**Seeing the output:** the app has no terminal window of its own, and PowerShell doesn't wait for it. `run.ps1` takes care of that. With the `.exe`, add `| Out-Host`.

## Where things are

```
VMagicAllBody/
├── native/                 The desktop app
│   ├── src/
│   │   ├── app/            Windows, settings, theme, Stream Deck channel, self-test
│   │   ├── tracking/       Pose, palm, hand and face models on ONNX Runtime
│   │   ├── solver/         From landmarks to a humanoid rig: filters, Seated mode, idle animation
│   │   ├── avatar/         VRM loader, spring bones and renderer
│   │   ├── audio/          Microphone and lip sync
│   │   ├── output/         VMC sender
│   │   └── extensions/     Extension channel, Extensions page, themes and store
│   ├── extensions/         For extension authors: guides, protocol, examples, AI control, packing tool
│   ├── store/              The themes in the store
│   ├── streamdeck/         Stream Deck plugin and its guide
│   ├── tests/              Unit tests and checks
│   ├── tools/              Scripts to build, run, package and convert models
│   ├── translations/       Qt Linguist files
│   ├── resources/          App icon
│   ├── installer/          Inno Setup script
│   ├── licenses/           License texts that ship with the app
│   └── models/             Converted models
├── docs/                   User guide, extension design and pictures
└── web/                    The first prototype, in the browser
```

The scripts make `native/third_party/`, the models, `native/tools/.venv/`, `build-native*/` and `dist/`. Git ignores them.

## How it works

```mermaid
flowchart LR
    cam["Webcam<br/>(Qt Multimedia)"] --> trk
    mic["Microphone"] --> voice["VoiceAnalyzer<br/>vowels · voicing · noise floor"]

    subgraph trk["Tracking thread · ONNX Runtime + DirectML"]
        direction TB
        pose["Pose<br/>detector + 33-point landmarks"]
        hands["Hands<br/>21 points each · palm detector when seated"]
        face["Face<br/>478-point mesh + 52 blendshapes"]
        pose --> hands
        pose --> face
    end

    trk --> solver["AvatarSolver<br/>filters · glitch rejection<br/>Seated mode · grounding"]
    voice --> solver
    idle["IdleAnimator<br/>blinks · gaze · breathing"] --> solver

    solver --> ext["ExtensionLayer<br/>blends in what extensions ask for"]
    ext --> vrm["VrmAvatar<br/>retarget · expressions · look-at<br/>constraints · spring bones"]
    vrm --> render["AvatarRenderer<br/>OpenGL 3.3 · MToon · outlines"]
    ext --> vmc["VmcSender<br/>OSC over UDP"]
    vmc --> apps["VSeeFace · Warudo<br/>VNyan · VMagicMirror"]
```

1. **Capture.** Qt Multimedia delivers camera frames. `TrackingWorker::submitFrame` keeps only the newest one, so tracking never falls behind.
2. **Tracking,** on its own thread. It takes about 8 ms per frame on an RX 7800 XT.
   - **Pose:** a detector finds the person. From then on, the 33-point landmark model follows its own region of interest (ROI) from frame to frame.
   - **Hands:** the first crop comes from the pose's wrist, index and pinky points, as in MediaPipe Holistic, so left and right are known. Then the hand model follows its own ROI.
   - **Face:** the first crop comes from the pose's face points. Then the 478-point mesh follows its own ROI. The blendshape model turns 146 of its points into 52 expression scores. That takes well under a millisecond on one CPU thread; more threads would only spin between frames.
3. **Solving,** on the GUI thread. `AvatarSolver` turns the landmarks into rotations of a normalized humanoid rig, in which no rotation is the rest pose. It filters noise, ignores points it can't trust, eases to a rest pose when a part is lost, and keeps the feet on the floor.
4. **Extensions.** `ExtensionLayer` blends in what extensions ask for. The [design](../docs/extensions-design.md) explains it.
5. **Output.** `VrmAvatar` puts the rig on the model's own bones and expressions, and `AvatarRenderer` draws it. `VmcSender` sends the same pose over the VMC Protocol.

## Steady tracking

Landmarks shake, jump and drop out. These measures keep that away from the avatar:

- **Glitch rejection:** a landmark that jumps is held until the next frame confirms the jump. Fast movements are never mistaken for glitches, so they don't stutter.
- **Visibility hysteresis:** a part needs the full threshold to start tracking, but only 60% of it to go on.
- **Short dropouts:** for up to 0.3 s, a missing pose, face or hand carries on from its last filtered values. Arms follow the pose through short dips in visibility, instead of freezing and jumping.
- **Hips at the edge of the image** don't switch on and off, and the avatar stays where it is when they come into view or leave it.
- **Two easing stages** between the solved and the shown pose, so 30 fps tracking doesn't judder at 60 fps.
- **One Euro filters with a low beta,** so noise alone doesn't open them. **Smoothing** trades steadiness against delay.

**Shoulder posture,** in both modes: the collarbones sit 5° raised, because a VRM's own rest pose looks slumped once the arms hang down. When an arm goes above shoulder height, its collarbone rises by about a third of the angle beyond horizontal, up to 25°. The arm keeps its tracked direction.

## Seated mode

**The torso isn't taken from the body pose.** Hips, spine and chest stay on the chair, and the avatar doesn't sway sideways, so noise can't shake the whole body. MediaPipe still guesses hips and knees below the edge of the image, often with high confidence. Those guesses are ignored too.

**Leaning** comes from the size of the face:
- The distance assumes about 9 cm between the outer eye corners and a typical webcam's field of view. Head turns and nods don't change it.
- 15 cm closer is about 13°. The limits are 30° forward and 15° back, and moves under 1.5 cm are ignored.
- The spine and chest share the lean. The head keeps its direction, and so do tracked arms.
- Without a face, the avatar eases upright within about a second.

**Shoulders** are measured against the ears, and compared with their resting height. Movements under 2 cm are ignored. The shoulders then hold still until yours move 1.5 cm, because loose clothing makes the landmarks wander. A real shrug shows within about half a second.

**Hands:**
- The palm detector searches the whole image for any hand that isn't tracked.
- A new hand goes to the side whose pose wrist is nearest. Without a wrist nearby, the hand model's left/right score decides.
- A track that jumps to the other hand is dropped, and so is one of two tracks on the same hand.
- An arm follows its hand even when the pose is unsure of the wrist, and when the elbow is just outside the image.

**Hand tracking stopped:** the hand models don't run, and the arms ease into a hands-on-lap pose. The same pose is used when the arms leave the image. Switching off **Hands & fingers** does the same while seated; in Full body mode it stops only the hand models.

**Changing mode** takes about 0.4 s. The camera glides along, to frame the torso from just above the hips to the top of the head.

## Face

Everything is measured against the user's own resting face, learned in the first second of face tracking and again by **Calibrate**.

### Expressions

- **Source:** the 52 scores of MediaPipe's blendshape model, which follow ARKit's names.
- **Happy and sad:** a smile gives happy. Mouth corners turned down give sad, more so with the inner eyebrows raised. A smile cancels sad.
- **Mouth:** an open jaw gives *A*, rounded open lips *O*, pursed lips *U*, and lips stretched wide and slightly open *E*. The camera can't tell *I* from *E*, so *I* comes only from the voice.
- **Filtering:** the filters have no speed term, so noise can't open them. The mouth has a faster one than happy and sad, to keep up with speech.
- **While talking,** a smile or a sad mouth has to be a little clearer.
- **VRoid's happy face** shuts the eyes, so only its eyebrow and mouth parts are used. The smiling closed eyes appear when the user closes their own. VMC sends plain `Joy`, so receivers do shut the eyes.
- **Without the blendshape model,** the shape of the mesh is used: mouth width for happy, and mouth opening and width for A, U and O.

### Gaze

- **Measurement:** where each iris sits between the corners of its eye, averaged over both eyes and relative to the head. The iris is the ruler, at 11.7 mm in nearly everyone, so small eyes turn as far as large ones. The range is 30° sideways and 20° up or down.
- **Fixations:** changes under 3° settle in slowly. The eyes jump to a bigger change once the next frame confirms it. The limit adapts to the measured noise.
- **Blinks and winks:** the gaze holds while the lids are closed. During a wink, the open eye is followed. If the eyes disagree, for example because of a reflection, the one closer to the last gaze is trusted.
- **Output:** the VRM's eye bones or its look expressions, with the model's own range maps. VMC sends `LeftEye` and `RightEye`.

### Blinks

- **Open** is how far the eyes open at rest, followed slowly afterwards.
- **Closed** starts at 45% of that, and adapts to how deep the user's blinks look to the camera.
- **Talking and smiling** push the lower lids up. A blink is the upper lid coming down, so the lower lid's part is left out.
- **Looking down** lowers the lids too, and is allowed for.
- **I wear glasses:** closed starts at 60%, single-frame glitches are dropped, and blinks and eye movements arrive about one frame later.

### Eyebrows

- **Measurement:** the height above the line through the eye corners, divided by the distance between the eyes. Head turns, distance, blinks and talking don't change it.
- **Perfect Sync avatars** (`BrowDownLeft`, `BrowOuterUpRight`, `BrowInnerUp` and so on): each side on its own.
- **VRoid avatars:** the morph targets `Fcl_BRW_Surprised` and `Fcl_BRW_Angry`, both sides together.
- **While happy or sad,** the eyebrows ease off, as those expressions have their own.
- **VMC** sends the Perfect Sync names. Receivers use them only if their model has them.

## Idle animation

Modelled on VMagicMirror. It never changes a tracked bone, and the self-test checks that.

| Part | Details |
|---|---|
| Automatic blinks | Every 3 to 12 s, a fifth of them double. Close 0.05 s, hold 0.04 s, open 0.1 s |
| Blinks on movement | When the head turns more than 25°, and 30% of the time when speech starts. At most one every 2 s |
| Eye movements | Every 0.4 to 2 s. The eyes look down slightly while closed |
| Eye contact | The eyes counter the head's turn, up to 25° |
| Head drift | A few degrees, the eyes leading. It eases back when tracking returns |

**Breathing** follows breathing at rest rather than a plain sine:
- 13 to 18 breaths a minute, each a little different in length and depth
- a quicker in-breath, an out-breath that slows as it ends, then a short pause
- a deeper breath every 30 to 75 s
- quick in-breaths and long out-breaths while talking
- 1 to 2° at the chest, a fraction of a degree at the shoulders, and about a degree on a deep breath

The head and arms keep their direction.

## Lip sync

`src/audio/VoiceAnalyzer`, written from scratch, runs every 10 ms:

- **Vowel:** a spectral envelope from linear prediction (LPC), compared with templates. They were made by synthesising each vowel at several vocal-tract sizes and two pitches. Vowel calibration replaces them with the user's own.
- **Speech or not:** only voiced sound counts, found by its pitch. Fans and typing have none.
- **Noise floor:** learned continuously.

While the user talks, the voice picks the vowel, and the mouth opens as far as the wider of camera and voice. In silence, the camera decides alone. VMC sends `A I U E O`.

## Avatar rendering (`src/avatar/`)

- **`GltfModel`** reads the `.vrm` (binary glTF) without third-party libraries: nodes, skins, morph targets, sparse accessors, materials, `KHR_texture_transform`, and embedded PNG and JPEG textures. Every index and buffer range is checked.
- **`VrmAvatar`** handles VRM 0.x (`VRM`) and VRM 1.0 (`VRMC_vrm`):
  - the humanoid map, with each version's bone names
  - retargeting onto the model's own bones, with three-vrm's formula. VRM 0.x models are turned 180° to face the camera
  - hip movement, scaled to the avatar's size
  - expressions, eyebrows and look-at
  - VRM 1.0 node constraints (roll, aim and rotation), which drive twist and sleeve bones
- **`SpringBones`** moves hair and clothes in UniVRM's way: Verlet integration with sphere and capsule colliders, in steps of 1/60 s. It handles VRM 0.x's Unity-space offsets.
- **`AvatarRenderer`** draws with OpenGL 3.3:
  - skinning on the GPU. Morph targets are blended on the CPU, and uploaded only when they change
  - MToon 0.x and 1.0 toon shading: shade colour and texture, shift and toony, rim light, emission
  - inverted-hull outlines with the width mask, in world or screen units
  - opaque, cutout and blended materials, sorted by render queue

### Draw an avatar to a file

```powershell
native\tools\run.ps1 --render my.vrm --out out.png --pose test
```

| `--pose` | What it shows |
|---|---|
| `rest`, `test` | The rest pose, or a test pose |
| `seated` | Seated mode's pose, with its camera |
| `leanstill`, `leanforward`, `leanback` | Seated, from the side: sitting still, 15 cm closer, 10 cm further away |
| `armsup` | The left arm raised high, to check the shoulders |
| `face`, `look`, `gaze` | Close up: eyes straight ahead, turned 25° left and 10° up, or following tracked irises |
| `browsup`, `browsdown` | Close up: eyebrows raised or lowered |
| `happy`, `happyshut`, `sad` | Close up: happy, happy with the user's eyes closed, sad |
| `swing` | 3 s of spring bones. Fails if a transform isn't finite |

## Interface

Qt Widgets with the Fusion style, following **Fluent 2**, the design language of Windows 11.

- **Colours** come only from tokens named after Fluent 2, in `src/app/Theme.h`. No widget has a colour of its own. The Windows accent colour is adjusted, if needed, to keep 4.5:1 contrast.
- **Type** is Segoe UI Variable on a Minor Third scale with a 16 px body, in points so that it follows the display's scaling. A screen uses three sizes at most.
- **Switches** are checkboxes to a screen reader. The knob moves in 150 ms, or at once if animation effects are off in Windows.
- **Focus:** the keyboard shows a focus ring, and a mouse click never leaves one behind.
- **Dropdowns** don't change when a page is scrolled over them. Long names are shortened with "…" until the list is open.

The unit tests check contrast, names for screen readers, and that nothing is cut off at 200% text size.

### Translations

The texts are in `native/translations/vmagicallbody_<language>.ts` and are compiled into the exe. After adding or changing interface text:

1. Refresh the files:

   ```powershell
   cmake --build build-native --target update_translations
   ```

2. Translate the new entries, in Qt Linguist or a text editor.

The build reports how many are left. Untranslated text shows in English.

Any Portuguese gets Brazilian Portuguese, and any Chinese gets Simplified Chinese. Vowel calibration uses example words from each language.

### App icon

`resources/app_icon.png` is the 512 px master. `app_icon.ico` has 9 sizes from 16 to 256 px, and is compiled in through `app.rc.in`. The 16, 32, 48 and 256 px PNGs are the window icon. To change the icon, make all of these again from a new square picture.

## Control channels

The app can be controlled by other programs in three ways. All of them listen on `127.0.0.1` only and refuse websites.

| Channel | Address | Read more |
|---|---|---|
| **Stream Deck and simple tools** | `ws://127.0.0.1:39590` | [Protocol](streamdeck/README.md#protocol) |
| **Extensions** | A free port, and only while there is an extension to run | [Protocol](extensions/PROTOCOL.md) |
| **AI control (MCP)** | Port 39591, and only while that extension is on | [Guide](extensions/mcp-server/README.md) |

## Which check to run

| Check | Command | What it covers |
|---|---|---|
| **Unit tests and coverage** | `native\tools\coverage.ps1` | The app's code, without a real camera or microphone. [More](#unit-tests-and-coverage) |
| **Solver self-test** | `native\tools\run.ps1 --selftest` | 62 checks with synthetic poses and voices. [More](#solver-self-test) |
| **Jitter benchmark** | `native\tools\run.ps1 --jitter` | Shaking, jumps and lag. [More](#jitter-benchmark) |
| **Against Google's trackers** | `native\tools\.venv\Scripts\python -I native\tests\compare_reference.py native\tests\data\pose.jpg` | How close the landmarks are. Needs a build, and `mediapipe` in the venv. [More](#compared-with-google) |
| **Package** | `native\tests\check_package.ps1` | The finished package. [More](#check-the-package) |
| **Pop-out window** | `native\tests\check_avatar_window.ps1 -Vrm <file>` | Transparency and clicks going through |
| **OBS, recommended method** | `native\tests\check_obs_wgc.ps1 -Vrm <file>` | What *Windows 10 (1903 and up)* captures: the avatar with transparency, or on the solid colour |
| **OBS, BitBlt** | `native\tests\check_obs_capture.ps1 -Vrm <file>` | What BitBlt captures: nothing while transparent, the avatar on the solid colour |
| **Extensions** | `node native\tests\check_extensions.mjs` | The running app, seen from an extension: tokens, permissions, poses and commands. The top of the file says how to connect it |
| **Control channel** | `node native\tests\check_remote_control.mjs` | Commands, state, errors and refused web pages. Needs the app running |
| **Stream Deck plugin** | `node native\tests\check_streamdeck_plugin.mjs [offline]` | The plugin's own code with a fake Stream Deck. Needs the app running, or closed for `offline` |

The code was also reviewed with the Qt Company's `qt-cmake-project` and `qt-cpp-review` agent skills, which are in `.claude/skills/`.

## Unit tests and coverage

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\coverage.ps1
```

This builds the tests in `build-native-coverage\`, runs them together with the self-test, and prints how much of each file in `src\` they ran. It fails if a test fails, or if coverage is below 80%.

| Option | What it does |
|---|---|
| `-Open` | Opens the report in the browser, with the lines that no test runs |
| `-Minimum <percent>` | Changes the limit |
| `-Only unit`, `-Only app` | Runs only the unit tests, or only the app's own checks |

The report, a Cobertura file and the history of results are in `build-native-coverage\coverage\`.

The tests are in `tests\unit\`, written with Qt Test:

| Program | What it covers |
|---|---|
| `tst_avatar` | Reading VRM files (broken ones too), posing, expressions, constraints, hair, drawing |
| `tst_tracking` | Cropping, the models on the pictures in `tests\data`, the tracking worker |
| `tst_services` | VMC output, the Stream Deck channel, single start, log and crash reports, languages, microphone input |
| `tst_extensions` | Manifests, tokens, permissions, commands, requests, guides, poses, message limits, slow programs, moving the avatar |
| `tst_extension_install` | Packages (hostile ones too), installing, updating and removing, programs that exit, hang or leave others behind, the Extensions page |
| `tst_mcp_server` | The finished AI control package: its key, both generations of MCP, every tool, wrong requests, the program for Claude Desktop |
| `tst_themes` | Theme packages (bad ones too), the contrast of what each theme really draws, the store |
| `tst_widgets` | Theme, the Appearance window, keyboard and screen reader support, camera preview, avatar windows, vowel calibration |
| `tst_mainwindow` | Every setting, a name for every control, large text, opening avatars, camera frames, extensions, errors, restoring the settings |

**They leave your PC alone.** The tests never open your camera or microphone; pictures and sound are played into the app instead. They don't touch your settings, log or running app, and show no window. To check a real camera or microphone, use `--probe-cameras` and `--probe-mics`.

**To add a test program,** create `tests\unit\tst_<name>.cpp` and list it in `tests\unit\CMakeLists.txt`. `TestSupport.h` has shared helpers, such as a complete little avatar (`testVrm()`) that a test can change or break.

## Verification

### Jitter benchmark

`run.ps1 --jitter` tracks 30 s of slow motion with noise like MediaPipe's: landmarks off by 1 to 2 cm, one-frame glitches of 8 cm, elbows that come and go, and hands missing 5% of the time.

At the default **Smoothing**, before and after the measures in [Steady tracking](#steady-tracking):

| | Flicks per minute | Shake (1.00 is none) |
|---|---|---|
| Wrist | 29 → 0 | 1.52 → 1.13 |
| Fingers | 10 → 0 | 1.73 → 1.32 |
| Forearm | 6 → 0 | 1.82 → 1.26 |

*Shake* is the path a bone took, divided by the true path. The cost is a little more lag: 16.7° → 18.1° on an arm swinging at 1.5 Hz.

The benchmark also prints judder, which is how much the speed of an even movement jumps between frames, and how much the seated upper body moves while the person sits still.

### Compared with Google

`tests/compare_reference.py` compares the landmarks with those of the official MediaPipe Tasks.

| Picture | Result |
|---|---|
| `pose.jpg` | Body: median error 2.6% of torso length |
| `portrait.jpg` | Face: median error 1.1% of the distance between the eyes. Blendshape scores differ by 0.011 on average |

The script ends with `MISMATCH` for `portrait.jpg`, which is expected: the legs are outside the picture, so both trackers guess them, and the body error is 7.5%.

### Hands in Seated mode

`run.ps1 --image <photo> --seated` prints each hand's position and left/right score.

| Picture | Full body | Seated |
|---|---|---|
| `thumb_up.jpg` | 0 hands | 1 hand |
| `pose.jpg`, cropped from the chest up | 0 hands | 2 hands, each on the correct side |

### Lip sync results

Mouth opening follows the voice reliably. The vowel is a best guess, which calibration improves.

| Test | Built-in vowels | Calibrated |
|---|---|---|
| Synthetic vowels, at two pitches and two sample rates | 20 of 20 | |
| English words from Windows' text-to-speech, a male and a female voice | 5 of 10 | 7 of 10 |
| A synthetic voice far from the templates | 2 of 5 | 5 of 5 |

- Steady noise and typing-like clicks never count as speech.
- "Zoo" is heard as *e* or *i*, because English says it further forward than a Japanese *u*.

### Solver self-test

`run.ps1 --selftest` checks:

- **Body:** rest pose, mirroring, elbow and knee hinges, grounding, finger curl, head turn, and the head's place that extensions can read
- **Seated mode:** the pose, ignoring guessed hips, no sway, leaning, shrugs and tilts, loose clothing, arms following hands, stopping and starting hand tracking, and going back to Full body
- **Steadiness:** glitch rejection, a run of the jitter benchmark in both modes, sitting still, even movement, hips at the edge of the image, short dropouts
- **Lip sync:** vowels, noise and typing, mixing camera and voice, calibration
- **Idle animation:** each part, and that tracked bones and blinks are left alone
- **Expressions:** happy, sad, neither, and each mouth shape; a resting smile that isn't happy; switches and sensitivity; no movement from noise
- **Eyes:** direction, blinks, winks, small eyes, glasses, 80 s of talking, a happy face that leaves the eyes open, and starting with the eyes shut
- **Eyebrows:** raising and frowning, each side, strength, and stillness through head turns, blinks and 12 noise sequences
- **Languages:** the choice from Windows' languages, and that every translation loads

## Distribution (standalone .exe)

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\package.ps1
```

This makes a Release build in `build-native-release\`, installs it with `cmake --install`, and creates these in `dist\`:

| Output | What it is |
|---|---|
| `VMagicAllBody\` | A folder of about 230 MB that runs on any Windows 10 or 11 x64 PC. It needs no Qt, Visual Studio or VC++ redistributable |
| `VMagicAllBody-<version>-setup.exe` | The installer, about 90 MB. It needs no administrator, and updates an older copy. Without Inno Setup it is skipped, with a warning |
| `VMagicAllBody-<version>-win64.zip` | The folder as a zip, about 110 MB, for use without installing |
| `VMagicAllBody\StreamDeck\VMagicAllBody.streamDeckPlugin` | The Stream Deck plugin |
| `symbols\VMagicAllBody-<version>.pdb` | Debug symbols. **Keep them for every release, and don't share them.** They make that version's crash reports readable: open the `.dmp` in Visual Studio with the matching `.pdb` |

The folder holds the exe, Qt's DLLs and plugins with the FFmpeg camera backend (from `qt_generate_deploy_app_script`), ONNX Runtime, DirectML, the models, the Visual C++ runtime, the store and the license texts.

### Check the package

Close the app, then run:

```powershell
powershell -ExecutionPolicy Bypass -File native\tests\check_package.ps1
```

It runs the packaged exe with only Windows on `PATH`, and checks:
- the self-test, GPU inference, rendering, microphones, the store and extension packages
- the main window opening and closing, with no terminal, and a second start handing over to the first
- the Stream Deck channel and the plugin file
- the log, a crash report and the license texts

## Make a release

1. Raise `VERSION` in `CMakeLists.txt` and the badge in the root README. Update `CHANGELOG.md`. The exe, the About section, the log, the zip and the installer take the version from `CMakeLists.txt`.
2. Run `tools\coverage.ps1`. Then close the app, and run `tools\package.ps1` and `tests\check_package.ps1`.
3. Commit, and push to `main`.
4. On GitHub, draft a release with the tag `v<version>` on `main`. Attach the setup file, and put its SHA-256 (`Get-FileHash`) in the notes.
5. Publish it. Download the setup file and compare its SHA-256.
6. Keep the `.pdb`.

The download link in the README always leads to the latest release. The files aren't code-signed yet, so Windows SmartScreen warns the first people who download the installer.

## Known limits

The [main README](../README.md#known-limits) has the limits that users notice. For developers:

- **VMC bone positions** come from a built-in average rig. Receivers apply the rotations to the model's own bones.
- **Not drawn yet:** normal maps, MatCap, UV animation, shadows and first-person mesh annotations.
- **Skins** with more than 256 joints are refused, with a message.
- **Hands in Full body mode** are found from the pose only. They are usually too small in the image for the palm detector.
- **Some VRoid models** have a subtle sad shape. The avatar's own shapes are used as they are.
