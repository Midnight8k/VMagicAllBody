# VMagic All Body: full-body webcam tracking for VTubers

**VMagic All Body is a free Windows app for VTubers that does full-body motion capture with one ordinary webcam.** It tracks your body, arms, legs, hands, fingers, face, eyes and eyebrows, and animates your VRM avatar live. You don't need a VR headset, trackers or a mocap suit. Show the avatar in OBS, or stream the pose to VSeeFace, Warudo, VNyan or VMagicMirror over the VMC Protocol.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/modern_ui_dark.png">
  <source media="(prefers-color-scheme: light)" srcset="docs/screenshots/modern_ui_light.png">
  <img alt="VMagic All Body, a webcam motion capture app for VTubers, with a VRM avatar in Seated mode and the body, hand and face tracking settings" src="docs/screenshots/modern_ui_dark.png">
</picture>

![Version](https://img.shields.io/badge/version-0.4.0-2ea043)
![Platform](https://img.shields.io/badge/platform-Windows%2010%20%2F%2011%20x64-0078d4)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599c)
![Qt](https://img.shields.io/badge/Qt-6.10-41cd52)
![ONNX Runtime](https://img.shields.io/badge/ONNX%20Runtime-DirectML-7f52ff)

**[Download for Windows](https://github.com/Midnight8k/VMagicAllBody/releases/latest)** · [User guide](docs/user-guide.md) · [What is new](CHANGELOG.md)

> ### 🤖 Let an AI run your avatar and OBS together
> VMagic All Body has its own **MCP server**, so Claude, Codex and other AI assistants can use the whole app for you. Give the same assistant an MCP server for OBS as well, and one request covers both:
>
> *"Pop out my avatar, switch OBS to my Just Chatting scene, start recording and make the avatar wave."*
>
> **[Set it up](#ai-control-with-obs)** · New in version 0.4.0

> ### 🎛️ Control your avatar from an Elgato Stream Deck
> The app comes with its own **Stream Deck plugin**. Stand up, sit down, rest your avatar's hands or calibrate with one press, even while OBS or a game has the focus. The keys light up to show what is on.
>
> <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/stand@2x.png" alt="Stand key" width="72"> <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/sit_on@2x.png" alt="Sit key, lit because Seated mode is on" width="72"> <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/handson_on@2x.png" alt="Start hand tracking key, lit because hands are tracked" width="72"> <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/handsoff@2x.png" alt="Stop hand tracking key" width="72"> <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/calibrate@2x.png" alt="Calibrate key" width="72">
>
> **[Set it up](#stream-deck)** · Included with the app

## Contents

- [Features](#features)
- [Download and install](#download-and-install)
- [Using it](#using-it)
- [Integrations](#integrations): OBS, AI assistants, Stream Deck, VSeeFace and others
- [Questions and answers](#questions-and-answers)
- [Known limits](#known-limits)
- [Documentation](#documentation)
- [Build from source](#build-from-source)
- [Third-party components](#third-party-components)
- [License](#license)

## Features

**Tracking, from one webcam**
- **Full body or seated.** Full body follows everything in the picture. Seated is made for a desk: the avatar stays on its chair, and leans, shrugs and moves its hands with you.
- **Hands and fingers,** with 21 points per hand.
- **Face:** blinks, winks, eye direction, eyebrows, mouth shapes, happy and sad.
- **Lip sync from your voice.** It ignores fans and typing, and can learn your own vowels.
- **Steady, not laggy.** Filters remove the shaking and sudden jumps that webcam tracking is known for.
- **Runs on your graphics card,** in about 8 ms per frame on an RX 7800 XT. The processor works too.

**Your avatar**
- **VRM 0.x and 1.0,** with toon shading, outlines, and hair and clothes that move.
- **Alive when you are still:** it blinks, breathes, looks around and keeps eye contact.

**Streaming**
- **Transparent pop-out window** for OBS, or as a mascot on your desktop.
- **VMC output** to VSeeFace, Warudo, VNyan and VMagicMirror.
- **[Elgato Stream Deck plugin](#stream-deck)** that works while a game has the focus.
- **AI control** *(new in 0.4.0)*: Claude, Codex and other assistants can [run your avatar and OBS together](#ai-control-with-obs).

**The app itself**
- **Six languages:** English, Português (Brasil), Español, Français, 日本語 and 简体中文.
- **Accessible:** any font, text up to 200%, high contrast, full keyboard use and screen reader support.
- **Four themes** in the built-in store, each in light and dark. You can [make your own](native/extensions/THEMES.md).
- **Extensions:** programs that read your pose or move the avatar. You can [make your own](native/extensions/README.md) (preview).

<p align="center">
  <img alt="Seated mode: the camera frames the avatar's torso from just above the hips to the top of the head" src="docs/screenshots/seated_torso_camera.png" width="420">
  <br><em>Seated mode shows the avatar from the hips up, the way a desk webcam sees you.</em>
</p>

## Download and install

**You need:**
- Windows 10 or 11, 64-bit
- A webcam
- An avatar as a `.vrm` file, for example made in VRoid Studio
- Recommended: a graphics card with DirectX 12. Without one, tracking is slower
- Optional: a microphone, for lip sync

**To install:**
1. Download **VMagicAllBody-&lt;version&gt;-setup.exe** from the [latest release](https://github.com/Midnight8k/VMagicAllBody/releases/latest) and run it. You don't need to be an administrator.
2. Windows may show **"Windows protected your PC"**, because the app is new and not code-signed. If you trust the download, choose **More info**, then **Run anyway**. The release page gives the file's SHA-256, so you can check it first.
3. Start **VMagic All Body** from the Start menu.

**To update,** run the newer installer. Your settings and extensions are kept.

**To remove it,** use **Installed apps** in Windows Settings.

## Using it

1. **Open your avatar:** drop a `.vrm` file on the window, or choose **Open VRM…** on the **Avatar** page.
2. **Choose a mode:** **Seated** at a desk, or **Full body** if the camera can see all of you.
3. **Press Start camera.**
4. **Calibrate:** sit or stand as you normally do, look at the screen with a relaxed face, and press **Calibrate** on the **Tracking** page.
5. **Show it on stream:** see [OBS](#obs) below.

| Shortcut | What it does |
|---|---|
| **Ctrl+B** | Switch between Full body and Seated |
| **Ctrl+H** | Start or stop hand tracking in Seated mode, for example while you type |
| **Esc** | Bring the popped-out avatar back |

The **[user guide](docs/user-guide.md)** explains every feature and setting, and helps with [problems](docs/user-guide.md#troubleshooting).

## Integrations

### OBS

1. Press **Pop out avatar** in the app.
2. In OBS, add a **Window Capture** source, and choose the window `[VMagicAllBody.exe]: VMagic All Body avatar`.
3. Set **Capture Method** to **Windows 10 (1903 and up)**. With *Automatic*, the capture is black.
4. Turn off **Capture Cursor**.

The avatar appears with a transparent background. **Ctrl+scroll** on it changes its size, which is also the capture resolution. If you would rather use a chroma key, see [the user guide](docs/user-guide.md#with-a-chroma-key).

### AI control, with OBS

MCP (Model Context Protocol) is a common way to let AI assistants use other programs. Each program needs its own *MCP server*, and an assistant can use several at once. With one for VMagic All Body and one for OBS, it can prepare and run your stream across both apps from a single request.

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

The app comes with a plugin for the Elgato Stream Deck. Its keys work while another window, such as OBS or a game, has the focus.

**Set it up:**
1. Install the Stream Deck software, version 5.0 or newer.
2. Open the app's folder. If you used the installer, it is `%LOCALAPPDATA%\Programs\VMagicAllBody`.
3. Double-click `StreamDeck\VMagicAllBody.streamDeckPlugin`.
4. In the Stream Deck software, drag the keys you want from the **VMagic All Body** category.

| | Key | What it does |
|---|---|---|
| <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/stand_on@2x.png" alt="Stand key" width="48"> | **Stand (full body)** | Switches to Full body |
| <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/sit_on@2x.png" alt="Sit key" width="48"> | **Sit (seated)** | Switches to Seated |
| <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/handson_on@2x.png" alt="Start hand tracking key" width="48"> | **Start hand tracking** | Tracks your arms and hands in Seated mode |
| <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/handsoff_on@2x.png" alt="Stop hand tracking key" width="48"> | **Stop hand tracking** | Rests the avatar's hands on its lap in Seated mode |
| <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/toggle_sit@2x.png" alt="Stand / sit toggle key" width="48"> | **Stand / sit toggle** | Switches between the two modes, and shows the current one |
| <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/toggle_handson@2x.png" alt="Hand tracking toggle key" width="48"> | **Hand tracking toggle** | Starts or stops hand tracking, and shows which |
| <img src="native/streamdeck/com.vmagicallbody.control.sdPlugin/imgs/keys/calibrate@2x.png" alt="Calibrate key" width="48"> | **Calibrate** | Does the same as the app's **Calibrate** button |

- **Always up to date:** the first four keys are teal while what they do is on, even if you changed it in the app.
- **One press, several things:** the keys work in Stream Deck Multi Actions. For example, sit down and stop hand tracking together.
- **Start them in any order:** the plugin finds the app within 2 seconds.

[Stream Deck guide](native/streamdeck/README.md): how it works, troubleshooting, and adding your own keys

### VMC Protocol (VSeeFace, Warudo, VNyan, VMagicMirror)

1. Turn on the VMC receiver in the other program, on port 39539.
2. On the **Output** page, turn on **Send over VMC**. Do this each time you start the app, as it isn't saved.

[More about VMC output](docs/user-guide.md#send-the-pose-to-another-program-vmc)

### Your own tools

Scripts and other programs can switch modes and calibrate over a [local WebSocket](native/streamdeck/README.md#protocol). To read the pose or move the avatar, make an [extension](native/extensions/README.md).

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

**Does it work with an Elgato Stream Deck?**
Yes. The plugin comes with the app. See [Stream Deck](#stream-deck).

**Does it work with VSeeFace, Warudo, VNyan and VMagicMirror?**
Yes, over the [VMC Protocol](#vmc-protocol-vseeface-warudo-vnyan-vmagicmirror).

**Do I need a graphics card?**
A DirectX 12 graphics card is recommended. Without one, tracking runs on the processor, more slowly.

**Is my camera picture sent anywhere?**
No. Tracking runs on your PC, and the app doesn't send the picture or your voice anywhere.

**Is there a Mac or Linux version?**
No, only Windows 10 and 11.

## Known limits

- **One person at a time.**
- **Depth is rough** with a single camera, especially when a forearm points at it.
- **Hands need to be close enough.** Seated mode finds them best. In Full body mode, they may be too small in the picture.
- **Eye direction is approximate,** and wanders a little when your face is small in the picture.
- **Some avatar details aren't drawn yet:** normal maps, MatCap, UV animation and shadows. Avatars with a skin of more than 256 joints can't be opened.
- **Windows only.**

## Documentation

**For everyone**

| Document | What is in it |
|---|---|
| [User guide](docs/user-guide.md) | Every feature, setting and shortcut, and troubleshooting |
| [AI control](native/extensions/mcp-server/README.md) | What AI assistants can do with the app, and how it is kept safe |
| [Stream Deck](native/streamdeck/README.md) | The keys, how the plugin works, and how to add a key |
| [Changelog](CHANGELOG.md) | What is new in each version |

**For makers and developers**

| Document | What is in it |
|---|---|
| [Making themes](native/extensions/THEMES.md) | Colours, fonts and styles. No programming |
| [Making extensions](native/extensions/README.md) | Examples, the manifest and packing |
| [Extension protocol](native/extensions/PROTOCOL.md) | Every message, bone name and limit |
| [Extension design](docs/extensions-design.md) | How extensions, themes and the store work, and why |
| [Developer guide](native/README.md) | Building, how the app works, tests and releases |
| [Web prototype](web/README.md) | The first version, which ran in the browser |

## Build from source

The app is written in C++20 with Qt 6, and needs Visual Studio Build Tools, CMake and Qt 6.10. After a one-time setup, it takes one command to build and one to run. The [developer guide](native/README.md#build-from-source) has the steps, and explains [how it works](native/README.md#how-it-works).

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
