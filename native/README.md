# VMagic All Body: user guide and technical reference

The guide to the Windows app for VTubers that tracks your full body, hands and face from a webcam and animates your **VRM avatar** in its own window. It is written in C++20 with Qt 6. It can also stream the pose over the **VMC Protocol**, so VSeeFace, Warudo, VNyan or VMagicMirror can use it too.

## Layout and look

The window follows **Fluent 2**, the Windows 11 design language, built on Qt Widgets with the Fusion style. The design applies the Qt Company [`qt-ui-design`](https://github.com/TheQtCompanyRnD/agent-skills) skill, installed in `.claude/skills/`.

**Layout:**
- **Command bar** (top left): the actions you use most.
  - **Start camera** is the one accent-coloured, primary button.
  - The **Full body / Seated** switch.
  - The hands button, shown only when seated.
  - **Pop out avatar**.
  - **Appearance**: theme, contrast, font and text size (also **Ctrl+,**).
  - **Store**: themes that come with the app.
  - **Language**: the button with the globe.
- **Viewport:** the avatar, in a rounded card.
- **Status strip:**
  - One chip per tracked body part: ● tracking, ○ not tracking.
  - Fps and inference timings.
  - Errors in a red bar with a ⚠ icon.
- **Settings** (right), split into pages: **Avatar · Camera · Tracking · Voice · Output · Extensions**. The app reopens on the last page you used.

**Look:**
- **Appearance** opens a small window. Every choice there applies to the whole app at once and is remembered; **Reset** goes back to the standard theme and your Windows settings.
  - **Theme:** the standard one, or one from the **Store**.
  - **Light or dark:** follow Windows' light/dark setting live (the default), or always Light or Dark.
  - **High contrast:** black and white with strong outlines, for light and dark. If a Windows contrast theme is on, the app uses its colours instead.
  - **Font:** any installed text font. The easiest to read come first: Verdana, Tahoma, Calibri and others, and Atkinson Hyperlegible, Lexend or OpenDyslexic if you have installed them. Symbol fonts are left out.
  - **Text size:** follow Windows' *Accessibility > Text size* (the default), or 100% to 200%. **Ctrl+Plus**, **Ctrl+Minus** and **Ctrl+0** change it from the main window.
- **Accent colour:** your Windows accent colour is used, adjusted if needed to keep 4.5:1 contrast.
- **Colours** come only from role-based tokens named after Fluent 2 (`src/app/Theme.h`); no widget hard-codes a colour.
- **Type:** Segoe UI Variable by default, on a modular scale (Minor Third, 16 px body), sized in points so it follows the display scaling, times the chosen text size. At most three sizes are used per screen.
- **Toggles:** on/off settings are toggle switches. They're still checkboxes for screen readers, and the knob animates for 150 ms, or instantly when Windows animation effects are off.

**Accessibility:**
- **Contrast:** text has at least 4.5:1 against its background, also on hovered and pressed buttons, and 7:1 in high contrast. The unit tests check this.
- **Large text:** the command bar, the tracking chips and long labels wrap, and the settings panel gets wider, so nothing is cut off at 200%.
- State is never shown by colour alone: chips use ●/○, selected tabs and segments are bold, errors have an icon.
- **Keyboard:** **Tab** reaches every control and shows a focus ring; a mouse click never leaves one behind. A control's tooltip appears when you stop on it.
  - **Avatar and skeleton:** arrow keys turn the view, **+** and **-** zoom, **Home** resets it. **Page Up** and **Page Down** move the avatar's view.
  - **Desktop avatar window:** the same keys, plus **Ctrl+arrows** to move the window, **Ctrl++** and **Ctrl+-** to resize it, the menu key for its options and **Esc** to bring the avatar back.
- **Screen readers:** every control, settings page and picture has a name. Errors, status messages and the camera starting or stopping are announced.
- **Dropdowns:** scrolling a page never changes a dropdown it passes over.
- **Long device names:** shortened with "…" in the closed dropdown, shown in full in the open list.

## Using the app

Open a `.vrm` with **Open VRM…** (Avatar page) or drop one on the window; the last avatar reopens automatically. Use **Background…** for a solid colour, for example green to chroma-key the window in OBS.

**Language** (the button with the globe at the top): English, Português (Brasil), Español, Français, 日本語 or 简体中文 (Simplified Chinese).
- **Use Windows setting** (the default) picks the first of your Windows display languages the app has. Any Portuguese gets Brazilian Portuguese, any Chinese gets Simplified Chinese, and any other language gets English.
- **When it takes effect:** a new choice applies after a restart, and the app offers to restart right away.
- **What's translated:** every screen, message and tooltip, and Qt's own file and colour dialogs. The vowel calibration uses example words from each language.
- **What stays the same:** the window titles stay in English, because OBS window captures find the windows by title. Keyboard shortcuts are the same in every language.
- **Long translations:** long labels wrap, and button rows stack when the panel is too narrow, so no page needs a wider panel in any language.
- **Trying a language:** `VMagicAllBody.exe --language ja` (or `pt_BR`, `es`, `fr`, `zh_CN`, `en`) shows that language for one run without changing the saved choice.

**Expressions** (Avatar page) come from Google's MediaPipe face blendshape model. It reads the face mesh and scores 52 ARKit-style face movements (smile, frown, jaw open, pucker…) every frame.
- **Happy** when you smile; **sad** when the corners of your mouth turn down, more clearly with the inner eyebrows raised. A smile cancels sad.
- **Mouth:**
  - Open jaw gives *A*, rounded open lips *O*, pursed lips *U*, and lips stretched wide and slightly open *E*.
  - The camera can't tell *I* from *E*, so *I* comes only from the voice (lip sync, which also picks the vowel while you speak).
- **Your relaxed face** is the zero point. It's learned in the first second of face tracking, and Calibrate (Tracking page) measures it again. A face that rests with a slight smile or frown doesn't look happy or sad.
- **Settings:** switches for happy and sad, and a sensitivity slider from *big expressions only* to *small expressions too*. The Avatar page says whether the loaded avatar has happy and sad expressions (VRM 0.x `joy`/`sorrow`, VRM 1.0 `happy`/`sad`).
- **Steadiness:** the scores are filtered without a speed term, so landmark noise can't open the filter. The mouth uses a faster filter than happy and sad, so it keeps up with speech.
- If the blendshape model is missing, the older estimates from mesh geometry are used: mouth width for happy, and mouth opening and width for A/U/O.
- **While you talk** (microphone on), a smile or a sad mouth has to be a little clearer, because speech moves the corners of the mouth too.
- **Eyes stay yours:** VRoid's happy face shuts the eyes. On VRoid models the app uses only its eyebrow and mouth parts; the smiling closed eyes appear when you close your own.
- **VMC output** sends `Joy` and `Sorrow` along with the vowels. The receiving app applies the avatar's own `Joy`, which on VRoid models closes the eyes; switch happy off if that bothers you there.

**Eyes** (*Follow my eyes* on the Avatar page, on by default) look where yours do.
- **How it's measured:** where each iris sits between its eye corners, along the eye line and the face's up direction, averaged over both eyes. Your iris is the ruler (irises are 11.7 mm wide in nearly everyone, eye widths vary), so small eyes turn as far as large ones. The range is up to 30° sideways and 20° up or down. The angle is relative to the head, so turning your head while looking at the screen keeps the eyes on the viewer.
- **Your resting gaze** (looking at the screen) is learned in the first second of face tracking. Calibrate measures it again, so keep looking at the screen for a second after clicking it. Irises that naturally sit off-centre are fine.
- **Fixations:** eyes don't drift like a pointer. Changes under 3° settle in slowly, so landmark noise becomes a slow drift rather than a jitter. A bigger change, confirmed by the next frame, is an eye movement, and the eyes jump to it at once. How big it must be adapts to the measured noise.
- **Blinks:** the closed lids hide the irises, so the gaze holds until the eyes open. While you wink, the open eye is followed. If the two eyes disagree, for example because of a reflection, the one closer to the last gaze is trusted.
- **Idle animation:** without a tracked face, or with the switch off, the idle eye movements and eye contact take over again, with a short fade.
- **Accuracy:** webcam gaze is rough. With a small face in the image (far from the camera, or a low-resolution camera), landmark noise makes the eyes wander a little. If that bothers you, switch it off.

**Blinks** are measured against your own eyes, so small eyes don't look half shut:
- **Open** is how far your eyes open in the first second of face tracking, followed slowly afterwards. **Calibrate** measures it again.
- **Closed** starts at 45% of that and adapts to how deep your own blinks look to the camera.
- **Talking and smiling** push the cheeks and lower lids up. A blink is the upper lid coming down, so the part of the narrowing that comes from the lower lid is left out, and brief squints don't change what counts as closed.
- **Looking down** lowers the lids too. The app allows for that, so it doesn't read as closing.
- ***I wear glasses*** (Avatar page, off by default) is for lens reflections and frames, which hide parts of the eyes. Blinks need less lid movement (closed starts at 60%), single-frame glitches are dropped, and the gaze is steadier. Winks have to be clearer, and blinks and eye movements arrive about one frame later. After changing it, look at the screen for a second.

**Eyebrows** (Avatar page) follow yours: raise them or frown and the avatar does the same.
- **How it's measured:** the height of each eyebrow above the line through the eye corners, along the face's own up direction, divided by the eye spacing. Head turns, distance to the camera, blinks and talking don't change it.
- **Your resting height:** learned in the first second of face tracking, then followed slowly. Calibrate (Tracking page) measures it again, so calibrate with a relaxed face.
- **Avatar shapes:**
  - Perfect Sync models (ARKit-named expressions such as `BrowDownLeft`, `BrowOuterUpRight`, `BrowInnerUp`): each eyebrow moves on its own.
  - VRoid models: the `Fcl_BRW_Surprised` (raise) and `Fcl_BRW_Angry` (frown) morph targets, both eyebrows together.
  - Models with neither keep their eyebrows still. The Avatar page says which one the loaded avatar has.
- **Settings:** a switch and a strength slider. While you look happy or sad, the eyebrows ease off, because those expressions have their own eyebrow shapes.
- **Steadiness:** the eyebrow filter has no speed term. Landmark noise used to look like fast movement and opened the filter for a few frames, which could make one eyebrow twitch.
- **VMC output** sends the Perfect Sync names. Receivers apply them only if their model has those expressions.

**Idle animation** (Avatar page) keeps the avatar alive the way VMagicMirror does. See `docs/VMagicMirror-idle-animation-RE.md` for how VMagicMirror does it. Each part has its own switch:
- **Auto-blink when not tracked:**
  - Blinks every 3–12 s, a fifth of them double.
  - Each blink: close 0.05 s, hold 0.04 s, open 0.1 s.
- **Auto-blink while tracked too** (off by default): automatic blinks also while the camera sees you. Your real blinks still come through.
- **Blink on head turns and speech:** a blink when the head turns more than 25° and, 30% of the time, when you start talking. At most one such blink every 2 s.
- **Small eye movements:** the eyes glance around every 0.4–2 s and look down slightly while closed. While your eyes are tracked (*Follow my eyes*), your own eye movements replace these.
- **Eye contact with the viewer:** when the head turns, the eyes counter it to keep looking at the camera, up to 25°.
- **Head drift when not tracked:** gentle head movement of a few degrees, the eyes leading. It eases back when tracking returns.
- **Breathing:** modelled on breathing at rest rather than a plain sine:
  - 13-18 breaths a minute, each a little different in length and depth
  - a quicker in-breath, an out-breath that slows as it ends, then a short pause
  - a deeper breath (a sigh) every 30-75 s
  - while you talk: quick in-breaths, long out-breaths
  - the chest lifts and opens by 1-2 degrees; the shoulders rise a fraction of a degree on normal breaths and about a degree on a deep breath
  - the head keeps looking where it looked and the arms keep their direction

Idle animation never overrides tracking:
- automatic blinks only add to camera blinks
- head drift only runs while the head isn't tracked
- the rest touches parts nothing tracks (the eyes) or adds a fraction of a degree (breathing)

A self-test checks this: with the face tracked and idle animation on, every tracked bone is unchanged.

The eyes move with the avatar's VRM eye bones, or with its LookLeft/Right/Up/Down expressions. Each model's own look-at range maps set how far they turn. VMC output also sends `LeftEye`/`RightEye`.

**Shoulder posture** (both modes, always on): the collarbones sit 5° raised, because a VRM's rest collarbones look slumped once the arms hang down. When an arm goes above shoulder height, its collarbone rises with it, as real shoulders do: about a third of the arm's angle beyond horizontal, up to 25°. The arms keep the direction they're tracked in.

**Full body / Seated** (in the command bar) switches modes while tracking runs. The switch also works with **Ctrl+B** from any of the app's windows, or from the avatar window's right-click menu.
- **Full body** tracks everything the camera sees. Stand back so you are fully in frame.
- **Seated** is for sitting at a desk with the camera framing you from the chest up. It tracks your shoulders, arms, hands, fingers and face, and the avatar sits down with its feet on the floor.
  - The torso is not tracked from the body pose. Hips, spine and chest stay on the chair and the avatar doesn't sway sideways, so landmark noise and side-to-side leaning never shake the whole body. MediaPipe still guesses hips and knees below the edge of the image, often with high confidence, and those guesses are ignored too.
  - **Leaning forward and back** is tracked from your face instead (*Lean forward and back (seated)* on the Tracking page, on by default):
    - Your distance from the camera comes from your face's size (outer eye corners about 9 cm apart, a typical webcam field of view). Head turns and nods don't change it.
    - Your normal sitting distance is measured in the first second in Seated mode. **Calibrate** measures it again, so calibrate sitting as you normally sit.
    - Coming closer leans the avatar forward about the hips, up to 30°; moving back leans it back, up to 15°. 15 cm closer is about 13°. Moves under 1.5 cm are ignored.
    - The lean is split between the spine and chest. The head keeps looking where you look, and tracked arms where you point them. Arms resting on the lap stay there.
    - Without a face, the avatar eases back upright within about a second.
  - The shoulders move on their own: a shrug raises both collarbones, a tilt raises one. Each shoulder's height is measured against your ears and compared with your resting height from the first second in Seated mode (**Calibrate** measures it again). Movements under 2 cm, such as noise or nodding, are ignored. The shoulders then hold still until yours clearly move (1.5 cm), because loose clothing such as a hoodie makes the tracked shoulders wander while you sit still. A real shrug shows within about half a second.
  - Arms are tracked even when the elbows are just outside the image.
  - The camera moves in front of the avatar and frames the torso, from just above the hips to the top of the head. The legs stay out of view.
  - Hand tracking is stronger:
    - A palm detector searches the whole image for any hand that isn't tracked, so hands are found as soon as they come into view, without waiting for the pose's wrist.
    - Each new hand goes to the side whose pose wrist is nearest. Without a nearby wrist, the hand model's left/right score decides.
    - A track that jumps onto the other hand when your hands cross is dropped, and so is a duplicate where both sides follow the same hand.
    - An arm keeps following its hand even when the pose is unsure where the wrist is.
  - **Stop hand tracking / Start hand tracking** (the button next to *Seated* in the command bar, **Ctrl+H** from any of the app's windows, or *Track hands (seated)* in the avatar window's menu):
    - Stopped, the arms, wrists and fingers ease into a hands-on-lap pose and the hand models stop running. Useful while typing or eating.
    - The choice is remembered.
    - The upper arms and forearms keep still whatever the camera sees, so a loose sweater can't make them jump. Your shoulders, lean, head and face are still tracked. The camera preview hides the arm lines while the arms aren't tracked.
    - Switching off *Hands & fingers* on the Tracking page does the same while seated. (In Full body mode it stops only the hand models; the arms still follow you.)
    - The same lap pose is used whenever your arms leave the camera while seated.
- The avatar stands up or sits down over about 0.4 s, the camera glides with it, and the choice is remembered. Standing tracking is unchanged.

**Stream Deck** buttons control the app while it runs, even when another window (OBS, a game) has the focus.
- **Install:** double-click `StreamDeck\VMagicAllBody.streamDeckPlugin` in the app's folder. Stream Deck adds a **VMagic All Body** category to its action list.
- **Buttons:**

  | Button | What it does | Lit (teal) while |
  |---|---|---|
  | **Stand (full body)** | switches to Full body | Full body is on |
  | **Sit (seated)** | switches to Seated | Seated is on |
  | **Start hand tracking** | tracks the arms and hands in Seated mode | hands are tracked |
  | **Stop hand tracking** | hands rest on the lap (Seated mode) | hand tracking is stopped |
  | **Stand / sit toggle** | switches between the two | shows the current mode |
  | **Hand tracking toggle** | starts or stops hand tracking | shows whether hands are tracked |
  | **Calibrate** | same as the Calibrate button; the key shows a tick | — |
- **Hand tracking** is the Seated-mode setting, the same as **Ctrl+H**. Changing it while standing is remembered for the next time you sit.
- **When the app is closed,** keys show as not active and a press shows Stream Deck's warning triangle. The plugin reconnects by itself within 2 s of the app starting.
- **How it connects:** the app runs a WebSocket server on `127.0.0.1:39590`, reachable from this PC only. Connections from websites are refused, so a web page open in your browser can't drive the app. The protocol is described in `src/app/RemoteControl.h`, so other tools can use it too.
- **Source:** `streamdeck/com.vmagicallbody.control.sdPlugin/` (plain HTML/JavaScript, no build step). `tools/make_streamdeck_icons.py` draws its key images.
- **More:** [streamdeck/README.md](streamdeck/README.md) explains how the plugin works, how to develop and debug it, how to add a key, and how to troubleshoot it.

**Extensions** (the last settings page) are separate programs that work with the app. An extension can read the live pose and expressions, move the avatar, and use the app's controls. [The design](../docs/extensions-design.md) explains how it all works.
- **Install one:** choose **Install extension…**, drop the `.vmabext` file on the window, or double-click it (with the installed app). The app shows who made it and what it asks for, and installs nothing until you agree.
- **Use it:** each extension has a switch, a status and, under **Details**, its own settings, its permissions, its log and **Remove…**.
- **When it moves the avatar:** its movements blend with your tracking, and go out over VMC too. When it stops, crashes or is switched off, the avatar is back to your tracking within a quarter of a second. Where two extensions move the same part, the one higher in the list wins: **Details → Move up** and **Move down**.
- **Update it:** install the newer file. The question names both versions and points out new permissions. Settings are kept.
- **Not sandboxed:** permissions limit what the app hands over, not what the program can do on the PC. Install only extensions you trust.
- **If one misbehaves:** a program that exits is started again up to three times, and one that hangs is ended. Nothing keeps running after the app closes, even if the app crashes. `--no-extensions` starts the app without running any.
- **Where the app listens:** on `127.0.0.1` and a free port, and only once there is an extension to run. Web pages are always refused.
- **To make one:** see [extensions/README.md](extensions/README.md), with two examples, the protocol and the packing tool. **Developer tools → Load folder…** runs an extension from its own folder. To run its program yourself, in a debugger for example, switch the extension off and use **Copy connection details**. Loaded folders last until the app closes.
- **Source:** `src/extensions/`. `ExtensionLayer` does the blending.

**AI control** is an extension in the store that lets Claude, Codex and other AI assistants use the app for you, over the Model Context Protocol (MCP). They can change every setting, start the camera, open avatars, pose and animate the avatar, and look at pictures of it.
- **Set it up:** install it from the **Store**, then press **Generate key** under **Extensions → Details**. A window shows how to connect Claude Code (with or without its command line), Claude Desktop, Codex and other programs, with your key filled in by **Copy**. The key stays hidden until you turn on **Show the key**.
- **Start over:** **Generate key** makes a new key, and the old one stops working at once. **Show setup instructions** shows the current one again.
- **Together with OBS:** add an MCP server for OBS to the same assistant, and it can run your avatar and your scenes in one go. [The steps](../README.md#ai-control-with-obs) are in the main README.
- **What stays yours:** AI control never shows assistants the camera image, and doesn't let them install or allow extensions.
- **Where it listens:** on `127.0.0.1:39591`, and only while it is installed and on. The port can be changed. Web pages are always refused.
- **More:** [extensions/mcp-server/README.md](extensions/mcp-server/README.md) lists the tools and explains how it works.
- **Source:** `extensions/mcp-server/`, which the build packs into `store/mcp-server.vmabext`. `src/app/MainWindowRequests.cpp` and `AppControl` carry out what it asks for.

**Store** (command bar) lists the themes and other extras that come with the app, such as **AI control**. Nothing is downloaded. For themes, install the **Theme installer**, then press **Use** on a theme; the whole app changes at once.

| Theme | What it looks like |
|---|---|
| **Frutiger Aero** | Glossy glass on a blue sky with green hills and bubbles; at night in the dark |
| **Handwritten** | Pen lines on ruled paper, or chalk on a blackboard, in the Patrick Hand font |
| **Windows 11** | The buttons, colours and icons of Windows 11, with your wallpaper blurred behind them |
| **OpenDyslexic** | The OpenDyslexic font on calm colours |

- **Every theme has a light and a dark version,** and is checked for contrast before it can be installed.
- **Your own choices win:** a font you picked, your text size, and high contrast, in which a theme only changes the font.
- **To go back:** choose **Standard** in the store or under **Appearance**.
- **To make one:** see [extensions/THEMES.md](extensions/THEMES.md). A theme has no program in it.
- **Source:** the themes are in `store/theme-installer/`, which the build packs into `store/theme-installer.vmabext` beside the app. `src/app/LookPainter` and `Backdrop` draw them.

**Pop out avatar** (command bar) moves the avatar into a borderless, see-through window on your desktop (a "desktop mascot"). Clicks on empty areas go through to the windows behind it.
- **Move it:** drag the avatar.
- **View:** scroll to zoom, Ctrl+scroll to resize the window, Shift+scroll to turn the avatar, double-click to reset.
- **Menu:** right-click for *Always on top* and *Back to main window* (Esc or Alt+F4 also bring it back).
- **Start-up:** the window remembers its position and size. `--pop-out` starts the app in this mode.
- **Check it:** `tests/check_avatar_window.ps1 -Vrm <file>` confirms the transparency and click-through behaviour.

**Capturing the popped-out avatar in OBS** (**Sources → + → Window Capture**):
- **Window:** `[VMagicAllBody.exe]: VMagic All Body avatar`
- **Capture Method:** **"Windows 10 (1903 and up)"**.
  - Leave it off "Automatic": for this app Automatic picks BitBlt, and BitBlt cannot see a transparent window, so the capture is just black.
  - "Windows 10 (1903 and up)" (Windows Graphics Capture) captures the avatar with its transparency, and keeps capturing when other windows cover it.
- Untick **Capture Cursor**.
- The window's size is the capture resolution: **Ctrl+scroll** on the avatar resizes it.
- An AI assistant can pop out and size the avatar for you, and run OBS too: see [AI control, with OBS](../README.md#ai-control-with-obs).

If you need the BitBlt method, or your OBS shows black around the avatar, use the chroma-key mode instead:
1. Right-click the avatar and choose **Background → Solid colour (for OBS capture)**. The colour is the one set with **Background…** on the Avatar page; green is the default.
2. In OBS, right-click the source → **Filters → + Chroma Key**, with **Green** or your **Custom** colour.

This works with any capture method. *Transparent* switches back to the click-through desktop mascot, and the choice is remembered.

How it was tested:
- `tests/check_obs_wgc.ps1 -Vrm <file>` captures the window with Windows Graphics Capture, the API behind OBS's "Windows 10 (1903 and up)" method:
  - **Transparent:** the avatar, with an alpha channel (see-through background).
  - **Solid colour:** the avatar on the chroma-key colour.
- `tests/check_obs_capture.ps1 -Vrm <file>` shows the BitBlt result:
  - **Transparent:** nothing.
  - **Solid colour:** the avatar.

The **Voice** page adds lip sync from your voice, on top of the camera:
- **Setting it up:** turn on *Move the mouth when I talk* and pick your microphone. The choice is remembered. The level meter turns green and says "● Voice detected" while your voice is detected. Raise **Sensitivity** if quiet speech is missed; lower it if background sound opens the mouth.
- **Talking:** your voice picks the mouth shape (A, I, U, E or O), and the mouth opens to whichever is wider, the camera or the voice. The mouth follows your words even when the camera can't see it clearly (head turned, hand in front).
- **Silent:** the camera drives the mouth exactly as before.
- **Calibrate vowels…** teaches the app your own A, I, U, E, O:
  - Say each vowel in your normal voice and hold it for about a second; the dialog moves on by itself.
  - It warns if two vowels sounded almost the same, so you can retry with clearer mouth shapes.
  - The calibration is saved, and from then on your voice is compared with your own vowels instead of the built-in ones.
  - **Use default vowels** goes back to the built-in ones.
- **Background sound:**
  - Only voiced sound counts as speech, so steady noise (fans) and clicks (typing) don't open the mouth.
  - The room's noise level is learned continuously.
- **How it works:** `src/audio/VoiceAnalyzer`, written from scratch, runs every 10 ms:
  - LPC spectral envelope, matched against templates made by synthesising each vowel at several vocal-tract sizes and two pitches
  - pitch-based voicing check
  - adaptive noise floor

  The avatar's `ih`/`ee` (VRM 1.0) or `I`/`E` (VRM 0.x) mouth shapes are now used too, and VMC output sends `A I U E O`.
- **Tools:**
  - `run.ps1 --probe-mics` opens each microphone for a second and prints its level. Nothing is recorded.
  - `run.ps1 --voice <file.wav>` prints the speech and vowels found in a 16-bit WAV file.
  - Add `--calibrate <vowels.wav>` to calibrate first from a recording of a, i, u, e, o separated by pauses.

## Build and run

The app icon lives in `resources/`:
- `app_icon.png` is the 512 px master.
- `app_icon.ico` holds 9 sizes from 16 to 256 px, compiled into the `.exe` through `app.rc.in`, which also holds its version details.
- The 16, 32, 48 and 256 px PNGs are the window icon, set in `main.cpp`.

To change the icon, regenerate these files from a new square image.

Prerequisites:
- Visual Studio Build Tools 2022 or newer (MSVC, C++ desktop workload)
- CMake 3.21 or newer, and Ninja
- Qt 6.10 for MSVC 64-bit, at `C:\Qt\6.10.3\msvc2022_64`, with the Multimedia and WebSockets modules (override the path with `QT_DIR`)

One-time setup:

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\fetch_deps.ps1
```
Fetches ONNX Runtime (DirectML) and DirectML from nuget.org.

The models also need converting once:
1. Put these files from `https://storage.googleapis.com/mediapipe-assets/` in `native/models/src/`:
   - the `.tflite` models `pose_detection`, `pose_landmark_{lite,full,heavy}` and `hand_landmark_full`
   - `hand_landmarker.task`; the converter takes the palm detector for Seated mode from it. Without it, Seated mode finds hands from the pose only.
   - `face_landmarker.task` (from MediaPipe's Face Landmarker model page); the converter takes the 478-point face mesh and the blendshape model from it.
2. Create a Python 3.12 venv with `tensorflow==2.17.1 tf2onnx==1.16.1 onnx==1.17.0 onnxruntime==1.20.1 "numpy<2" "protobuf<5"`:
   ```powershell
   uv venv --python 3.12 native\tools\.venv
   ```
3. Run the converter:
   ```powershell
   native\tools\.venv\Scripts\python -I native\tools\convert_models.py
   ```

Build:

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\build.ps1
```
This configures `build-native/` with `qt-cmake` and Ninja on the first run, then builds.

**Translations** live in `native/translations/vmagicallbody_<language>.ts` (Qt Linguist files). The build compiles them into the exe. After adding or changing interface text, refresh the `.ts` files, then translate the new entries in Qt Linguist or any text editor:
```powershell
cmake --build build-native --target update_translations
```
The build reports how many entries are still untranslated. Untranslated text shows in English.

Run:

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\run.ps1
```
Runs with Qt's DLLs on PATH.

## Unit tests and coverage

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\coverage.ps1
```
This builds the tests in `build-native-coverage\`, runs them all, and prints how many lines of `src\` they ran, file by file, next to the result of the last run. It fails when a test fails or when coverage is below 80%.

- `-Open` opens the report in the browser. Each file unfolds to the lines that no test runs.
- `-Minimum <percent>` changes the limit.
- `-Only unit` leaves out the app's own checks (`--selftest` and others), `-Only app` runs nothing else.

The report, a Cobertura file for other tools, and the history of results (`history.csv`) are in `build-native-coverage\coverage\`. The coverage tool comes with the Visual Studio Build Tools.

The tests are in `tests\unit\`, one program per area, written with Qt Test:

| Program | What it covers |
|---|---|
| `tst_avatar` | Reading glTF and VRM 0.x/1.0 files (broken ones too), posing, expressions, constraints, hair, drawing |
| `tst_tracking` | Cropping, the neural networks on the pictures in `tests\data`, the tracking worker |
| `tst_services` | VMC output, the Stream Deck channel, single start, log and crash reports, languages, microphone input |
| `tst_extensions` | Extension manifests, tokens, permissions, commands, requests, guides, poses and their rate, message limits, slow programs, moving the avatar (blending, fading, order), the example manifests |
| `tst_extension_install` | Extension packages (hostile ones too), installing, updating and removing, programs that exit, hang or leave others behind, the Extensions page, the window with instructions |
| `tst_mcp_server` | The finished AI control package: installing and starting it, its key, both generations of MCP, every tool, wrong requests, the program for Claude Desktop |
| `tst_themes` | Theme packages (bad ones too), the contrast of what each theme really draws, every control in every theme, and the store: installing, updating, removing |
| `tst_widgets` | Theme (contrast, font, text size), the Appearance window, widgets, keyboard and screen reader support, camera preview, avatar view, desktop avatar window, vowel calibration |
| `tst_mainwindow` | Every setting, a name for every control, nothing cut off with large text, opening avatars, camera frames, extensions that move the avatar or manage the app, errors, restoring the settings |

The solver's behaviour is checked by `--selftest`, which runs along with them.

The tests never open your camera or microphone: pictures and sound are played into the app instead. Your settings, log and running app are left alone, and no window appears on the screen. Starting a real camera or microphone is therefore not covered; use `--probe-cameras` and `--probe-mics` for that.

To add a test program, create `tests\unit\tst_<name>.cpp` and list it in `tests\unit\CMakeLists.txt`. `TestSupport.h` has the shared helpers, such as a complete little avatar (`testVrm()`) that a test can change or break.

## Distribution (standalone .exe)

```powershell
powershell -ExecutionPolicy Bypass -File native\tools\package.ps1
```
This makes an optimised Release build in `build-native-release\` and installs it with `cmake --install`. It creates:
- **`dist\VMagicAllBody\`**: a self-contained folder (about 230 MB). Double-click **`VMagicAllBody.exe`** to run it. Neither Qt nor Visual Studio is needed, and the folder can be moved or copied to another Windows 10/11 x64 PC.
- **`dist\VMagicAllBody-<version>-win64.zip`**: the same folder zipped (about 110 MB), for use without installing.
- **`dist\VMagicAllBody-<version>-setup.exe`**: the installer, built by [Inno Setup 6](https://jrsoftware.org/isinfo.php) from `installer\VMagicAllBody.iss`. It installs for the current user, without an administrator, into `%LOCALAPPDATA%\Programs\VMagicAllBody`, and updates an older copy there. Without Inno Setup, this file is skipped with a warning.
- **`dist\symbols\VMagicAllBody-<version>.pdb`**: debug symbols. Don't share them, but keep them for every release: they turn a crash report from that version into a call stack.
- **`dist\VMagicAllBody\StreamDeck\VMagicAllBody.streamDeckPlugin`**: the Stream Deck plugin, ready to double-click.

What goes into the folder:
- **Qt files:** the exe plus Qt's DLLs and plugins, including the FFmpeg camera backend. These come from Qt's CMake deploy script (`qt_generate_deploy_app_script`, which runs windeployqt), set up in `CMakeLists.txt`.
- **Tracking:** ONNX Runtime and DirectML, plus the tracking models in `models\`.
- **Microsoft Visual C++ runtime DLLs,** copied next to the exe, so no separate redistributable install is needed.

**Check the package:** `tests\check_package.ps1` runs the packaged exe with only Windows on PATH. It checks the solver self-test, GPU inference (face expression scores included), avatar rendering, checking extension packages, the store, microphones, the main window opening and closing, the Stream Deck control channel answering while it runs, and the plugin file. It also checks that no terminal opens, that a second start hands over to the first, that the log and a crash report are written, and that the license texts are there. Close the app before running it.

**Making a release:**
1. Raise `VERSION` in `CMakeLists.txt` and the badge in the root README, and update `CHANGELOG.md`. The exe, the About section, the log, the zip and the installer all take it from there.
2. Run `tools\coverage.ps1`. Then close the app and run `tools\package.ps1` and `tests\check_package.ps1`.
3. Commit, and push to `main`.
4. On GitHub, draft a release with the tag `v<version>` on `main`. Attach the setup file, and give its SHA-256 (`Get-FileHash`) in the notes.
5. Publish it, then download the setup file and compare its SHA-256. The README's download link always leads to the latest release.
6. Keep the `.pdb`, and don't share it.

The files aren't code-signed yet, so Windows SmartScreen warns the first people who download the installer.

**Files on a user's PC:**
- `%LOCALAPPDATA%\VMagicAllBody\logs\`: the log, up to 1 MB plus the previous one. It holds versions, warnings and the errors the app showed, and may include file paths.
- `%LOCALAPPDATA%\VMagicAllBody\crashes\`: the last few crash reports (`.dmp`). Open one in Visual Studio with the matching `.pdb`.
- `%LOCALAPPDATA%\VMagicAllBody\extensions\`: the installed extensions, with their output in `logs\extensions\` and the files they save in `extension-data\`.
- `HKCU\Software\VMagicAllBody`: the settings. The uninstaller removes the logs, crash reports and extensions but keeps these and `extension-data\`.

Nothing is sent anywhere. **Avatar page → About → Open log folder** opens the folder.

The packaged app and the development build share the same saved settings: last avatar, camera, theme and so on.

## Using it with your avatar app
1. Start the camera and stand back so your body is in frame. Then click **Calibrate** while looking straight at the screen.
2. Tick **Send to VSeeFace / Warudo / VMagicMirror**. The default target is `127.0.0.1:39539`.
3. Enable the VMC receiver in the avatar app on the same port. In VMagicMirror that's the VMC Protocol receive setting.

## How it works

The camera image goes through four stages:

1. **Camera:** Qt Multimedia `QCamera` feeds a `QVideoSink`. `TrackingWorker::submitFrame` keeps only the latest frame.
2. **Tracking thread** (ONNX Runtime + DirectML, about 8 ms per frame on an RX 7800 XT):
   - **Pose:** an SSD detector runs first. After that the 33-point pose landmark model follows the person using its own ROI.
   - **Hands:** the crop is seeded from the pose's wrist, index and pinky points (MediaPipe Holistic style), so handedness is always known. After that the hand landmark model tracks the hand with its own ROI.
   - **Face:** the crop is seeded from the pose's face points. After that the 478-point face mesh (with irises, MediaPipe Face Landmarker's model) tracks the face with its own ROI. The blendshape model then turns 146 of those points into 52 expression scores. It's tiny, so it runs on one CPU thread (well under a millisecond; more threads would only spin between frames).
3. **GUI thread:** `AvatarSolver` retargets the landmarks onto a normalized humanoid rig (rest = identity). It uses One Euro filters, confidence gates, a fade to rest pose on loss, and grounding.
   - **Flick reduction:**
     - Glitch rejection: a landmark that jumps in one frame is held until the next frame confirms the jump.
     - Visibility hysteresis: a part needs the full threshold to start tracking, but only 60% of it to keep tracking.
     - Arms keep following the pose during brief visibility dips instead of freezing and jumping.
     - Short hand-model dropouts (up to 0.3 s) keep the last wrist and finger pose.
     - Fast movements are never mistaken for glitches, so they don't stutter.
     - Poses and faces missed for up to 0.3 s carry on from the last filtered values.
     - Hips at the edge of the image don't switch on and off, and the avatar stays where it is when they come into view or leave it.
     - Two easing stages between solved and shown pose, so 30 fps tracking doesn't judder at 60 fps.
     - The seated lean holds still until you clearly move.
     - Low filter beta, so noise alone doesn't open the filter. The **Smoothing** slider still trades steadiness against delay.
4. **Output:** `VmcSender` sends OSC bundles over UDP, and `SkeletonView` draws the preview.

## Avatar rendering (`src/avatar/`)
- **`GltfModel`** reads the `.vrm` (binary glTF) without third-party libraries: nodes, skins, morph targets, sparse accessors, materials, `KHR_texture_transform`, and embedded PNG/JPEG textures. Every index and buffer range is bounds-checked.
- **`VrmAvatar`** handles both VRM 0.x (`VRM` extension) and VRM 1.0 (`VRMC_vrm`):
  - The humanoid map, using each version's bone names.
  - Retargeting the normalized rig onto the model's own bones, with three-vrm's formula. VRM 0.x models are turned 180° to face the camera.
  - Hip translation scaled to the avatar's size.
  - Expressions: blink left/right, A/I/U/E/O, joy/happy and sorrow/sad.
  - Eyebrows: Perfect Sync expressions (each side) or VRoid `Fcl_BRW_*` morph targets (both sides).
  - Eye gaze: VRM look-at with eye bones or look expressions, with the model's range maps (VRM 0.x `firstPerson`, VRM 1.0 `lookAt`).
  - VRM 1.0 node constraints (roll, aim, rotation), which drive twist and sleeve helper bones.
- **`SpringBones`** simulates hair and clothes UniVRM-style (Verlet integration with sphere and capsule colliders, sub-stepped at 60 Hz). It handles VRM 0.x's Unity-space offsets.
- **`AvatarRenderer`** draws with OpenGL 3.3:
  - GPU skinning through a joint uniform buffer; morph targets are blended on the CPU and re-uploaded only when weights change.
  - MToon 0.x and 1.0 toon shading (shade colour and texture, shift/toony, rim light, emission).
  - Inverted-hull outlines with the outline-width mask, in world or screen units.
  - Opaque, cutout and blended alpha modes, sorted by render queue.

Render a model headlessly for testing:
```powershell
native\tools\run.ps1 --render my.vrm --out out.png --pose test
```
The poses are:
- `rest`
- `test`
- `seated`: the solver's Seated mode pose, with the Seated torso camera
- `leanstill` / `leanforward` / `leanback`: the solver's seated pose sitting still, 15 cm closer to the camera and 10 cm further away, seen from the side (lean check)
- `armsup`: the solver's pose with the left arm raised high and the right arm hanging (shoulder posture check)
- `face` / `look`: the rest pose close up, with the eyes straight ahead or turned 25° left and 10° up (look-at check)
- `browsup` / `browsdown`: the rest pose close up with the eyebrows fully raised / lowered
- `happy` / `happyshut` / `sad`: the rest pose close up with the avatar's happy expression, the same with your eyes closed, or the sad expression
- `gaze`: the rest pose close up with the solver's tracked gaze for irises turned 15° to the side and 10° up
- `swing`: runs 3 s of spring simulation and fails on non-finite transforms

## Verification
- **Seated hand tracking:** `run.ps1 --image <photo> --seated` runs the tracker with Seated mode's hand tracking and prints each hand's position and left/right score. Compared with the default (standing) tracking:
  - `thumb_up.jpg`: 1 hand found instead of 0.
  - a chest-up crop of `pose.jpg`: 2 hands found instead of 0, each on the correct side.
- **Jitter benchmark:** `run.ps1 --jitter` tracks 30 s of slow motion through MediaPipe-like noise:
  - 1–2 cm landmark noise
  - one-frame 8 cm glitches
  - elbow visibility hovering at the threshold
  - 5% hand dropouts

  It prints flicks per minute, shake (the bone's path divided by the true path; 1.00 = none) and lag. At the default Smoothing:

  | | Flicks/min before → after | Shake before → after |
  |---|---|---|
  | Wrist (hand) | 29 → 0 | 1.52 → 1.13 |
  | Fingers | 10 → 0 | 1.73 → 1.32 |
  | Forearm | 6 → 0 | 1.82 → 1.26 |

  Fast-motion lag is slightly higher (16.7° → 18.1° on a 1.5 Hz arm swing).

  It also prints judder (how much the speed of an even movement jumps between rendered frames) and how much the seated upper body moves while the person sits still.
- **Lip sync:**
  - Synthetic vowels (two pitches, 16 and 48 kHz) are recognised 20 of 20 times. Steady noise and typing-like clicks never count as speech.
  - English words from Windows' text-to-speech, in male and female voices:
    - right: "see" (i) and "bed" (e) for the male voice; "spa" (a), "see" (i) and "so" (o) for the female voice
    - close: male "spa" read as 'o' and male "so" as 'u'
    - wrong: "zoo", pronounced further forward than Japanese 'u', is heard as 'e' or 'i'; female "bed" ties between 'o' and 'i'

    Mouth opening follows the voice reliably; the vowel is a best guess.
  - With vowel calibration, each voice first saying "ah, ee, oo, eh, oh":
    - text-to-speech words: 7 of 10 right instead of 5 (male "spa" now 'a', female "bed" now 'e')
    - a synthetic voice far from the adult templates: 5 of 5 instead of 2
- **Solver self-test:** `run.ps1 --selftest` runs 62 checks, synthetic poses, lip sync, idle animation, expressions, eye gaze, eyebrows and languages:
  - rest pose and mirroring
  - elbow and knee hinge
  - grounding
  - finger curl and head turn
  - Seated mode: sitting pose, ignoring guessed hips, upright torso while you lean sideways and twist, leaning forward and back from the face's distance (head turns and nods ignored, head and resting arms kept), shoulder shrug and tilt, shoulders steady under loose clothing, no sideways sway, arms following tracked hands, stopping and restarting hand tracking (hands on the lap), untracked arms staying still while the shoulder and arm landmarks jump, and switching back to full body
  - the head's place, which extensions can read: follows the head sideways and up, hardly its turning, and is gone without a face
  - glitch rejection, and a noise regression run of the jitter benchmark (no flicks, limited shake, in both modes), sitting still, even movement, hips at the image edge and short dropouts
  - lip sync: vowel recognition, ignoring noise and typing, mixing camera and voice, and vowel calibration
  - idle animation:
    - auto blinks (not while tracked unless asked)
    - head-turn blinks
    - eye movement range and eye contact
    - head drift only when not tracked
    - breathing rate, variation, deep breaths and the in/out-breath shape
    - with nobody in view, breathing moves the chest; the shoulders move only slightly (about a degree on deep breaths)
    - tracked bones and blinks left untouched
  - expressions from the blendshape scores:
    - smile → happy, a sad face → sad, a relaxed face → neither
    - open jaw, rounded, pursed and stretched lips → A, O, U, E
    - a face resting with a slight smile is not happy; the switches and the sensitivity slider
    - no movement from score noise
  - eye gaze:
    - sideways and up, mirrored, relative to the head and to off-centre resting irises
    - held through blinks; back to the idle eye motion when the face is lost or the switch is off
    - steady under landmark noise
    - small eyes: open, blink, wink, looking down and gaze
    - 80 s of talking: the eyes stay open, and real blinks still close them
    - a happy face doesn't close the avatar's eyes (on a small generated VRM), and talking isn't smiling
    - glasses: shallow blinks close fully, reflections on one lens move neither the gaze nor the lids much
    - speed of eye movements, and recovery when tracking starts with the eyes shut
  - eyebrows:
    - raise and frown against the resting height
    - still through head turns, blinks and an open mouth
    - no twitching from landmark noise, over 12 different noise sequences
    - each side, mirroring, strength and the switch
  - languages: Windows language names map onto the supported languages, and every translation is compiled in, loads and translates (Qt's dialogs too)
- **Stream Deck:** with the app running, `node tests/check_remote_control.mjs` checks the control channel. That covers commands, state updates to every client, errors, and refusing website origins. `node tests/check_streamdeck_plugin.mjs` runs the plugin's own code against a fake Stream Deck and the app: key states, presses, and calibrate. Add `offline` with the app closed to check the alerts. Both leave the app's settings as they found them and need Node.js 22 or newer.
- **Extensions:** `node tests/check_extensions.mjs` acts as an extension's program against the running app: refused web pages and tokens, permissions, 60 and 10 poses a second, and commands. The top of the file says how to connect it.
- **Pipeline vs Google reference:** `tests/compare_reference.py tests/data/<image>` compares this pipeline's landmarks with the official MediaPipe Tasks output.
  - `pose.jpg`: median error 2.6% of torso length.
  - `portrait.jpg`: face mesh median error 1.1% of eye distance. Blendshape scores differ from Google's by 0.011 on average. The script still ends with `MISMATCH` for this photo: the legs are outside the picture, so both trackers guess them and the body error is 7.5%. Use `pose.jpg` for the body.
- **Qt review:** the code was reviewed with the Qt Company `qt-cmake-project` and `qt-cpp-review` agent skills, installed in `.claude/skills/`.

## Known limits
- In Full body mode, hands are only found from the body pose. The palm detector is used in Seated mode only, where hands are close and large; far-away hands are too small for it.
- Blinks, eyebrows and eye gaze come from mesh geometry, measured against your own resting face. Happy, sad and the mouth come from the blendshape model.
- The avatar's own happy and sad shapes are used as they are. Some VRoid models' sad shape is subtle.
- Rest pose and VMC bone offsets come from a built-in average rig. Receivers apply the rotations to your VRM's own bones.
- Not rendered yet:
  - normal maps, MatCap, UV animation, shadows
  - first-person mesh annotations
- Skins with more than 256 joints are rejected with a clear message.
