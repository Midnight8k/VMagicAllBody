# Stream Deck plugin for VMagic All Body

The VMagic All Body Stream Deck plugin puts the app's most-used controls on physical keys. It switches between **Full body** and **Seated**, starts and stops **hand tracking**, and **calibrates**. It works while another window, such as OBS or a game, has the focus. The keys light up to show the app's current state, so the Stream Deck doubles as a status display.

- [Installing](#installing)
- [The keys](#the-keys)
- [How it works](#how-it-works)
- [Files](#files)
- [Developing the plugin](#developing-the-plugin)
- [Adding a new key](#adding-a-new-key)
- [Testing](#testing)
- [Troubleshooting](#troubleshooting)

## Installing

**From the packaged app:** double-click `StreamDeck\VMagicAllBody.streamDeckPlugin` in the app's folder. Stream Deck installs it and adds a **VMagic All Body** category to its action list. Drag the keys you want onto your Stream Deck.

**From source:** `native\tools\package.ps1` builds the `.streamDeckPlugin` file along with the app (see [Packaging](#packaging)). To work on the plugin without packaging, see [Developing the plugin](#developing-the-plugin).

**Requirements:** Windows 10 or newer and the Stream Deck software 5.0 or newer. The plugin uses Stream Deck SDK version 2.

The app and Stream Deck can start in any order. The plugin finds the app within 2 seconds of it starting, and reconnects by itself after the app closes or restarts.

## The keys

| Key | Command sent | Lit (teal) while |
|---|---|---|
| **Stand (full body)** | `setBodyMode` → `fullBody` | Full body is on |
| **Sit (seated)** | `setBodyMode` → `seated` | Seated is on |
| **Start hand tracking** | `setHandTracking` → `true` | hands are tracked |
| **Stop hand tracking** | `setHandTracking` → `false` | hand tracking is stopped (hands rest on the lap) |
| **Stand / sit toggle** | `setBodyMode` → `toggle` | shows the current mode |
| **Hand tracking toggle** | `setHandTracking` → `toggle` | shows whether hands are tracked |
| **Calibrate** | `calibrate` | single image; a tick confirms the press |

- **Hand tracking** is the Seated-mode setting, the same as **Ctrl+H** in the app. Changing it while standing is remembered for the next time you sit.
- **Calibrate** does the same as the app's Calibrate button. Look straight at the screen, sitting as you normally sit, with a relaxed face.
- **While the app is closed**, every key shows as not active and a press shows Stream Deck's warning triangle.
- Every key works inside Stream Deck **Multi Actions**, so you can, for example, sit down and stop hand tracking with one press.

## How it works

The plugin is a small bridge between two WebSocket connections on the local machine:

```mermaid
sequenceDiagram
    autonumber
    participant SD as Stream Deck software
    participant P as Plugin (plugin.js)
    participant App as VMagic All Body<br/>ws://127.0.0.1:39590

    SD->>P: loads plugin.html, calls connectElgatoStreamDeckSocket(port, uuid, registerEvent)
    P->>SD: register
    P->>App: connect (retried every 2 s while the app is closed)
    App-->>P: {"event":"state", "bodyMode":"fullBody", "handTracking":true, ...}
    SD->>P: willAppear (a key is on screen)
    P->>SD: setState (key image from the app's state)

    Note over SD,App: You press "Sit"
    SD->>P: keyUp
    P->>App: {"command":"setBodyMode","value":"seated"}
    App-->>P: {"event":"state", "bodyMode":"seated", ...}
    P->>SD: setState on every visible key

    Note over SD,App: The app closes
    App--xP: connection closed
    P->>SD: setState 0 on every key, then reconnect attempts every 2 s
```

**The app is the source of truth.** A key never changes its own image when pressed. It sends a command and updates only when the app reports its new state. The app reports every change, whatever caused it: a Stream Deck key, the app's own buttons, Ctrl+B, Ctrl+H or another client. So the keys can't drift out of sync, and several Stream Decks or tools stay consistent. The toggle keys send `"toggle"` and let the app decide from its own state, rather than working out the new value in the plugin.

**On the app's side**, `RemoteControl` (`native/src/app/RemoteControl.{h,cpp}`) runs the WebSocket server. `MainWindow` connects it like this:

| RemoteControl signal | MainWindow slot |
|---|---|
| `bodyModeRequested` | `setBodyMode` |
| `handTrackingRequested` | `setSeatedHands` |
| `calibrateRequested` | `calibrate` |

Whenever the body mode, hand tracking or camera state changes, `MainWindow::publishRemoteState()` passes the new state to `RemoteControl::setState()`. That sends it to every connected client, but only when something actually changed.

**Security:**
- The server listens on `127.0.0.1` only, so other machines on the network can't reach it.
- Browser connections from websites are refused by checking the WebSocket `Origin` header. A web page open in your browser can't drive the app. Native clients (no origin), local files and `localhost` pages are allowed.
- Messages over 4 KB are refused, and at most 8 clients can connect at once.
- If port 39590 is taken, the app retries for a few seconds (covering a restart after a language change), then logs a warning. The app itself keeps working without Stream Deck control.

### Protocol

Any local tool can use the same channel: a script, a macro pad, Touch Portal, a bot. The messages are JSON text frames.

**Commands (client → app):**

```jsonc
{"command": "setBodyMode", "value": "fullBody" | "seated" | "toggle"}
{"command": "setHandTracking", "value": true | false | "toggle"}   // Seated mode's hand tracking
{"command": "calibrate"}
{"command": "getState"}                                            // asks for a state message now
```

**State (app → client),** sent when a client connects and whenever the state changes:

```json
{"event": "state", "app": "VMagicAllBody", "protocol": 1, "bodyMode": "seated", "handTracking": true, "camera": "running"}
```

`camera` is `"running"`, `"starting"` or `"stopped"`. `protocol` is bumped only on incompatible changes.

**Errors (app → client)**, for unknown commands or bad values:

```json
{"event": "error", "message": "setBodyMode needs \"fullBody\", \"seated\" or \"toggle\""}
```

For example, toggling Seated mode from Node.js 22 or newer, which has a built-in WebSocket client, takes three lines:

```js
const ws = new WebSocket('ws://127.0.0.1:39590');
ws.onmessage = (e) => console.log(e.data);
ws.onopen = () => ws.send(JSON.stringify({ command: 'setBodyMode', value: 'toggle' }));
```

## Files

```
native/streamdeck/
├── README.md                              This guide (not shipped inside the plugin)
└── com.vmagicallbody.control.sdPlugin/    The plugin, exactly as Stream Deck loads it
    ├── manifest.json                      Plugin metadata and the seven actions, their states and images
    ├── plugin.html                        Invisible page Stream Deck loads; it only includes plugin.js
    ├── plugin.js                          All the logic: the two connections, key states and commands
    └── imgs/
        ├── plugin.png, category.png       Icons for the plugin list and the action category
        ├── actions/                       Icons in Stream Deck's action list (one per action)
        └── keys/                          Key images: <name>.png (off) and <name>_on.png (lit),
                                           toggle_*.png for the toggles; each with an @2x version
```

The plugin is plain HTML and JavaScript. It has **no build step and no dependencies**: Stream Deck runs the files as they are.

| Related file | Role |
|---|---|
| `native/src/app/RemoteControl.h` / `.cpp` | The app's WebSocket server and the protocol definition |
| `native/src/app/MainWindow.cpp` | Starts the server, connects its requests, and publishes state (`publishRemoteState`) |
| `native/tools/make_streamdeck_icons.py` | Draws every image in `imgs/`, at 1x (72 px keys) and @2x (144 px) |
| `native/tools/package.ps1` | Zips the plugin folder into `VMagicAllBody.streamDeckPlugin` |
| `native/tests/check_remote_control.mjs` | Tests the app's control channel |
| `native/tests/check_streamdeck_plugin.mjs` | Tests `plugin.js` against a fake Stream Deck and the real app |

### Packaging

`native\tools\package.ps1` zips the `com.vmagicallbody.control.sdPlugin` folder, including the folder itself, into `dist\VMagicAllBody\StreamDeck\VMagicAllBody.streamDeckPlugin`. A `.streamDeckPlugin` file is just that zip, and double-clicking it hands it to the Stream Deck software to install.

## Developing the plugin

1. **Install the source folder directly.** Quit the Stream Deck software, then link the folder into Stream Deck's plugin directory (run from the repository root; a junction needs no administrator rights):
   ```powershell
   New-Item -ItemType Junction -Path "$env:APPDATA\Elgato\StreamDeck\Plugins\com.vmagicallbody.control.sdPlugin" -Target "$PWD\native\streamdeck\com.vmagicallbody.control.sdPlugin"
   ```
   If you installed the packaged plugin before, uninstall it in Stream Deck first, since both use the same folder name.
2. **Reload after a change.** Stream Deck reads the plugin when it starts, so quit and restart the Stream Deck software after editing `plugin.js` or `manifest.json`.
3. **Debug it.** Stream Deck can expose plugin pages to Chrome's DevTools. Set the DWORD `html_remote_debugging_enabled` to `1` under `HKEY_CURRENT_USER\Software\Elgato Systems GmbH\StreamDeck`, restart Stream Deck, and open `http://localhost:23654/` in Chrome. Check this against Elgato's SDK documentation for your Stream Deck version.
4. **Change the images.** Edit `native/tools/make_streamdeck_icons.py` and run it (it needs Pillow):
   ```powershell
   native\tools\.venv\Scripts\python -I native\tools\make_streamdeck_icons.py
   ```

## Adding a new key

For example, a key that starts and stops the camera:

1. **App side, if it needs a new command.** In `RemoteControl`:
   - Add a signal.
   - Handle the command in `onMessage()`.
   - Document it in the protocol comment in `RemoteControl.h`.
   - If clients must see new state, add it to `State` and `stateMessage()`.

   Then connect the signal in `MainWindow` and include the new state in `publishRemoteState()`. Bump `kProtocolVersion` only for changes that break existing clients.
2. **manifest.json:** add an action with the UUID `com.vmagicallbody.control.<name>`, its `Icon`, its `States` images, and `"DisableAutomaticStates": true` if it has two states.
3. **plugin.js:** add `<name>` to `commandFor()` and, for a key with states, to `stateFor()`.
4. **Images:** add the key to `make_streamdeck_icons.py` and regenerate.
5. **Tests:** extend `check_remote_control.mjs` and `check_streamdeck_plugin.mjs`, run both, then rebuild the package.

## Testing

Both scripts need Node.js 22 or newer, which has a built-in WebSocket client. Run them from `native\`. Both leave the app's settings as they found them.

```powershell
node tests\check_remote_control.mjs
```
With the app running, this checks the control channel: every command, state messages to every client, error replies, and refusing website origins.

```powershell
node tests\check_streamdeck_plugin.mjs
```
This runs the real `plugin.js` in Node, against a fake Stream Deck and the running app. It checks registration, the key images following the app's state, and presses changing the app (including Calibrate's tick).

```powershell
node tests\check_streamdeck_plugin.mjs offline
```
With the app closed, this checks that the keys show as not active and that presses show the alert.

`native\tests\check_package.ps1` also checks that the packaged app answers on the control channel and that the `.streamDeckPlugin` file is valid.

## Troubleshooting

| Symptom | Cause and fix |
|---|---|
| Every key shows as off and presses show ⚠ | The app isn't running, or its control channel didn't start. Start the app and the keys update within 2 s. If they still don't, check the app's log for *"Stream Deck control is off: cannot listen on 127.0.0.1:39590"*: another program is using that port. |
| The **VMagic All Body** category is missing | The plugin isn't installed. Double-click the `.streamDeckPlugin` file again and check that Stream Deck is 5.0 or newer. |
| Keys show an old state after editing the plugin | Stream Deck reads the plugin only when it starts. Quit and restart the Stream Deck software. |
| Stopping hand tracking seems to do nothing | It only affects Seated mode. In Full body mode the change is saved for the next time you sit. |
| Your own tool is refused when connecting | Connections from web pages on other sites are blocked on purpose. Connect from a native script, a local file or a `localhost` page instead. |
