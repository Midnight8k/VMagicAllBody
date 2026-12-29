# VMagic All Body extension protocol, version 1

How an extension talks to VMagic All Body. The [guide](README.md) explains how to make one; this is the reference.

> **Rotations are not the ones from VMC or Unity.** The app uses its own axes: +X is the avatar's **left**, +Y up, +Z toward the camera, right-handed. A rotation `[x, y, z, w]` from Unity or VMC code becomes `[x, -y, -z, w]` here.

- [Connecting](#connecting)
- [From the extension to the app](#from-the-extension-to-the-app)
- [From the app to the extension](#from-the-app-to-the-extension)
- [Moving the avatar](#moving-the-avatar)
- [Managing the app](#managing-the-app)
- [Showing instructions](#showing-instructions)
- [Conventions](#conventions)
- [Limits](#limits) and [errors](#errors)

## Connecting

The app is a WebSocket server on `127.0.0.1`. It gives each extension what it needs in environment variables:

| Variable | Value |
|---|---|
| `VMAB_EXTENSION_URL` | Where to connect, such as `ws://127.0.0.1:51234`. The port changes |
| `VMAB_EXTENSION_TOKEN` | Proves who you are. New at every start |
| `VMAB_EXTENSION_DATA` | A folder for your own files. It may not exist yet. It survives updates |
| `VMAB_LANGUAGE` | The app's language: `en`, `pt_BR`, `es`, `fr`, `ja` or `zh_CN` |

Every message is one JSON object, sent as text, with a `type`. The first one must be `hello`, within 5 seconds of connecting:

```json
{ "type": "hello", "api": 1, "token": "…" }
```

The app answers with everything you need to start:

```json
{ "type": "welcome", "api": 1, "app": "0.3.0", "extension": "com.example.wave",
  "permissions": ["pose.write"], "language": "en",
  "settings": { "hand": "right", "speed": 1 },
  "bones": ["Hips", "Spine", "…"], "expressions": ["blinkLeft", "…"],
  "state": { "bodyMode": "seated", "handTracking": true, "camera": "running" } }
```

- **`permissions`** are those the user approved, which may be fewer than your manifest asks for.
- **No `Origin` header:** the app refuses any connection that has one, as every web page does.
- **Answer pings.** Any WebSocket library does it for you, as long as your program keeps reading. The app ends a program it started that doesn't answer for 15 seconds.
- **Ignore what you don't know.** Newer versions of the app may add fields and message types.

## From the extension to the app

Any message may carry an `id`. The app then answers with `{ "type": "ok", "id": … }`, or with an [error](#errors) that has the same `id`. Without an `id` only errors are answered.

| `type` | Fields | Permission |
|---|---|---|
| `setPose` | `bones`, optionally `offset`, and [how to blend](#moving-the-avatar) | `pose.write` |
| `setExpressions` | `values`, and [how to blend](#moving-the-avatar) | `pose.write` |
| `release` | none. Lets go of everything you set | `pose.write` |
| `subscribe` | `rate`: poses per second, 1 to 60, or 0 to stop. `stage`: `tracked` (default) or `final` | `pose.read` |
| `command` | `name` and `value`, see below | `app.control` |
| `request` | `name` and `arguments`, see [Managing the app](#managing-the-app). Needs an `id` | `app.manage` |
| `status` | `level`: `ok`, `warning` or `error`. `text`: one line of up to 120 characters for the Extensions page | none |
| `guide` | [Instructions](#showing-instructions) to show the user | none |

| Command `name` | `value` |
|---|---|
| `setBodyMode` | `"fullBody"`, `"seated"` or `"toggle"` |
| `setHandTracking` | `true`, `false` or `"toggle"` |
| `calibrate` | none |

## From the app to the extension

| `type` | When | Fields |
|---|---|---|
| `pose` | At the rate you subscribed to | see below |
| `settings` | The user changed a setting | `settings`: all of them, not only the changed one |
| `action` | The user pressed one of your buttons | `key`: which one |
| `state` | Body mode, hand tracking or the camera changed | `state`, as in `welcome` |
| `shutdown` | You were switched off, or the app is closing | none. Save and exit: after 2 seconds the program is ended |
| `ok`, `error` | Answers | `id`, and for errors `code` and `message` |
| `result` | The answer to a `request` | `id` and `result`, an object |

```json
{ "type": "pose", "stage": "tracked", "time": 1234.567,
  "tracking": { "Head": true, "LeftArm": false, "…": true },
  "hips": [0, 0.92, 0], "headOffset": [0.04, -0.01, 0.02],
  "bones": { "Hips": [0, 0, 0, 1], "Head": [0.01, 0.12, 0, 0.9927], "…": [0, 0, 0, 1] },
  "expressions": { "blinkLeft": 0.1, "happy": 0.6, "…": 0 } }
```

- **`stage`:** `tracked` is the pose before any extension changed it, and `final` is what the avatar shows. If you also move the avatar, use `tracked`, or you will react to yourself.
- **`time`** is in seconds, from an unspecified start. Use differences.
- **`headOffset`** is how far your user's head has moved from its resting place, in metres: where it is, not how it is turned. The resting place is measured in the first second and by `calibrate`. It is `null` without a face. The avatar itself ignores it in Seated mode, apart from leaning.
- **`tracking`** says which parts the camera sees: `Torso`, `Head`, `LeftArm`, `RightArm`, `LeftHand`, `RightHand`, `LeftFingers`, `RightFingers`, `LeftLeg` and `RightLeg`. The others rest.
- **Poses are skipped** while your program is too slow to read them.

## Moving the avatar

```json
{ "type": "setPose", "bones": { "RightUpperArm": [0, 0, 0.1736, 0.9848] },
  "mode": "replace", "weight": 0.8, "holdMs": 500 }
{ "type": "setExpressions", "values": { "happy": 0.8 }, "mode": "add" }
```

| Field | Meaning | Default |
|---|---|---|
| `offset` | `setPose` only: moves the whole body by `[x, y, z]` metres, up to 0.2 each way. It is always added, whatever the `mode` | none |
| `mode` | `replace` moves from the tracked value to yours. `add` puts yours on top: a rotation about the bone's own axes, or an amount added to the expression | `replace` |
| `weight` | How much of it, from 0 to 1 | 1 |
| `holdMs` | How long it lasts without a new message, from 50 to 5000 | 500 |

- **Each message replaces your last one of the same type.** Bones you leave out go back to tracking. `setPose` and `setExpressions` don't affect each other.
- **Nothing sticks.** When the hold runs out, you send `release`, or your program ends in any way, your changes fade out within 250 ms.
- **The app smooths for you.** New bones fade in over 100 ms, and rotations, expressions and weights ease toward your newest message. 30 messages a second look as smooth as 60, and a still pose needs only one message before each hold runs out.
- **When two extensions move the same thing,** the one higher in the user's list wins.
- **It is seen everywhere:** in the app, in the pop-out avatar and by programs that receive VMC.
- **A mistake refuses the whole message:** an unknown name, a rotation that isn't four numbers or is all zeros, or a `weight` or `holdMs` out of range. Rotations of another length than 1 are normalised, and expressions beyond their range are limited to it.
- **`offset` works in Seated mode only,** because standing feet would slide. The app's own view stays where it is, so the movement shows.
- **`Hips` can't be turned,** for the same reason. Turn `Spine` and the legs instead.

## Managing the app

Since version 0.4.0. With the permission `app.manage`, an extension can do almost everything that the user can do in the app's window:

```json
{ "type": "request", "id": 1, "name": "setSettings", "arguments": { "values": { "tracking.smoothing": 60 } } }
{ "type": "result", "id": 1, "result": { "values": { "tracking.smoothing": 60 } } }
```

| `name` | `arguments` | `result` |
|---|---|---|
| `getStatus` | none | What the app is doing: `app`, `camera`, `tracking`, `avatar`, `avatarWindow`, `view`, `microphone`, `vmc` and `problems` |
| `getSettings` | none | `settings`: a list with the `key`, `type`, `value`, `label` and `help` of each, what it accepts (`min` and `max`, or `options`), and whether it is `enabled` now |
| `setSettings` | `values`: new values by key | `values`, as they are now. If one is wrong, nothing is changed |
| `setCamera` | `on` | The status. The camera takes a moment to start |
| `calibrate` | none | `face`: whether a face was seen |
| `openAvatar` | `path` of a `.vrm` file | `avatar`, as in the status |
| `setAvatarWindow` | Any of `show`, `x`, `y`, `width` and `height` | `avatarWindow`, as in the status |
| `setView` | Any of `turn` and `tilt` (degrees), `zoom` (per cent) and `height` (metres) | The view |
| `getPicture` | `size` of the longer side, 64 to 2048, 768 by default | `png` in Base64, `width` and `height` |
| `getExtensions` | none | `extensions`: a list |
| `setExtension` | `id`, and any of `on`, `settings`, `press` (the key of a button) and `move` (`up` or `down`) | As `getExtensions` |
| `showWindow` | `name`: `main`, `appearance`, `store`, `vowelCalibration`, or `installExtension` with the `path` of a package | Nothing. It is answered before the window opens |
| `reset` | `what`: `view`, `appearance` or `vowels` | Nothing |

- **Ask `getSettings` for the keys.** There may be more in a later version, and devices differ from PC to PC.
- **The user still decides** about installing and allowing extensions. An extension can't change itself either.
- **Pictures show the avatar** or the tracking skeleton, never the camera image.
- **Paths** must be full ones on this PC, such as `C:/folder/avatar.vrm`. Network paths are refused.

## Showing instructions

Since version 0.4.0. After the user presses one of your buttons, you have 30 seconds to answer with instructions that the app shows in a window:

```json
{ "type": "guide", "title": "Connect it", "intro": "Do this once.", "secret": "key-1234567",
  "pages": [ { "title": "Windows", "steps": [
    { "text": "Run this command.", "code": "connect --key key-1234567" },
    { "text": "Start the program again." } ] } ] }
```

- **`pages`** become tabs, 1 to 8 of them with 1 to 20 `steps` each. A step has a `text` of up to 1000 characters, and may have a `code` of up to 4000 with a **Copy** button.
- **`secret`,** 8 to 500 characters, is hidden wherever it appears in a `code` until the user wants to see it, as the window may be on a stream. **Copy** always copies the real one.
- **Everything is shown as plain text.** `intro` and `secret` are optional.

## Conventions

| What | Convention |
|---|---|
| Axes | +X is the avatar's left, +Y up, +Z toward the camera. A positive angle turns counter-clockwise when the axis points at you |
| Rotations | `[x, y, z, w]`, relative to the parent bone |
| Zero rotation | `[0, 0, 0, 1]` everywhere is a T-pose: arms straight out, palms down. All bones then have the same axes as the avatar |
| Other side | The mirrored movement of `[x, y, z, w]` is `[x, -y, -z, w]` on the other side's bone |
| Positions | Metres. `hips` is the hips' position above the floor |
| Expressions | 0 to 1, but `lookYaw` (+ is the avatar's left) and `lookPitch` (+ is up) are degrees, up to 45 either way |

**Try it:** for the right arm, which points toward −X, a positive turn about Z lowers it and a negative one raises it. For the left arm it is the other way round.

**Bones** (the names VMC uses; `welcome` lists them too):

`Hips`, `Spine`, `Chest`, `UpperChest`, `Neck` and `Head`; then for each side, starting with `Left` or `Right`:
- `Shoulder`, `UpperArm`, `LowerArm` and `Hand`;
- `UpperLeg`, `LowerLeg`, `Foot` and `Toes`;
- three per finger, from the palm outward: `ThumbProximal`, `ThumbIntermediate` and `ThumbDistal`, and the same for `Index`, `Middle`, `Ring` and `Little`.

**Expressions:** `blinkLeft`, `blinkRight`, the mouth shapes `aa`, `ih`, `ou`, `ee` and `oh`, `happy`, `sad`, `browUpLeft`, `browUpRight`, `browDownLeft`, `browDownRight`, `lookYaw` and `lookPitch`. An avatar shows those it was made with.

## Limits

| Limit | Value | Beyond it |
|---|---|---|
| Size of a message | 64 KB | The connection is closed |
| Messages per second | 120 | The rest are dropped, with one `rate_limited` error |
| Connections per token | 1 | The second is refused |
| Extensions running at once | 16 | The others stay off |
| Requests waiting for an answer | 16 | The next one is refused with `rate_limited` |

## Errors

```json
{ "type": "error", "id": 7, "code": "bad_value", "message": "there is no bone \"Tail\"" }
```

`message` is for you to read and may change. `code` is fixed:

| `code` | Meaning |
|---|---|
| `bad_message` | Not a JSON object, or `hello` was sent twice |
| `hello_required` | Something came before `hello`, or nothing came in time |
| `unsupported_api` | The app doesn't speak this `api` version |
| `bad_token` | The token is wrong, or no longer valid |
| `already_connected` | This token is in use |
| `permission_denied` | The user didn't allow this |
| `unknown_type` | No such message type |
| `bad_value` | A field is missing or wrong. Nothing was changed |
| `rate_limited` | Too many messages or requests |
| `failed` | A `request` was understood, but could not be done. `message` says why |
| `not_asked` | A `guide` came without the user having pressed a button |
| `message_too_large` | The connection is closed |

## Versions

New fields and message types may appear within version 1. A change that would break existing extensions gets a new version, and the app will then keep supporting the one before.
