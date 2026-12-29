# Changelog

What is new in each version of [VMagic All Body](README.md), the full-body webcam tracking app for VTubers, newest first.

## 0.4.0 (29 December 2026)

### New
- **AI control:** an extension in the store that lets Claude, Codex and other AI assistants use the app for you, over the Model Context Protocol (MCP). It generates a key and shows how to set up Claude Code (with or without its command line), Claude Desktop and Codex. It never shows them your camera image. Beside an MCP server for OBS, one assistant can [run your avatar and OBS together](README.md#ai-control-with-obs).
- **For extension authors:** the permission `app.manage`, with which an extension can use every control of the app, and `guide`, a window with instructions and a hidden key. Extensions that use them need `minAppVersion` 0.4.0.

## 0.3.0 (28 December 2026)

The first version with a public download.

### New
- **Extensions can move the avatar.** Their movements blend with your tracking and fade out when they stop. Where two extensions move the same part, you choose which one wins.
- **Store with four themes:** Frutiger Aero, Handwritten, Windows 11 and OpenDyslexic, each in light and dark. They come with the app, so nothing is downloaded.
- **Simplified Chinese** (简体中文), the sixth language. The language is now chosen with a button at the top of the window.
- **For extension authors:** a guide, the protocol reference, two examples and a packing tool, in `native/extensions/`. Extensions can also read where the user's head is, and shift the seated avatar's body. `--check-extension` checks a package without installing it.
- **New app icon.**

### Improved
- **Much less processor use while tracking:** on the test PC, with a 60 fps picture source, about 3% instead of 30%.

### Good to know
- Extensions made for 0.3.0 that move the avatar, and theme packages, do not work in 0.2.0.
- The extension protocol is still a preview and may change.

## 0.2.0 (December 2026, not published)

- **Extensions:** separate programs that read the live pose and use the app's controls, installed from one file after you approve what they may do.
- **Appearance window:** light, dark or high contrast, any installed font, and text up to 200%.
- **Accessibility:** full keyboard access, and names and announcements for screen readers.
- **Better eye tracking,** and steadier tracking overall.
- **Installer** that needs no administrator and updates an older copy, plus a log and crash reports that stay on your PC.
- Opening the app a second time brings the running window forward.

## 0.1.0 (December 2026, not published)

- Full-body and seated tracking from one webcam, with hands, fingers, face and eye gaze, on the graphics card or the processor.
- VRM 0.x and 1.0 avatars, with hair and clothes that move.
- Lip sync from the camera or the microphone, and idle movements.
- Transparent pop-out avatar for OBS, VMC output, and a Stream Deck plugin.
- English, Português (Brasil), Español, Français and 日本語.
