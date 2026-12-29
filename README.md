# VMagic All Body: full-body webcam tracking for VTubers

**VMagic All Body is a free Windows app for VTubers that does full-body motion capture with one ordinary webcam.** It tracks your body, arms, legs, hands, fingers, face, eyes and eyebrows, and animates your VRM avatar live. You don't need a VR headset, trackers or a mocap suit. Show the avatar in OBS, or stream the pose to VSeeFace, Warudo, VNyan or VMagicMirror over the VMC Protocol.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/modern_ui_dark.png">
  <source media="(prefers-color-scheme: light)" srcset="docs/screenshots/modern_ui_light.png">
  <img alt="VMagic All Body, a webcam motion capture app for VTubers, with a VRM avatar in Seated mode and the body, hand and face tracking settings" src="docs/screenshots/modern_ui_dark.png">
</picture>

![Version](https://img.shields.io/badge/version-0.3.0-2ea043)
![Platform](https://img.shields.io/badge/platform-Windows%2010%20%2F%2011%20x64-0078d4)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599c)
![Qt](https://img.shields.io/badge/Qt-6.10-41cd52)
![ONNX Runtime](https://img.shields.io/badge/ONNX%20Runtime-DirectML-7f52ff)

**[Download for Windows](https://github.com/Midnight8k/VMagicAllBody/releases/latest)** · [What is new](CHANGELOG.md)

> ### 🤖 Let an AI run your avatar and OBS together
> VMagic All Body has its own **MCP server**, so Claude, Codex and other AI assistants can use the whole app for you. Give the same assistant an MCP server for OBS as well, and one request covers both:
>
> *"Pop out my avatar, switch OBS to my Just Chatting scene, start recording and make the avatar wave."*
>
> **[Set it up](#ai-control-with-obs)** · From version 0.4.0, not released yet

---

## Contents

- [Features](#features)
- [Download and install](#download-and-install)
- [Using it](#using-it)
- [Build from source](#build-from-source)
- [Repository layout](#repository-layout)
- [How it works](#how-it-works)
- [Integrations](#integrations)
- [Command-line options](#command-line-options)
- [Testing and verification](#testing-and-verification)
- [Questions and answers](#questions-and-answers)
- [Known limits](#known-limits)
- [Documentation](#documentation)
- [Third-party components](#third-party-components)
- [License](#license)

## Features

| | |
|---|---|
| **Full body or seated** | *Full body* tracks everything in frame. *Seated* is built for a desk webcam: the torso stays planted on the chair, you lean forward and back with your face's distance, shrugs move the shoulders, and the hands find their way back in as soon as they come into view. Switch any time with **Ctrl+B**. |
| **Hands and fingers** | 21 points per hand. In Seated mode a palm detector searches the whole image, so hands are picked up without waiting for the body pose. **Ctrl+H** rests the hands on the lap while you type or eat. |
| **Face** | A 478-point face mesh with irises, plus Google's blendshape model scoring 52 expressions every frame. That drives blinks, the A/I/U/E/O mouth shapes, happy and sad, eyebrows (Perfect Sync or VRoid shapes) and eye gaze. |
| **Lip sync from your voice** | A from-scratch voice analyser (LPC envelope, pitch-based voicing, adaptive noise floor) picks the vowel every 10 ms. Fans and typing don't open the mouth. A short calibration teaches it your own vowels. |
| **Alive when idle** | Blinks, small eye movements, eye contact with the viewer, head drift and natural breathing with occasional sighs, modelled on VMagicMirror. Idle motion never overrides a tracked bone. |
| **Steady, not laggy** | One Euro filtering, glitch rejection, visibility hysteresis and short dropout holds. On the built-in jitter benchmark, wrist flicks went from 29 per minute to 0, with only slightly more lag in fast motion. |
| **Its own VRM renderer** | VRM 0.x and 1.0 loaded without third-party libraries. MToon toon shading, outlines, spring-bone hair and clothes, and VRM 1.0 node constraints, on OpenGL 3.3. |
| **GPU inference** | Pose, hand, palm and face models run on ONNX Runtime with DirectML, about 8 ms per frame on an RX 7800 XT. The CPU is available as a fallback. |
| **Desktop mascot** | **Pop out avatar** puts the avatar in a borderless, see-through, click-through window that OBS can capture with transparency. |
| **Stream Deck** | A bundled plugin switches modes, toggles hand tracking and calibrates, even while OBS or a game has the focus. |
| **Extensions (early)** | Separate programs that read the live pose, move the avatar and use the app's controls, installed from one file after you approve what they may do. [Make your own](native/extensions/README.md). |
| **AI control (MCP)** | From version 0.4.0, not released yet: an extension in the store lets Claude, Codex and other AI assistants use the whole app for you: settings, camera, avatar, poses and animations. With an MCP server for OBS beside it, one assistant [runs your avatar and OBS together](#ai-control-with-obs). Generate a key and follow the instructions in the app. [How it works](native/extensions/mcp-server/README.md). |
| **Themes** | A built-in store with four themes: Frutiger Aero, Handwritten, Windows 11 and OpenDyslexic. Each has a light and a dark version that is checked for contrast. [Make your own](native/extensions/THEMES.md). |
| **Polished UI** | Fluent 2 (Windows 11) design, live light and dark themes, your Windows accent colour, and six languages: English, Português (Brasil), Español, Français, 日本語 and 简体中文. |
| **Accessible** | Any installed font, text up to 200%, a high-contrast look (or your Windows contrast theme), full keyboard access, and names and announcements for screen readers. |

<p align="center">
  <img alt="Seated mode: the camera frames the avatar's torso from just above the hips to the top of the head" src="docs/screenshots/seated_torso_camera.png" width="420">
  <br><em>Seated mode frames the torso, the way a desk webcam sees you.</em>
</p>

## Download and install

1. Download **VMagicAllBody-&lt;version&gt;-setup.exe** from the [latest release](https://github.com/Midnight8k/VMagicAllBody/releases/latest) and run it. It needs no administrator.
2. Windows may show **"Windows protected your PC"**, because the app is new and not code-signed. If you trust the download, choose **More info**, then **Run anyway**. The release page gives the installer's SHA-256, so you can check the file first.
3. Start **VMagic All Body** from the Start menu.

To update, run the newer installer: your settings and extensions are kept. To remove the app, use **Installed apps** in Windows Settings.

**You need:**
- Windows 10 or 11, 64-bit
- A webcam. A microphone is optional, for lip sync.
- A DirectX 12 GPU for DirectML inference is recommended. The CPU works too, more slowly.
- A `.vrm` avatar (VRM 0.x or 1.0), for example one made in VRoid Studio

## Using it

1. **Load your avatar:** open a `.vrm` with **Open VRM…** on the Avatar page, or drop it on the window. The last avatar reopens automatically.
2. **Start the camera** and pick **Full body** (stand back so you are fully in frame) or **Seated** (desk framing, chest up).
3. **Calibrate** (Tracking page) while sitting or standing normally and looking straight at the screen. This sets your resting face, gaze, eyebrow height, sitting distance and shoulder height.
4. Optionally turn on **Move the mouth when I talk** on the Voice page, and run **Calibrate vowels…**.
5. Show the avatar on stream: capture the main window, chroma-key the solid background, or use **Pop out avatar** (see [OBS](#obs)).

| Shortcut | Action |
|---|---|
| **Ctrl+B** | Switch between Full body and Seated, from any of the app's windows |
| **Ctrl+H** | Start or stop hand tracking (Seated mode) |
| **Esc** | Bring the popped-out avatar back to the main window |
| Scroll / Ctrl+scroll / Shift+scroll | In the pop-out window: zoom / resize the window / turn the avatar. Double-click resets. |

Every feature, setting and default is described in the [native app guide](native/README.md#using-the-app).

## Build from source

**You need:**
- Visual Studio Build Tools 2022 or newer (MSVC, C++ desktop workload)
- CMake 3.21 or newer, and Ninja
- Qt 6.10 for MSVC 2022 64-bit with the **Multimedia** and **WebSockets** modules, by default at `C:\Qt\6.10.3\msvc2022_64` (override with the `QT_DIR` environment variable)
- Python 3.12 (with [uv](https://github.com/astral-sh/uv) or `venv`), only for the one-time model conversion
- Node.js 22 or newer, only for the Stream Deck and extension checks
- [Inno Setup 6](https://jrsoftware.org/isinfo.php), only for making the installer

All commands run from the repository root in PowerShell.

### 1. Fetch the native dependencies (once)

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\fetch_deps.ps1
```

This downloads ONNX Runtime 1.24.4 (DirectML build) and DirectML 1.15.4 from nuget.org into `native\third_party\`.

### 2. Convert the tracking models (once)

The app runs Google's MediaPipe models converted to ONNX. They aren't stored in the repository.

1. Download these files from `https://storage.googleapis.com/mediapipe-assets/` into `native\models\src\`:
   - `pose_detection.tflite`
   - `pose_landmark_lite.tflite`, `pose_landmark_full.tflite`, `pose_landmark_heavy.tflite`
   - `hand_landmark_full.tflite`
   - `hand_landmarker.task` (provides the palm detector for Seated mode)
   - `face_landmarker.task` (provides the 478-point face mesh and the blendshape model)
2. Create the converter environment:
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

The converted models land in `native\models\`. `native\models\models.json` records each model's expected inputs and outputs.

### 3. Build and run

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\build.ps1
```

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\run.ps1
```

The first build configures `build-native\` with `qt-cmake` and Ninja. `run.ps1` starts the app with Qt's DLLs on `PATH` and passes any arguments through.

### 4. Make a standalone package (optional)

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\package.ps1
```

This makes an optimised Release build and produces:

| Output | What it is |
|---|---|
| `dist\VMagicAllBody\` | A self-contained folder (about 230 MB). It runs on any Windows 10/11 x64 PC without Qt, Visual Studio or the VC++ redistributable. |
| `dist\VMagicAllBody-<version>-setup.exe` | The installer (about 90 MB): Start menu entry, uninstaller, updates in place, no administrator needed. Building it needs [Inno Setup 6](https://jrsoftware.org/isinfo.php). |
| `dist\VMagicAllBody-<version>-win64.zip` | The same folder zipped (about 110 MB), for use without installing. |
| `dist\symbols\VMagicAllBody-<version>.pdb` | Not for sharing. Keep it for each release: it makes that version's crash reports readable. |
| `dist\VMagicAllBody\StreamDeck\VMagicAllBody.streamDeckPlugin` | The Stream Deck plugin, ready to double-click. |

### Trying the web prototype

```powershell
python -m http.server 8080 --bind 127.0.0.1 --directory web
```

Then open http://localhost:8080. See [web/README.md](web/README.md).

## Repository layout

```
VMagicAllBody/
├── native/                       The desktop app (C++20, Qt 6). This is the main product.
│   ├── src/
│   │   ├── app/                  Windows, settings pages, theme, Stream Deck control server, self-test
│   │   ├── tracking/             Pose, palm, hand and face models on ONNX Runtime + DirectML
│   │   ├── solver/               Landmarks → humanoid rig: filtering, seated mode, idle animation
│   │   ├── extensions/           Channel for extension programs, the Extensions page, themes and the store
│   │   ├── avatar/               glTF/VRM loader, spring bones, MToon renderer (GLSL shaders)
│   │   ├── audio/                Microphone input and the lip-sync voice analyser
│   │   └── output/               VMC Protocol sender (OSC over UDP)
│   ├── extensions/               For extension authors: guides, protocol, two examples, Body Sway, AI control (MCP), packing tool
│   ├── store/                    What the store offers: the four themes
│   ├── streamdeck/               Stream Deck plugin (plain HTML/JS, no build step) and its guide
│   ├── translations/             Qt Linguist .ts files: pt_BR, es, fr, ja, zh_CN
│   ├── resources/                App icon in every size
│   ├── installer/                Inno Setup script of the installer
│   ├── licenses/                 License texts that ship with the app
│   ├── models/                   Converted ONNX models (generated, not committed; see above)
│   ├── tools/                    build, run, package, fetch_deps and model-conversion scripts
│   ├── tests/                    Unit tests, package, OBS, extension and Stream Deck checks, test images
│   └── README.md                 Full user guide and technical reference for the app
├── web/                          The original browser prototype (three.js + MediaPipe, no build step)
└── docs/                         Screenshots, the extension design and research notes
```

`native/third_party/`, `native/models/*.onnx`, `native/tools/.venv/` and all build output (`build-native*/`, `dist/`) are regenerated by the scripts and are kept out of git.

## How it works

```mermaid
flowchart LR
    cam["Webcam<br/>(Qt Multimedia)"] --> trk
    mic["Microphone"] --> voice["VoiceAnalyzer<br/>LPC vowels · voicing · noise floor"]

    subgraph trk["Tracking thread · ONNX Runtime + DirectML"]
        direction TB
        pose["Pose<br/>detector + 33-point landmarks"]
        hands["Hands<br/>21 points each · palm detector when seated"]
        face["Face<br/>478-point mesh + 52 blendshapes"]
        pose --> hands
        pose --> face
    end

    trk --> solver["AvatarSolver<br/>One Euro filters · glitch rejection<br/>seated mode · grounding"]
    voice --> solver
    idle["IdleAnimator<br/>blinks · gaze · breathing"] --> solver

    solver --> vrm["VrmAvatar<br/>retarget · expressions · look-at<br/>constraints · spring bones"]
    vrm --> render["AvatarRenderer<br/>OpenGL 3.3 · MToon · outlines"]
    solver --> vmc["VmcSender<br/>OSC over UDP"]
    vmc --> apps["VSeeFace · Warudo<br/>VNyan · VMagicMirror"]
```

1. **Capture.** Qt Multimedia feeds camera frames to a worker thread that keeps only the newest frame, so tracking never falls behind.
2. **Tracking.** A pose detector finds the person, then each landmark model follows its own region of interest from frame to frame. Hand and face crops are seeded from the pose's wrist and face points (MediaPipe Holistic style), so left and right are always known. The blendshape model is tiny and runs on the CPU in well under a millisecond.
3. **Solving.** `AvatarSolver` retargets the landmarks onto a normalized humanoid rig. It filters noise, gates on confidence, rejects one-frame glitches, eases to a rest pose when a part is lost, and keeps the feet on the floor. Seated mode, voice lip sync and the idle animator are layered on here.
4. **Output.** `VrmAvatar` maps the rig onto the model's own bones and expressions. `AvatarRenderer` draws it, and `VmcSender` streams the same pose over the VMC Protocol.

The full pipeline, the flick-reduction measures and the renderer are described in [native/README.md: How it works](native/README.md#how-it-works) and [Avatar rendering](native/README.md#avatar-rendering-srcavatar).

## Integrations

### VMC Protocol (VSeeFace, Warudo, VNyan, VMagicMirror)

1. On the Output page, tick **Send to VSeeFace / Warudo / VMagicMirror**. The default target is `127.0.0.1:39539`.
2. Enable the VMC receiver on the same port in the receiving app.

Bones, blinks, `A I U E O`, `Joy`, `Sorrow`, eye bones (`LeftEye`, `RightEye`) and Perfect Sync eyebrow names are sent.

### OBS

To capture the popped-out avatar with transparency, add a **Window Capture** source:
- **Window:** `[VMagicAllBody.exe]: VMagic All Body avatar`
- **Capture Method:** **Windows 10 (1903 and up)**. Don't leave it on *Automatic*: for this window Automatic picks BitBlt, which captures only black.
- Untick **Capture Cursor**. The window's size is the capture resolution, and **Ctrl+scroll** on the avatar resizes it.

If you need BitBlt, right-click the avatar and choose **Background → Solid colour (for OBS capture)**, then add a **Chroma Key** filter in OBS.

### AI control, with OBS

An AI assistant can use several MCP servers at once. With one for VMagic All Body and one for OBS, it can prepare and run your stream across both apps from a single request.

| MCP server | What the assistant can do with it | Where it comes from |
|---|---|---|
| **AI control** | Settings, camera, calibration, avatar, poses, animations, and the pop-out window that OBS captures | The app's **Store** |
| **One for OBS** | Scenes, sources, recording and streaming, depending on the server | Made by others, for example [royshil/obs-mcp](https://github.com/royshil/obs-mcp) or [xDarkzx/OBS_MCP](https://github.com/xDarkzx/OBS_MCP) |

**Set it up:**
1. In VMagic All Body, install **AI control** from the **Store**. Press **Generate key** under **Extensions → Details** and follow the steps for your assistant.
2. In OBS 28 or later, turn on the WebSocket server in the **Tools** menu and [set a password](https://obsproject.com/kb/remote-control-guide).
3. Add an MCP server for OBS to the same assistant, as its own instructions say, with that password.
4. Capture the avatar once, as described under [OBS](#obs).
5. Keep both apps open, and start a new session in the assistant.

**Then ask, for example:**
- "Get me ready to stream: seated mode, avatar popped out at 800 × 800, and OBS on my starting scene."
- "Switch to my Be Right Back scene and let the avatar wave goodbye."
- "Start recording, play a short dance, then stop recording."

**Good to know:**
- **VMagic All Body does not control OBS itself.** The servers for OBS are separate projects that we haven't tested. Look at what one can do before you install it.
- **An OBS server may go live or show the assistant your scenes,** your camera included. AI control never shows it the camera image, but that doesn't cover other servers. Have your assistant ask before it uses such tools.

[How AI control works](native/extensions/mcp-server/README.md)

### Stream Deck

A bundled Stream Deck plugin controls the app from physical keys, even while OBS or a game has the focus. Double-click `StreamDeck\VMagicAllBody.streamDeckPlugin` in the app's folder (`%LOCALAPPDATA%\Programs\VMagicAllBody` if you used the installer) to install it. Stream Deck then shows a **VMagic All Body** category with seven keys:

| Key | What it does | Lit (teal) while |
|---|---|---|
| **Stand (full body)** | switches to Full body | Full body is on |
| **Sit (seated)** | switches to Seated | Seated is on |
| **Start hand tracking** | tracks the arms and hands in Seated mode | hands are tracked |
| **Stop hand tracking** | hands rest on the lap (Seated mode) | hand tracking is stopped |
| **Stand / sit toggle** | switches between the two | shows the current mode |
| **Hand tracking toggle** | starts or stops hand tracking | shows whether hands are tracked |
| **Calibrate** | same as the Calibrate button; a tick confirms | — |

- **Live state:** the keys follow the app's state, whatever changed it (a key, the app's buttons, Ctrl+B or Ctrl+H).
- **App closed:** while the app is closed, the keys show as not active and a press shows Stream Deck's warning triangle.
- **Reconnecting:** the plugin finds the app within 2 s of it starting, and reconnects by itself after a restart.
- **Under the hood:** the plugin is plain HTML/JavaScript with no build step (`native/streamdeck/`). It talks to the app over the [local control API](#local-control-api).

The [Stream Deck guide](native/streamdeck/README.md) covers the details: a sequence diagram of how it works, developing and debugging the plugin, adding a new key, tests and troubleshooting.

### Local control API

The app runs a WebSocket server on `ws://127.0.0.1:39590`, reachable from this PC only. Connections that come from web pages are refused. Any tool can use it:

```jsonc
// Commands (client → app)
{"command": "setBodyMode", "value": "fullBody" | "seated" | "toggle"}
{"command": "setHandTracking", "value": true | false | "toggle"}
{"command": "calibrate"}
{"command": "getState"}

// State, sent on connect and whenever it changes (app → client)
{"event": "state", "app": "VMagicAllBody", "protocol": 1, "bodyMode": "seated",
 "handTracking": true, "camera": "running" | "starting" | "stopped"}
```

The protocol is documented in [`native/src/app/RemoteControl.h`](native/src/app/RemoteControl.h).

## Command-line options

Pass these to `VMagicAllBody.exe`, or to `native\tools\run.ps1` during development.

| Option | What it does |
|---|---|
| `--avatar <file.vrm>` | Opens this avatar at start-up without remembering it |
| `--pop-out` | Starts with the avatar in the desktop-mascot window |
| `--install-extension <file.vmabext>` | Asks whether to install this extension |
| `--check-extension <file.vmabext>` | Checks an extension package without installing it, and exits |
| `--no-extensions` | Starts without running any extension, for troubleshooting |
| `--language <en\|pt_BR\|es\|fr\|ja\|zh_CN>` | Shows a language for this run only |
| `--new-instance` | Opens another copy even if the app is already running. Normally a second start brings the running window forward. |
| `--selftest` | Runs the solver self-test and exits |
| `--jitter` | Runs the jitter benchmark (flicks per minute, shake, lag) and exits |
| `--image <photo> [--frames N] [--seated] [--cpu]` | Tracks a still image and prints the landmarks as JSON |
| `--render <file.vrm> --out <png> --pose <name>` | Renders the avatar offscreen in a test pose (`rest`, `test`, `seated`, `armsup`, `look`, `happy`, `swing`…) |
| `--voice <file.wav> [--calibrate <vowels.wav>]` | Prints the speech and vowels found in a 16-bit WAV file |
| `--probe-cameras` | Prints each camera's frame format and orientation |
| `--probe-mics` | Opens each microphone for a second and prints its level. Nothing is recorded. |
| `--crash-test` | Crashes on purpose, to check that a crash report is written |

The app has no terminal window of its own. Options that print something use the terminal they were started from. PowerShell doesn't wait for windowed apps, so add `| Out-Host` to see the output in order (`run.ps1` does this).

## Testing and verification

| Check | Command | What it covers |
|---|---|---|
| Unit tests and coverage | `native\tools\coverage.ps1 [-Open]` | Builds and runs all unit tests and the app's own checks, then shows how much of the code they run, file by file. Fails if a test fails or coverage is below 80%. |
| Solver self-test | `native\tools\run.ps1 --selftest` | 62 checks with synthetic poses: rest pose and mirroring, hinges, grounding, Seated mode, glitch rejection, lip sync, idle animation, expressions, gaze, eyebrows and translations |
| Jitter benchmark | `native\tools\run.ps1 --jitter` | 30 s of motion through MediaPipe-like noise, glitches and dropouts |
| Reference comparison | `native\tools\.venv\Scripts\python -I native\tests\compare_reference.py native\tests\data\pose.jpg` | This pipeline's landmarks against Google's official MediaPipe Tasks output. Needs a build and `mediapipe` installed in the venv. |
| Package check | `native\tests\check_package.ps1` | Runs the packaged exe with only Windows on `PATH`: self-test, GPU inference, rendering, the extension package check, the store, microphones, the main window, the Stream Deck channel, single start, the log, crash reports and license texts. Close the app first. |
| Pop-out window | `native\tests\check_avatar_window.ps1 -Vrm <file>` | Transparency and click-through |
| OBS capture | `native\tests\check_obs_wgc.ps1 -Vrm <file>` | What OBS's *Windows 10 (1903 and up)* method sees |
| Extensions | `node native\tests\check_extensions.mjs` | Acts as an extension's program against the running app: tokens, permissions, poses and commands. The top of the file says how to connect it. |
| Control API | `node native\tests\check_remote_control.mjs` | Commands, state broadcasts, errors and refusing web origins (app running) |
| Stream Deck plugin | `node native\tests\check_streamdeck_plugin.mjs [offline]` | The plugin's own code against a fake Stream Deck |

Measured results:
- Pose landmarks are within 2.6% of torso length of Google's reference (median).
- The face mesh is within 1.1% of eye distance of Google's reference (median).
- Blendshape scores differ from Google's by 0.011 on average.
- On the jitter benchmark, wrist flicks went from 29 per minute to 0. Lag on a fast arm swing went from 16.7° to 18.1°.

The details are in [native/README.md: Verification](native/README.md#verification).

## Questions and answers

**Can I do full-body tracking with only a webcam?**
Yes. In Full body mode one webcam tracks your arms, legs, hands and face, as long as all of you is in the picture. One camera judges depth roughly, so it is less exact than a mocap suit or VR trackers.

**Can I use it sitting at a desk?**
Yes. Seated mode is made for a webcam that sees you from the chest up. It tracks your head, face, shoulders, arms and hands.

**Which avatars work?**
VRM 0.x and VRM 1.0 files (`.vrm`), such as those exported from VRoid Studio. Live2D models don't work.

**Does it work with OBS?**
Yes, with a transparent background or a chroma key. See [OBS](#obs).

**Can an AI control my avatar and OBS?**
Yes, from version 0.4.0. AI control lets Claude, Codex and other assistants use VMagic All Body, and a separate MCP server lets the same assistant use OBS. See [AI control, with OBS](#ai-control-with-obs).

**Does it work with VSeeFace, Warudo, VNyan and VMagicMirror?**
Yes, over the [VMC Protocol](#vmc-protocol-vseeface-warudo-vnyan-vmagicmirror).

**Do I need a graphics card?**
A DirectX 12 graphics card is recommended. Without one, tracking runs on the processor, more slowly.

**Is my camera picture sent anywhere?**
No. Tracking runs on your PC, and the app doesn't send the picture or your voice anywhere.

**Is there a Mac or Linux version?**
No, only Windows 10 and 11.

## Known limits

- One person at a time. Depth from a single camera is noisy, especially for forearms pointing at the lens.
- In Full body mode, hands are found from the body pose only. The palm detector runs in Seated mode, where hands are large enough for it.
- Webcam eye gaze is approximate and wanders a little when your face is small in the image.
- The renderer doesn't draw normal maps, MatCap, UV animation, shadows or first-person mesh annotations yet. Skins with more than 256 joints are rejected.
- The app is Windows only: inference uses DirectML and the package is built with MSVC.

## Documentation

| Document | Contents |
|---|---|
| [CHANGELOG.md](CHANGELOG.md) | What is new in each version |
| [native/README.md](native/README.md) | The complete user guide and technical reference for the desktop app |
| [native/extensions/README.md](native/extensions/README.md) | Making extensions: examples, the manifest and packing |
| [native/extensions/PROTOCOL.md](native/extensions/PROTOCOL.md) | The extension protocol: every message, bone name and limit |
| [native/extensions/THEMES.md](native/extensions/THEMES.md) | Making themes |
| [native/extensions/mcp-server/README.md](native/extensions/mcp-server/README.md) | AI control: the MCP server for Claude, Codex and others, also together with OBS |
| [docs/extensions-design.md](docs/extensions-design.md) | How extensions, themes and the store are designed, and why |
| [native/streamdeck/README.md](native/streamdeck/README.md) | The Stream Deck plugin: install, keys, protocol, architecture, development and tests |
| [web/README.md](web/README.md) | The browser prototype and its solver |
| [docs/VMagicMirror-hand-tracking-RE.md](docs/VMagicMirror-hand-tracking-RE.md) | Research notes on how VMagicMirror tracks hands |
| [docs/VMagicMirror-idle-animation-RE.md](docs/VMagicMirror-idle-animation-RE.md) | Research notes on VMagicMirror's blinks, eye motion and idle animation |

## Third-party components

These are downloaded or generated by the build scripts and keep their own licenses. The texts ship in the package's `licenses\` folder, from [`native/licenses/`](native/licenses):

- **[Qt 6](https://www.qt.io/)**: UI, camera, audio, networking and OpenGL. Used under the LGPL-3.0 or a commercial license.
- **[ONNX Runtime](https://github.com/microsoft/onnxruntime)** with the DirectML execution provider, and **[DirectML](https://github.com/microsoft/DirectML)**, from Microsoft.
- **[MediaPipe](https://github.com/google-ai-edge/mediapipe)** pose, hand, palm, face-mesh and blendshape models from Google, converted to ONNX with **[tf2onnx](https://github.com/onnx/tensorflow-onnx)**.
- The web prototype loads **[three.js](https://threejs.org/)**, **[@pixiv/three-vrm](https://github.com/pixiv/three-vrm)** and **MediaPipe Tasks Vision** from CDNs.
- The Qt Company's [agent skills](https://github.com/TheQtCompanyRnD/agent-skills) in `.claude/skills/` were used for UI design and code review. Their license is in `.claude/skills/QT-AGENT-SKILLS-LICENSE.txt`.

VMagic All Body is an independent project. It isn't affiliated with VMagicMirror, VSeeFace, Warudo, VNyan, VRoid, Elgato or Google.

## License

[`native/extensions/`](native/extensions), with everything for making extensions, is under the [MIT license](native/extensions/LICENSE). No license has been chosen yet for the rest, so all rights to it are reserved by the author.
