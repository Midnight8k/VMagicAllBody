# AI control: the MCP server of VMagic All Body

Lets Claude, Codex and other AI assistants use [VMagic All Body](../../../README.md) for you, over the [Model Context Protocol](https://modelcontextprotocol.io) (MCP), a common way for AI assistants to use other programs. You can then ask for things like "make my avatar wave", "why is my left hand not tracked?" or "set everything up for sitting at my desk".

**It works beside an MCP server for OBS,** so one assistant can run your avatar and your scenes together. See [Together with OBS](#together-with-obs).

It is an extension in the app's store. Nothing is running or listening until you install it.

- [Set it up](#set-it-up)
- [What an assistant can do](#what-an-assistant-can-do) and [what it can't do](#what-it-cant-do)
- [Together with OBS](#together-with-obs)
- [Safety](#safety)
- [If it doesn't connect](#if-it-doesnt-connect)
- [How it works](#how-it-works), for developers

## Set it up

1. In the app, open **Store**, install **AI control** and agree to what it asks for.
2. Open **Extensions → Details** on its card and press **Generate key**.
3. A window opens with the instructions for your assistant. Follow them. Each **Copy** button fills in your key.
4. Start a new session in the assistant, and ask it for something.

**Show setup instructions** opens that window again. **Generate key** makes a new key, and the old one stops working at once.

This is how each assistant connects. The window has the exact steps:

| Assistant | How it connects |
|---|---|
| Claude Code, and the Code tab of the Claude app | HTTP, added with `claude mcp add` or, without that command, in `%USERPROFILE%\.claude.json` |
| Codex: command line, editor extension and app | HTTP, in `%USERPROFILE%\.codex\config.toml` |
| Claude Desktop | Starts `vmab_mcp.exe --stdio`, which passes everything on to the running extension |


## What an assistant can do

| Tool | What it does |
|---|---|
| `get_status` | Camera, tracked parts, avatar, windows, microphone, VMC output, and problems the app shows |
| `get_settings`, `change_settings` | Every setting of the app |
| `set_camera`, `calibrate` | Start or stop the camera, and calibrate |
| `open_avatar` | Open a `.vrm` file |
| `set_avatar_window`, `set_view` | Pop the avatar out, arrange its window, and choose the view |
| `take_picture` | A picture of the avatar or the tracking skeleton |
| `get_pose`, `set_pose`, `play_animation`, `release_pose` | Read the pose, and move the avatar for a while |
| `get_extensions`, `change_extension` | Your other extensions: on or off, settings, buttons, order |
| `show_window` | Open a window of the app for you, such as the store |
| `reset` | The view, the appearance, or your personal vowels |

## Together with OBS

An assistant can use several MCP servers at once. Add one for OBS beside this one, and a single request can cover both apps: "pop out my avatar, switch to my Just Chatting scene and start recording".

- **This server** handles the avatar's side: `set_avatar_window` pops the avatar out and gives it a size, which is also the resolution that OBS captures. `play_animation` moves it, and `take_picture` checks how it looks.
- **The OBS server** handles scenes, sources, recording and streaming. It is a separate project, which connects to the WebSocket server that is part of OBS 28 and later.

[The main README](../../../README.md#ai-control-with-obs) has the steps, examples of OBS servers, and what to look out for.

## What it can't do

- **Control OBS.** That takes an MCP server for OBS.
- **See you.** Pictures show only the avatar or the skeleton, never the camera image. An OBS server may show the assistant your scenes, camera included.
- **Install or allow extensions.** The app still asks you.
- **Change itself,** or make its own key.
- **Open files from the network.** Only paths on this PC are accepted.

## Safety

- **Only this PC:** it listens on `127.0.0.1`, port 39591. You can choose another port on its card.
- **Only with the key,** which is 256 random bits. It is stored in the extension's data folder, encrypted for your Windows account. The assistants keep it as plain text in their own settings files.
- **No web pages:** a request that comes from a browser page is refused, even with the key.
- **The key stays hidden** in the instructions until you turn on **Show the key**, in case the window is on your stream.
- **An assistant can start your camera or microphone** when it uses those tools. Decide in the assistant which tools it may use without asking you.

## If it doesn't connect

- **Is the app running,** with **AI control** switched on under **Extensions**? Both are needed.
- **Did you generate a new key?** The old one stopped working. Follow the instructions again with the new one.
- **Did you change the port?** The assistant needs the new address. **Show setup instructions** has it.
- **Did you only just add it?** Start a new session in the assistant.

## How it works

`vmab_mcp.exe` talks to the app over the [extension protocol](../PROTOCOL.md), with the permission `app.manage`, and to assistants over MCP. It is written in C# for the compiler and .NET Framework that come with Windows, so it needs nothing else.

| File | What is in it |
|---|---|
| `src/Program.cs` | The extension: key, port and buttons; and `--stdio` |
| `src/Tools.cs`, `src/Mover.cs` | The tools, and holding a pose or playing an animation |
| `src/Mcp.cs` | MCP: version 2026-07-28, and 2024-11-05 to 2025-11-25 for clients that begin with `initialize` |
| `src/HttpServer.cs`, `src/AppChannel.cs` | HTTP on `127.0.0.1`, and the channel to the app |
| `src/tools.json` | What the assistant is told about each tool |
| `src/texts.json`, `src/Texts.cs` | The instructions for the user, in six languages |

The app's build makes the package for the store. `build.ps1` makes it on its own. `native/tests/unit/tst_mcp_server.cpp` tests the finished package.

[MIT license](../LICENSE)
