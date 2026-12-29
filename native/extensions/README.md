# Making extensions for VMagic All Body

There are two kinds of extension for [VMagic All Body](../../README.md), the webcam motion capture app for VRM avatars:

- **A program** that reads the avatar's pose, moves the avatar, or uses the app's controls. It can be written in any language that can open a WebSocket. This page is about programs.
- **A set of themes** that change how the app looks. They need no program. See [Making themes](THEMES.md).

**On this page:** [Try an example](#try-an-example) · [Make your own](#make-your-own) · [Pack it](#pack-it) · [Good to know](#good-to-know) · [License](#license)

**What is in this folder:**
- **[PROTOCOL.md](PROTOCOL.md):** every message, bone name and limit.
- **[examples/](examples/):** two small extensions in Python to start from.
- **[python/vmab.py](python/vmab.py):** connects a Python program to the app. It needs only Python 3.9 or newer.
- **[manifest.schema.json](manifest.schema.json):** checks your `manifest.json` while you type, in editors such as VS Code.
- **[pack_extension.ps1](pack_extension.ps1):** makes the file that users install.

> **Preview:** extensions first shipped in version 0.3.0 of the app. The protocol is still a preview, so a later version may change it.

## Try an example

1. In the app, open **Extensions**, turn on **Developer tools**, choose **Load folder…** and pick `examples/wave`.
2. Agree, then press **Copy connection details** on its card.
3. Paste that into a PowerShell window, then start the program there, from this folder: `python examples/wave/wave.py`
4. Press **Wave now** on the card.

You can change the program and start it again as often as you like. The details are valid until the app closes, and so is the loaded folder.

| Example | Shows |
|---|---|
| **Wave** | Moving the avatar and its expression, settings, and a button |
| **Pose recorder** | Reading the pose, and saving files. It writes a CSV file with a row for each pose |

**[Body Sway](body-sway/)** is a complete extension rather than an example: in Seated mode the body follows the head, like a 2D VTuber model. It reads `headOffset` and sets `offset`. It is written in C#, and `body-sway/build.ps1` makes its package with nothing but what Windows comes with.

**[AI control](mcp-server/)** is the MCP server in the app's store, which lets Claude, Codex and other AI assistants use the app. It shows how to manage the whole app with `app.manage`, and how to answer a button with a `guide`.

## Make your own

1. **Copy an example** into a folder of your own, with `vmab.py` beside its script.
2. **Edit `manifest.json`.** At least the `id`, `name`, `author`, `description`, `permissions` and `run.program`. If you use the schema, correct the path in `$schema`.
3. **Load the folder** in the app and run your program as above.
4. **[Pack it](#pack-it)** when it works, to share it.

### The manifest

| Field | What it is |
|---|---|
| `manifest`, `api` | Both 1 |
| `id` | Unique, such as `com.example.wave`: lower-case letters, digits and `-`, with at least one dot. An update must keep it |
| `name`, `description`, and each `label` | One text, or one per language: `{ "en": "Hand", "es": "Mano" }`. `en` is required |
| `version`, `minAppVersion` | Three numbers, such as `1.0.0` |
| `author`, `homepage`, `icon` | The icon is a square PNG in the package. The last two are optional |
| `run` | `program`, an `.exe` in the package, and optionally its `arguments` |
| `themes` | Instead of `run`, `permissions` and `settings`: the theme files of a [theme package](THEMES.md) |
| `permissions` | Only what you need, as the user is asked to agree: `pose.read`, `pose.write`, `app.control`, and `app.manage` for the whole app (needs `minAppVersion` 0.4.0) |
| `settings` | Shown on your card, up to 40. The app remembers them |

| Setting `type` | Also needs |
|---|---|
| `toggle` | `default`: true or false |
| `choice` | `options`, each with `value` and `label`, and `default` |
| `number` | `min`, `max`, `step` and `default` |
| `text` | `default`. Not for passwords: settings are not secret |
| `action` | Nothing. A button; you get an `action` message |

## Pack it

```powershell
powershell -ExecutionPolicy Bypass -File pack_extension.ps1 <your folder>
```

This makes `<id>-<version>.vmabext`, with everything in the folder except Python sources and hidden files.

- **From Python:** if the program is missing but a script of the same name is there (`wave.py` for `wave.exe`), the script turns it into a program first. That needs [PyInstaller](https://pyinstaller.org): `python -m pip install pyinstaller`
- **Checked by the app:** the package is accepted only if the app would install it. The script looks for the app in this repository's build folders and where the installer puts it; otherwise add `-App <VMagicAllBody.exe>`. You can check any package with `VMagicAllBody.exe --check-extension <file>`.

## Good to know

- **Output goes to a log.** Whatever your program prints is in **Open log** on its card. The program's window is hidden.
- **Exit when asked.** After `shutdown` you have 2 seconds.
- **If your program exits by itself,** the app starts it again after 1, 5 and 15 seconds, then marks it *Stopped working*.
- **Your own files** belong in the `VMAB_EXTENSION_DATA` folder. The program's folder is replaced by every update.
- **Antivirus programs** sometimes flag programs made with PyInstaller. Making a folder, as the script does, helps more than a single file.
- **Extensions are not sandboxed.** Permissions limit what the app hands over, not what your program can do on the PC. Don't promise users otherwise.

## License

Everything in this folder is under the [MIT license](LICENSE): use, change and sell what you make from it, open source or not. Include the license text with your extension if it contains code from here, such as `vmab.py` or a part of an example.

The rest of VMagic All Body is not under this license.
