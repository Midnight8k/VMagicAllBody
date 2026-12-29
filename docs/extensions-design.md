# VMagic All Body extensions: design

How extensions, themes and the store work, and why they are built this way. It is for people who change the app itself.

**To make an extension,** read [the guide](../native/extensions/README.md) and [the protocol reference](../native/extensions/PROTOCOL.md) instead.

**Status:** everything here is built and was first released in version 0.3.0 (28 December 2026), apart from what is named as left out or as a later idea. Managing the whole app (`app.manage`) and AI control followed in 0.4.0. The text was first written as a plan against version 0.2.0, so some parts still read like one.

**Contents**
1. [Scope](#1-scope)
2. [How it fits together](#2-how-it-fits-together)
3. [The package](#3-the-package)
4. [Installing and running](#4-installing-and-running)
5. [The protocol](#5-the-protocol)
6. [Blending with the tracking](#6-blending-with-the-tracking)
7. [Permissions and safety](#7-permissions-and-safety)
8. [The Extensions page](#8-the-extensions-page)
9. [For extension authors](#9-for-extension-authors)
10. [Build plan](#10-build-plan)
11. [Risks](#11-risks)
12. [License](#12-license)
13. [Themes and the store](#13-themes-and-the-store)

An extension is a separate program that VMagic All Body installs, starts and stops. It talks to the app over a local WebSocket: it can read the avatar's pose, change it, and use a few of the app's controls.

## 1. Scope

**The first version lets a user:**
- install an extension from one file, after seeing who made it and what it asks for;
- switch it on or off, change its settings, and remove it, all on a new **Extensions** page.

**It lets an extension:**
- read the live pose, expressions and app state;
- move bones and set expressions, blended with the tracking;
- switch body mode and hand tracking, and calibrate;
- show its own settings and a status line in the app.

**Left out of the first version:**

| Not included | Why |
|---|---|
| DLLs loaded into the app | A crash would take the app down, and the core is linked statically into the exe, so a DLL has nothing to link against |
| Camera images, microphone audio, raw landmarks | Privacy. No first-version use needs them |
| 3D props, custom avatar expressions by name | `AvatarRenderer` draws one `VrmAvatar`, whose expression slots are a fixed list. Both need their own design |
| Turning the avatar's hips, or moving them in Full body mode | Feet would slide or sink without the solver's ground handling. Seated, `setPose` can move the whole body with `offset`: the feet are out of view |
| Built-in JavaScript, an online catalogue, automatic updates | Worth adding only if people use extensions. The [store](#13-themes-and-the-store) offers only what comes with the app |

## 2. How it fits together

```mermaid
flowchart LR
    Solver[AvatarSolver::tick] -->|tracked pose| Layer[ExtensionLayer]
    Layer -->|final pose| Avatar[Avatar view]
    Layer -->|final pose| VMC[VMC output]
    Solver -.->|snapshot| Server[ExtensionServer<br/>own thread]
    Layer -.->|snapshot| Server
    Server -->|checked overrides| Layer
    Server <-->|WebSocket, 127.0.0.1| Ext[Extension program]
    Manager[ExtensionManager] -->|starts, stops| Ext
    Page[ExtensionsPage] --> Manager
```

| New class (`native/src/extensions/`) | Job | Thread |
|---|---|---|
| `ExtensionManifest` | Parses and checks `manifest.json` | any |
| `ExtensionPackage` | Checks and unpacks a `.vmabext` file | worker |
| `ExtensionManager` | Installed list, approval, starting, stopping, restarting | GUI, with unpacking on a worker |
| `ExtensionProcess` | One extension's program: its job object and log | one for all of them |
| `ExtensionServer` | WebSocket connections, tokens, permissions, message checks. The work is done by `ExtensionHub` | GUI, with the hub on its own |
| `ExtensionLayer` | Blends overrides into the pose. No Qt event loop, so it is easy to test | GUI |
| `ExtensionsPage` | The settings page | GUI |

### Where it joins the app

`MainWindow::onTick` changes in one place, between the solver and the outputs:

```cpp
m_solver.tick(dt);
Expressions shown = m_solver.expressions();
m_extensions->publish(PoseStage::Tracked, m_rig, shown, tracked, time);
m_extensions->applyOverrides(m_rig, shown, dt);
m_extensions->publish(PoseStage::Final, m_rig, shown, tracked, time);
// updatePose() and VmcSender::send() then take `shown` instead of m_solver.expressions()
```

Changing `m_rig` in place is safe. `AvatarSolver::tick()` and `solve()` both start by writing every bone, and the hips, from the solver's own state, so an override never feeds back into tracking. `solve()` runs between ticks, when a camera frame arrives, so `MainWindow` puts the shown pose back afterwards: the skeleton view could otherwise draw the pose without the extensions for one frame.

### Threads

- The GUI thread already solves the pose and draws the avatar, so it does no JSON or socket work for extensions.
- Going out, it copies the pose into a snapshot and hands it over. The server thread turns it into JSON.
- Coming in, the server thread checks each message and keeps only the newest override per extension behind a mutex. The next tick picks it up. `TrackingWorker::submitFrame` uses the same pattern.

## 3. The package

A `.vmabext` file is a zip with `manifest.json` at its root.

```json
{
  "manifest": 1,
  "id": "com.example.wave",
  "name": "Wave",
  "version": "1.0.0",
  "author": "Example",
  "description": { "en": "Waves when you press a key.", "pt_BR": "Acena quando você aperta uma tecla." },
  "homepage": "https://example.com/wave",
  "icon": "icon.png",
  "api": 1,
  "minAppVersion": "0.3.0",
  "run": { "program": "bin/wave.exe", "arguments": [] },
  "permissions": ["pose.write"],
  "settings": [
    { "key": "hand", "type": "choice", "label": "Hand", "default": "right",
      "options": [ { "value": "left", "label": "Left" }, { "value": "right", "label": "Right" } ] },
    { "key": "speed", "type": "number", "label": "Speed", "min": 0.5, "max": 2, "step": 0.1, "default": 1 },
    { "key": "test", "type": "action", "label": "Wave now" }
  ]
}
```

| Field | Rule |
|---|---|
| `id` | Lower-case letters, digits, `.` and `-`, with at least one dot, up to 64 characters. No part may be a Windows device name such as `con` or `aux`, because the id becomes a folder name |
| `version`, `minAppVersion` | `major.minor.patch` |
| `api` | Extension protocol version, see section 5 |
| `run.program` | An `.exe` inside the package. No `.bat`, `.cmd` or scripts |
| `name`, `description`, `label` | Text, or one text per language with `en` required |
| `settings[].type` | `toggle`, `choice`, `number`, `text` or `action` (a button) |

**No runtime is provided.** Authors using Python or Node bundle their program into an `.exe`. An extension that needs a password or access token asks for it and stores it itself; settings kept by the app are not secret.

**All text from an extension is shown as plain text.** Qt labels guess the format by default, so they must be set to `Qt::PlainText`.

### Checks before anything is written

The whole package is refused if any of these fail:
- up to 200 MB zipped, 500 MB unpacked and 5,000 files, counted while unpacking rather than trusted from the zip header;
- no absolute paths, drive letters, `..`, `\`, `:`, links, device names, or names ending in a dot or space;
- no two names that differ only by case;
- a valid manifest, whose program and icon exist in the package.

**Reading the zip:** use [miniz](https://github.com/richgel999/miniz) (MIT), pinned by version and checksum and downloaded by `fetch_deps.ps1`, with its license added to `THIRD-PARTY-NOTICES.txt`. Qt has a zip reader, but only as a private class (`qzipreader_p.h`) that may change between versions.

## 4. Installing and running

### Where things go

| What | Where |
|---|---|
| Programs | `%LOCALAPPDATA%\VMagicAllBody\extensions\<id>\` |
| The extension's own files | `%LOCALAPPDATA%\VMagicAllBody\extension-data\<id>\` |
| Output and errors | `%LOCALAPPDATA%\VMagicAllBody\logs\extensions\<id>.log`, 1 MB plus the previous one (`<id>_old.log`) |
| On/off, approved permissions, settings | `HKCU\Software\VMagicAllBody`, under `extensions/<id>` |
| Order | One list of ids beside them, `extensions/order`. New extensions go below those the user has moved, by name |

Extensions stay out of the app's own folder: it already has a `plugins` folder for Qt, and `package.ps1` empties the packaged copy.

### Installing

1. The user double-clicks the file, drops it on the window, or picks **Install extension…**. If the app is running, `SingleInstance` passes the path on, as it does for `--avatar`. The file type runs `--install-extension <file>`.
2. The app checks the package and keeps the file locked, so that what is installed is what the user saw. Then it shows the name, version, author and permissions, with this warning:

   > Extensions are programs. This one can do anything on your PC that you can. VMagic All Body has not checked it. Allow it only if you trust where you got it.

   **Cancel** is the default button. There is no way to skip this step, from the command line or otherwise.
3. The files are unpacked into a temporary folder beside the final one, then renamed into place, so a failure never leaves half an extension. If Windows marked the file as downloaded, the unpacked programs get the same mark.
4. The approved permissions are saved and the extension starts.

**Updating** is the same with a newer file. The dialog shows both versions and highlights new permissions. The old folder is kept until the new one is in place, and restored if that fails.

**Removing** stops the program and deletes its folder, approval and settings. Its own files, and its log, are deleted only if the user ticks that box. Links in those folders are deleted, never followed.

**A folder copied in by hand** is listed as *Not approved* and never starts until the user approves it. If an approved extension's folder disappears, its approval goes too.

### Starting

`ExtensionManager` starts each enabled extension with `QProcess`, in its install folder, with these environment variables:

| Variable | Value |
|---|---|
| `VMAB_EXTENSION_URL` | `ws://127.0.0.1:<port>`, on a free port chosen by Windows |
| `VMAB_EXTENSION_TOKEN` | A random 256-bit token, new for every start and never saved |
| `VMAB_EXTENSION_DATA` | Its data folder |
| `VMAB_LANGUAGE` | The interface language, e.g. `pt_BR` |

- **`main.cpp` starts extensions, not the `MainWindow` constructor,** because the unit tests build a `MainWindow`.
- **Copies opened with `--new-instance` don't start extensions,** or each would run twice. They don't install any either.
- **`--no-extensions`** starts the app without running any, for troubleshooting. They are listed, and can be removed or switched on.

### Stopping and failing

| Event | What happens |
|---|---|
| The user switches it off | It gets `shutdown` and 2 s to finish, then is ended |
| The app closes | The same for all of them at once, so closing takes at most about 2 s |
| The app crashes | Windows ends the extensions and whatever they started, because each is created inside a job object that closes with the app |
| It exits by itself | Restarted after 1, then 5, then 15 s. If it exits again, it is marked *Stopped working* until the user turns it back on. Running for a minute resets the count |
| No `hello` within 30 s of starting | Ended and marked *Did not start*. The limit is long because bundled Python programs start slowly |
| No answer to a ping for 15 s | Ended, and counted as an exit. Not done to a folder loaded by its author, who may have it stopped in a debugger |
| The program is damaged | *Did not start*, with the reason. Windows' own message box about it is turned off: it would hold up every extension until closed |

In every case its hold on the avatar fades out (section 6).

## 5. The protocol

This is a **new channel**, separate from the Stream Deck one. `RemoteControl` stays on port 39590 with protocol 1, so existing Stream Deck plugins keep working.

Messages are JSON text with a `type`. Unknown fields are ignored on both sides. If a request has an `id`, its answer (`ok` or `error`) repeats it.

### Connecting

```json
→ { "type": "hello", "api": 1, "token": "…" }
← { "type": "welcome", "api": 1, "app": "0.3.0", "extension": "com.example.wave",
    "permissions": ["pose.write"], "language": "en", "settings": { "hand": "right", "speed": 1 },
    "bones": ["Hips", "Spine", "…"], "expressions": ["blinkLeft", "…"],
    "state": { "bodyMode": "seated", "handTracking": true, "camera": "running" } }
```

`hello` must be the first message, within 5 s. A wrong token closes the connection. Each token allows one connection at a time. Any connection with an `Origin` header is refused, so web pages can't get in even before the token check.

### Extension to app

| `type` | Fields | Permission |
|---|---|---|
| `subscribe` | `stage`: `tracked` or `final`; `rate`: 1 to 60 per second, or 0 to stop | `pose.read` |
| `setPose` | `bones`, `mode`, `weight`, `holdMs` | `pose.write` |
| `setExpressions` | `values`, `mode`, `weight`, `holdMs` | `pose.write` |
| `release` | none: lets go of everything it set | `pose.write` |
| `command` | `name`: `setBodyMode`, `setHandTracking` or `calibrate`; `value` as in `RemoteControl` | `app.control` |
| `request` | `name` and `arguments`: use any control of the app, see section 7. Answered with `result` | `app.manage` |
| `status` | `level`: `ok`, `warning` or `error`; `text` up to 120 characters | none |
| `guide` | Instructions for the user, after they pressed a button | none |

### App to extension

| `type` | When |
|---|---|
| `pose` | At the subscribed rate |
| `state` | Body mode, hand tracking or camera changed. The values are in `state`, as in `welcome` |
| `settings` | The user changed a setting (all values are sent) |
| `action` | The user pressed one of its buttons. `key` says which |
| `shutdown` | It should save and exit |
| `ok`, `error` | Answers. Errors have a readable `message` and a fixed `code`: `bad_message`, `hello_required`, `unsupported_api`, `bad_token`, `already_connected`, `permission_denied`, `unknown_type`, `bad_value`, `rate_limited`, `failed`, `not_asked` or `message_too_large` |

```json
{ "type": "pose", "stage": "tracked", "time": 1234.567,
  "tracking": { "Head": true, "LeftArm": false },
  "hips": [0, 0.92, 0], "headOffset": [0.04, -0.01, 0.02],
  "bones": { "Head": [0.01, 0.12, 0, 0.99] },
  "expressions": { "blinkLeft": 0.1, "happy": 0.6 } }
```

**`headOffset`** is where the user's head is, in metres from its resting place, or `null`. The seated avatar deliberately stays on its chair, so the bones alone don't tell an extension that the user moved sideways. `AvatarSolver::headOffset()` measures it from the face's place and size in the image, at the joint with the neck, so that turning the head hardly changes it.

**Two stages:** `tracked` is the pose before any extension, `final` is what the avatar shows. An extension that reads and also writes should use `tracked`, or it will react to itself.

### Conventions

| What | Convention |
|---|---|
| Axes | +X is the avatar's left, +Y up, +Z toward the camera |
| Rotations | `[x, y, z, w]`, local to the parent bone. Zero rotation is a T-pose |
| Bone names | The 52 in `HumanoidRig::unityName`, the same as in VMC |
| Positions, time | Metres, seconds |
| Expressions | The fields of `Expressions`: 0 to 1, except `lookYaw` and `lookPitch` in degrees |

These are the app's own axes. VMC uses Unity's, so authors must not copy rotations from VMC code unchanged. The reference must say so prominently.

### Limits

| Limit | Value | Over it |
|---|---|---|
| Incoming message | 64 KB | Connection closed |
| Incoming rate | 120 per second | Extra ones dropped, with one `rate_limited` error and one warning in the log |
| Data waiting for a slow extension | 256 KB | Pose messages skipped until it catches up |
| Running extensions | 16 | The rest stay off, with a reason shown |

**The 64 KB limit is checked by the app, not by Qt.** When a message exceeds `QWebSocket`'s own limit, Qt 6.10.3 goes on reading the rest of it as if it were new messages. In a test, 65 KB blocked the thread for 2 s and used up all 10,000 window handles of the process. Qt's limit is therefore set to 16 MB, as a last resort only.

A message with an unknown bone, a number that isn't finite or a zero rotation is refused whole. So is one that turns `Hips`, which section 1 leaves out. An `offset` is limited to 0.2 m along each axis, and counts only as far as the avatar is seated. `HumanoidRig::hipsShift()` keeps it apart from the tracked place of the hips, because the seated camera is aimed by the hips and would otherwise follow the movement and hide it. Expressions are clamped to their range and rotations normalised.

### Why JSON

I measured a full pose (52 bones, 15 expressions) with Qt 6.10.3 on this PC, three runs:

| | Size | Build | Parse |
|---|---|---|---|
| Bones by name | 3.0 KB | 94–103 µs | 21–31 µs |
| Bones as one flat list | 1.8 KB | 37–55 µs | 11–15 µs |

A round trip over the local WebSocket took 0.12–0.13 ms (median) and under 0.7 ms at the 99th percentile. A tick is 16 ms.

Named bones are the readable choice and cheap enough: at 60 poses a second, building one takes about 0.6% of one processor core. A pose is built once per stage and rate, then shared between subscribers. A binary format would add work for authors and save nothing noticeable.

### Versions

Adding fields or message types keeps `api` at 1. Anything that would break an existing extension raises it, and the app then supports the current and previous versions. An extension that needs a newer app is not installed, and the message says which version it needs.

## 6. Blending with the tracking

Each `setPose` or `setExpressions` replaces what that extension sent before. Bones it leaves out go back to tracking.

| Setting | Meaning | Default |
|---|---|---|
| `mode: "replace"` | Moves from the tracked value to the given one by `weight` | yes |
| `mode: "add"` | Adds the given rotation or value on top, scaled by `weight` | |
| `weight` | 0 to 1 | 1 |
| `holdMs` | How long it lasts without a new message, 50 to 5000 | 500 |

- **Nothing sticks.** When the hold runs out, the extension sends `release`, or it disconnects, its effect fades out over 250 ms. New bones fade in over 100 ms.
- **Motion is smoothed.** Rotations ease toward the newest message in two stages of about 22 ms each. That is what `AvatarSolver::tick` does at the default smoothing to turn 30 camera frames a second into steady motion.
- **Changing the mode fades too.** `replace` and `add` are blended separately, so going from one to the other has no jump.
- **It costs little.** Four extensions that each move all bones and expressions take about 9 µs of a 16 ms tick on this PC.
- **Conflicts have one rule.** Extensions apply from the bottom of the list to the top, so the top one wins. The user can reorder them.
- **VMC receivers see the result too,** because VMC output comes after this step.

## 7. Permissions and safety

| Permission | Shown to the user as |
|---|---|
| `pose.read` | See your movements and facial expressions |
| `pose.write` | Move your avatar and change its expressions |
| `app.control` | Switch body mode and hand tracking, and calibrate |
| `app.manage` | Use the whole app for you: camera, microphone, avatar files, every setting and your other extensions, and see pictures of your avatar |

An extension gets only what is both in its manifest and approved.

**What this protects against:** bugs, one extension interfering with another through the app, web pages, and permissions growing silently in an update.

**What it does not:** a malicious extension. It runs with the user's own rights, so it can read files or open the camera without asking the app. Permissions limit what the app hands over, not what the program can do. The install dialog has to say this plainly, and the documentation must never call extensions sandboxed.

### Managing the whole app

`app.manage` came with 0.4.0, for the AI control extension (`native/extensions/mcp-server`). It is one permission rather than several, as an extension that can use every control could give itself the rest.

- **Through the same controls:** `AppControl` lists each setting beside the control that the window shows for it. A change from outside therefore goes the same way as a click, and is saved and shown like one. A unit test fails if a control on the settings pages is not listed.
- **All or nothing:** every value is checked before the first is changed.
- **The user still answers** for installing and allowing extensions. An extension can't press its own buttons or switch itself off, so it can't act in the user's name.
- **No camera images.** Pictures are of the avatar or the skeleton.
- **No network paths:** merely looking at one sends the user's Windows login to that server.
- **Guides only when asked:** `guide` opens a window, so it works only within 30 seconds after the user pressed a button of that extension. It is shown as plain text, with the name of the extension above it.

**Why the MCP server is an extension** and not part of the app: most people don't need it, so nothing should listen for them. It also changes with MCP rather than with the app, and proves that the protocol is enough for such a thing.

### The existing Stream Deck channel

`RemoteControl` has no login and accepts the origin `null`, which browsers also send for sandboxed frames on any website. A website might therefore be able to switch body mode or calibrate. This has not been tested, and the possible harm is small.

It matters more as the app grows, so step 1 includes a check: the log now shows which origin the real Stream Deck software sends (`Remote control: accepted a client with origin …`). If it isn't `null`, stop accepting `null`. No new commands are added to this channel.

## 8. The Extensions page

It is added last in the settings: `kSettingsPageKey` remembers pages by number, so a page in the middle would shift the saved one.

- **Top:** *Install extension…* and a short line on what extensions are.
- **One card each:** icon, name, version, author, on/off switch and status, e.g. *Running* or the extension's own status text. As on the rest of the window, status is never shown by colour alone.
- **Card details:** settings, permissions, *Open log*, *Move up*, *Move down*, *Remove*.
- **Developer tools,** closed by default: see section 9.

An extension's failure appears on its card, not in the red error bar, which is for the app's own problems. The bar is used only if the extension channel itself can't start.

The page is its own class that `MainWindow::buildSettings` adds, because `MainWindow.cpp` is already about 1,600 lines. A sixth tab may not fit at the 340 px minimum width, so it needs checking in every language.

## 9. For extension authors

- **Load a folder:** *Developer tools → Load folder…* runs an unpacked extension from where it is, without copying it. The approval dialog still appears. One whose id is installed must be removed first.
- **Run it yourself:** *Copy connection details* gives the URL and token as environment variables, so the program can run in a debugger. The token works until the app closes, whenever the app itself is not running the program.
- **Two examples** in `native/extensions/examples/`, in Python because the repository's tools already use it:
  - **Wave** writes the pose, and uses settings and a button.
  - **Pose recorder** reads the pose and saves it to a CSV file.
- **`vmab.py`,** a small module that connects a Python program, so that neither the examples nor authors need extra packages.
- **`pack_extension.ps1`** makes the `.vmabext`, turning a Python script into a program with PyInstaller if needed. The app itself checks the result, with `--check-extension <file>`: a second set of rules in the script could disagree with it.
- **A protocol reference** and a JSON schema for the manifest.

## 10. Build plan

Each step ends in something that works and can ship on its own.

**Step 1: the channel** (built)
- `ExtensionManifest` and `ExtensionServer`: approval, reading the pose and state, and commands.
- `ExtensionsPage` with only *Developer tools*, so authors can start before installing exists.
- The `null` origin check on the Stream Deck channel.
- Loaded folders are not remembered, and `setPose` answers `not_available` until step 3.
- *Done when* a script started by hand connects, receives 60 poses a second and is refused what it wasn't allowed, and the Stream Deck checks still pass.

**Step 2: installing** (built)
- `ExtensionPackage` and `ExtensionManager`, and the rest of `ExtensionsPage`: the install button, cards and settings.
- In the Inno Setup script: the `.vmabext` file type, and removing `extensions\` and its logs on uninstall. Extension data and settings stay, as the app's settings do now.
- *Move up* and *Move down* come with step 3: until extensions move the avatar, their order changes nothing.
- *Done when* an extension can be installed, updated, switched off and removed, and ending either program abruptly leaves nothing running.

**Step 3: moving the avatar** (built)
- `ExtensionLayer`, `setPose`, `setExpressions`, ordering, both examples, the reference and the packing tool.
- *Done when* the wave blends in and out smoothly in the app and over VMC, and killing it mid-wave returns the arm to tracking. Measured over VMC with the real window: the arm was back 0.24 s after the program was killed.

### Tests

| Where | What |
|---|---|
| New `tst_extensions` and `tst_extension_install` | Bad manifests; hostile zips (path tricks, bombs, duplicate names); blending, holding and fading; permissions; rate and size limits; a slow reader; restart and shutdown with a small test program |
| `tst_mainwindow` | The page, and that building a window starts no extension |
| New `check_extensions.mjs` | The protocol against the running app, like `check_remote_control.mjs` |
| `check_package.ps1` | The packaged app accepts a good extension package and refuses a bad one. It installs nothing, because approval can't be skipped |
| By hand | The page in six languages, light and dark, with keyboard and screen reader; tick rate with four extensions reading at 60 per second |

The new text also needs translating into the five other languages.

## 11. Risks

| Risk | Answer |
|---|---|
| A malicious extension harms a user and the app's name | A plain warning, mandatory approval, and a store that offers only what comes with the app. Code-signing the app would help users tell it apart |
| Antivirus flags bundled Python programs, which is common | Tell authors; make the examples easy to build from source |
| The protocol becomes hard to change | Keep version 1 small, as here, and call it a preview for now, also after its first release in 0.3.0 |

## 12. License

`native/extensions/` is under the [MIT license](../native/extensions/LICENSE), so that authors can copy the examples, `vmab.py` and the schema. The rest of the app has no license yet, which reserves all rights to it.

## 13. Themes and the store

### Themes are data, not programs

A package holds either a program (`run`) or themes (`themes`), never both. A theme package cannot ask for permissions or have settings, and the app has nothing of it to run. A theme only names colours, a font, and ways of drawing that the app already knows; [the theme guide](../native/extensions/THEMES.md) has the format.

Style sheets and pictures from themes were left out on purpose: a style sheet can load files and hide controls, and the contrast of a picture is hard to promise. The app draws every style and backdrop itself, so it can check them.

| Class | Job |
|---|---|
| `ThemeFile` | Reads and checks theme files |
| `ThemeLook` | A checked theme, as plain data |
| `Theme` | Puts a look to use: colours, font and style sheet |
| `LookPainter`, `ModernStyle` | Draw the controls of the `gloss`, `sketch` and `fluent` styles |
| `Backdrop` | Draws the picture behind the cards |
| `StoreDialog`, `ThemeGallery` | The store, and its previews |

**Readable, or refused.** A theme is refused if any text has less than 4.5:1 contrast, or any outline less than 3:1, in the light or in the dark. That includes text on the drawn backdrop. The user's own choices win over a theme: font, text size and high contrast.

**At the start,** `main.cpp` reads the approved themes before the window is made, so that the app does not appear in one look and change to another.

### The store

The store lists every `.vmabext` in the `store` folder beside the app. It works offline and needs no server. Programs from it would still be asked about like any other; themes are installed at once, as they can do no harm.

The first package is the **theme installer**, made from `native/store/theme-installer` by the build:

| Theme | Style, backdrop | Taken from |
|---|---|---|
| Frutiger Aero | `gloss`, `sky` | The look of the late 2000s: glass, skies, grass, bubbles, aurorae |
| Handwritten | `sketch`, `paper` | Hand-drawn interfaces such as PaperCSS, Wired Elements and Excalidraw. Font: Patrick Hand |
| Windows 11 | `fluent`, `mica` | Sizes and colours of Microsoft's WinUI. Icons come from the PC's own Segoe Fluent Icons font, and the background is the user's wallpaper, blurred. No Microsoft font or picture is shipped |
| OpenDyslexic | `flat`, `plain` | The OpenDyslexic font on calm colours |

The second is **AI control**, a program: the MCP server from `native/extensions/mcp-server`. The app asks before installing it, like any other program.

**An online list** could be added to the same window later. It would need a server, signed packages, and a way to report and withdraw them.
