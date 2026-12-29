# VMagic All Body: user guide

How to use every part of the app. New here? Follow [Get started](#get-started), then come back for the rest when you need it.

To install the app, see [Download and install](../README.md#download-and-install). To build or change it, see the [developer guide](../native/README.md).

## Contents

**The basics**
- [Get started](#get-started)
- [The window](#the-window)
- [Full body and Seated](#full-body-and-seated)
- [Calibrate](#calibrate)

**Your avatar**
- [Face](#face): expressions, eyes, blinks and eyebrows
- [Lip sync from your voice](#lip-sync-from-your-voice)
- [Idle animation](#idle-animation)

**Streaming**
- [Pop out the avatar](#pop-out-the-avatar)
- [Capture it in OBS](#capture-it-in-obs)
- [Send the pose to another program (VMC)](#send-the-pose-to-another-program-vmc)
- [Stream Deck](#stream-deck)

**Extras**
- [Store and themes](#store-and-themes)
- [Extensions](#extensions)
- [AI control](#ai-control)

**Reference**
- [Appearance, language and accessibility](#appearance-language-and-accessibility)
- [Keyboard and mouse](#keyboard-and-mouse)
- [All settings](#all-settings)
- [Start-up options](#start-up-options)
- [Your files and privacy](#your-files-and-privacy)
- [Troubleshooting](#troubleshooting)

## Get started

1. **Open your avatar.** Choose **Open VRM…** on the **Avatar** page, or drop a `.vrm` file on the window. The app opens the same avatar next time.
2. **Choose a mode** at the top of the window. Use **Seated** at a desk, or **Full body** if the camera can see all of you.
3. **Press Start camera.**
4. **Calibrate.** Sit or stand as you normally do, look at the screen with a relaxed face, and press **Calibrate** on the **Tracking** page. Keep looking at the screen for a second.
5. **Optional: turn on lip sync** with **Move the mouth when I talk** on the **Voice** page.
6. **Show the avatar on stream:** [capture it in OBS](#capture-it-in-obs) or [send the pose to another program](#send-the-pose-to-another-program-vmc).

## The window

| Part | What is there |
|---|---|
| **Command bar** (top) | **Start camera**, **Full body / Seated**, **Stop hand tracking** (only in Seated mode), **Pop out avatar**, **Appearance**, **Store** and the language |
| **Avatar** (middle) | Your avatar. Drop a `.vrm` file here to open it |
| **Status** (bottom) | Each body part, with ● while it is tracked and ○ while it is not. Speed and errors are shown here too |
| **Settings** (right) | Six pages: **Avatar**, **Camera**, **Tracking**, **Voice**, **Output** and **Extensions** |

**Background…** on the **Avatar** page sets a solid colour behind the avatar, for example green to chroma-key the window in OBS.

## Full body and Seated

Switch at the top of the window, or press **Ctrl+B** in any of the app's windows. You can switch while the camera is running, and the app remembers your choice.

| | Full body | Seated |
|---|---|---|
| **Made for** | Standing back, with all of you in the picture | Sitting at a desk, with the camera seeing you from the chest up |
| **Tracks** | Everything the camera sees | Head, face, shoulders, arms, hands and fingers |
| **Legs and hips** | Follow yours | Stay on the chair |
| **Leaning** | Follows your body | Forward and back only, from how close your face is |

### More about Seated mode

- **Leaning:** come closer and the avatar leans forward; move back and it leans back. Turn this off with **Lean forward and back (seated)** on the **Tracking** page.
- **Shoulders:** a shrug raises both shoulders and a tilt raises one. Small movements are ignored, so that loose clothes don't make the shoulders wander.
- **Hands:** the app finds them as soon as they come into view.
- **Hands out of view:** when your arms leave the picture, the avatar rests its hands on its lap.

### Rest the hands on the lap

While you type or eat, press **Stop hand tracking** next to **Seated**, or **Ctrl+H**. The arms and hands rest on the avatar's lap and stay still. Your head, face, shoulders and lean are still tracked. Press it again to start.

This works in Seated mode, and the app remembers your choice.

## Calibrate

Calibrating tells the app what "normal" looks like for you. It measures:
- your relaxed face and eyebrow height
- how far your eyes open, and where they rest when you look at the screen
- your normal sitting distance and shoulder height

**How to do it:** sit or stand as you normally do, look straight at the screen with a relaxed face, and press **Calibrate** on the **Tracking** page. Keep looking at the screen for a second afterwards.

The app also measures these by itself in the first second of tracking. Calibrate again if you change your chair or camera, or if the avatar looks happy, sleepy or tilted while you are relaxed.

## Face

These settings are on the **Avatar** page. The avatar can only show what it was made with, and the page tells you whether yours has happy, sad and eyebrow shapes.

### Expressions

- **Happy:** smile.
- **Sad:** turn the corners of your mouth down. Raising your inner eyebrows makes it clearer.
- **Sensitivity** sets how big an expression has to be before it shows.
- **While you talk** with the microphone on, a smile has to be a little clearer, because speech moves the corners of the mouth too.
- **Closed eyes on VRoid avatars:** their happy face normally shuts the eyes. The app keeps them open until you close your own.

The mouth follows yours through the camera. To follow your words more closely, add [lip sync from your voice](#lip-sync-from-your-voice).

### Eyes

With **Follow my eyes** on, the avatar looks where you look. When your face isn't tracked, or with the switch off, the [idle animation](#idle-animation) moves the eyes.

A webcam judges eye direction only roughly. If the eyes wander a little, move closer to the camera, or turn the switch off.

### Blinks and glasses

Blinks are measured against your own eyes, so small eyes don't look half shut. You can wink too.

If you wear glasses, turn on **I wear glasses**. Blinks then need less eyelid movement, reflections matter less, and the gaze is steadier. Winks have to be clearer. After changing it, look at the screen for a second.

### Eyebrows

With **Track eyebrows** on, raise your eyebrows or frown and the avatar does the same. **Strength** sets how far they move.

| Avatar | Eyebrows |
|---|---|
| With Perfect Sync shapes | Each eyebrow moves on its own |
| From VRoid Studio | Both eyebrows move together |
| With neither | The eyebrows stay still |

## Lip sync from your voice

The camera moves the mouth on its own. Lip sync adds your voice, so that the mouth follows your words even when the camera can't see it clearly.

1. On the **Voice** page, turn on **Move the mouth when I talk**.
2. Choose your microphone.
3. Talk. The meter turns green and says **● Voice detected**.
4. Adjust **Sensitivity**: raise it if quiet speech is missed, lower it if background sound opens the mouth.

While you are silent, the camera moves the mouth as before. Steady noise such as fans, and clicks such as typing, don't open the mouth.

### Teach it your own vowels

**Calibrate vowels…** makes the mouth shapes match your voice. Say A, I, U, E and O in your normal voice, and hold each for about a second; the window moves on by itself. It tells you if two vowels sounded almost the same, so that you can try again.

The app saves the result. **Use default vowels** goes back to the built-in ones.

## Idle animation

Small movements keep the avatar alive when you sit still or leave the picture. They only fill in what tracking doesn't provide, so your own movements always win. Each one has a switch on the **Avatar** page:

| Switch | What it does | Usually |
|---|---|---|
| **Auto-blink when not tracked** | Blinks every 3 to 12 seconds while your face isn't seen | On |
| **Auto-blink while tracked too** | Adds automatic blinks to your own | Off |
| **Blink on head turns and speech** | Sometimes blinks when you turn your head or start talking, as people do | On |
| **Small eye movements** | The eyes glance around a little | On |
| **Eye contact with the viewer** | The eyes stay on the camera when the head turns | On |
| **Head drift when not tracked** | Moves the head gently while your face isn't seen | On |
| **Breathing** | Moves the chest and shoulders slightly, with a deeper breath now and then | On |

While **Follow my eyes** is tracking you, your own eye movements replace the automatic ones.

## Pop out the avatar

**Pop out avatar** moves the avatar into a window without borders or background, straight on your desktop. Clicks beside the avatar go through to whatever is behind it.

| To | Do this |
|---|---|
| Move the avatar | Drag it |
| Zoom | Scroll |
| Resize the window | **Ctrl+scroll** |
| Turn the avatar | **Shift+scroll** |
| Reset the view | Double-click |
| See more options | Right-click |
| Bring it back | **Esc** or **Alt+F4** |

The menu has **Always on top**, the background, Seated mode and hand tracking. The window remembers its position and size.

## Capture it in OBS

### With a transparent background

1. Press **Pop out avatar** in the app.
2. In OBS, choose **Sources → + → Window Capture**.
3. **Window:** choose `[VMagicAllBody.exe]: VMagic All Body avatar`.
4. **Capture Method:** choose **Windows 10 (1903 and up)**.
5. Turn off **Capture Cursor**.

> **The capture is black?** The capture method is probably *Automatic*. For this window, *Automatic* uses BitBlt, which can't see transparent windows. Choose **Windows 10 (1903 and up)** instead.

The size of the window is the resolution that OBS captures. Use **Ctrl+scroll** on the avatar to change it. OBS keeps capturing when other windows cover the avatar.

### With a chroma key

Use this if you need the BitBlt method, or if OBS shows black around the avatar. It works with every capture method.

1. Right-click the avatar and choose **Background → Solid colour (for OBS capture)**. It is green, unless you chose another colour with **Background…** on the **Avatar** page.
2. In OBS, right-click the source and choose **Filters → + → Chroma Key**. Set it to the same colour.

To go back, choose **Background → Transparent (desktop, click-through)**.

## Send the pose to another program (VMC)

VSeeFace, Warudo, VNyan and VMagicMirror can receive your movements over the **VMC Protocol**, a common way for avatar programs to share a pose.

1. In the other program, turn on its VMC receiver and note the port.
2. On the **Output** page, set the same **Port**. The usual one is 39539. Leave **Host** at `127.0.0.1` if both programs run on this PC.
3. Turn on **Send over VMC**.

> **Turn it on each time.** The app doesn't save the settings on the **Output** page.

**What is sent:** bones, blinks, mouth shapes, happy and sad, eye direction, and eyebrows for Perfect Sync avatars.

**Do the eyes close when you smile?** The other program uses the avatar's full happy face, which shuts the eyes on VRoid avatars. If that bothers you, turn off **Happy when you smile**.

## Stream Deck

The app comes with a Stream Deck plugin. Its keys work while OBS or a game has the focus.

**To install it,** double-click `StreamDeck\VMagicAllBody.streamDeckPlugin` in the app's folder. If you used the installer, that folder is `%LOCALAPPDATA%\Programs\VMagicAllBody`. Then drag the keys you want from the **VMagic All Body** category.

There are keys to stand, sit, start and stop hand tracking, and calibrate. They light up to show what is on. The [Stream Deck guide](../native/streamdeck/README.md) lists them all and helps with problems.

## Store and themes

**Store** in the command bar has extras that come with the app. Nothing is downloaded.

**To use a theme,** install the **Theme installer** in the store, then press **Use** on a theme. The whole app changes at once.

| Theme | What it looks like |
|---|---|
| **Frutiger Aero** | Glossy glass on a blue sky, with green hills and bubbles. At night in the dark version |
| **Handwritten** | Pen lines on ruled paper, or chalk on a blackboard |
| **Windows 11** | The buttons, colours and icons of Windows 11, in front of your blurred wallpaper |
| **OpenDyslexic** | The OpenDyslexic font on calm colours |

- **Every theme has a light and a dark version.**
- **Your own choices win** over a theme: a font you picked, your text size, and high contrast.
- **To go back,** choose **Standard** in the store or under **Appearance**.
- **To make your own,** see [Making themes](../native/extensions/THEMES.md). It takes no programming.

## Extensions

An extension is a separate program that works with the app. It can read your pose, move the avatar or use the app's controls, if you allow it.

> **Install only extensions you trust.** An extension is a program and can do anything on your PC that you can. The permissions limit what this app gives it, not what else it does.

| To | Do this |
|---|---|
| Install one | Drop the `.vmabext` file on the window, double-click it (if you used the installer), or choose **Install extension…** on the **Extensions** page. The app shows who made it and what it asks for, and installs nothing until you agree |
| Update one | Install the newer file. Your settings are kept, and new permissions are pointed out |
| Change its settings | **Details** on its card |
| Turn it off | The switch on its card |
| Remove it | **Details → Remove…** |

- **When an extension moves the avatar,** its movements blend with yours. When it stops, the avatar is back to following you within a quarter of a second.
- **When two extensions move the same part,** the one higher in the list wins. Change the order with **Details → Move up** and **Move down**.
- **When one keeps failing,** the app tries to start it three more times, then marks it **Stopped working**. **Details → Open log** may say why.
- **To make your own,** see [Making extensions](../native/extensions/README.md).

## AI control

**AI control** is an extension that lets Claude, Codex and other AI assistants use the app for you. They can change settings, start the camera, open avatars, move the avatar and look at pictures of it.

1. Install **AI control** from the **Store**.
2. Open **Extensions → Details** on its card and press **Generate key**.
3. A window shows how to connect your assistant. **Copy** fills in your key.

- **What stays private:** AI control never shows an assistant your camera image, and an assistant can't install or allow extensions.
- **To shut an assistant out,** press **Generate key** again. The old key stops working at once.
- **To use it with OBS,** see [AI control, with OBS](../README.md#ai-control-with-obs).
- **To learn more,** see [AI control](../native/extensions/mcp-server/README.md): everything an assistant can do, and how it is kept safe.

## Appearance, language and accessibility

### Appearance

**Appearance** in the command bar (**Ctrl+,**) opens a small window. Changes apply at once and are remembered. **Reset** goes back to the standard theme and your Windows settings.

| Choice | Options |
|---|---|
| **Theme** | The standard one, or one from the [store](#store-and-themes) |
| **Light or dark** | Follow Windows (the default), or always light or dark |
| **High contrast** | Black and white with strong outlines. If a Windows contrast theme is on, the app uses its colours instead |
| **Font** | Any font installed on your PC. The easiest to read come first |
| **Text size** | Follow Windows (the default), or 100% to 200% |

### Language

Choose it with the globe button at the top: English, Português (Brasil), Español, Français, 日本語 or 简体中文. The app offers to restart, because the change needs it.

**Use Windows setting** (the default) picks the first of your Windows languages that the app has, or else English. Window titles stay in English in every language, because OBS finds windows by their title.

### Accessibility

- **Keyboard:** everything can be reached with **Tab**. A tooltip appears when you stop on a control.
- **Screen readers:** every control has a name. Errors, messages, and the camera starting or stopping are announced.
- **Large text:** at 200%, labels wrap and the settings panel gets wider, so nothing is cut off.
- **Contrast:** text has a contrast of at least 4.5:1, and 7:1 in high contrast.
- **Colour:** nothing is shown by colour alone.
- **Animation:** switches don't animate if you turned off animation effects in Windows.

## Keyboard and mouse

| Shortcut | What it does |
|---|---|
| **Ctrl+B** | Switch between Full body and Seated |
| **Ctrl+H** | Start or stop hand tracking (Seated mode) |
| **Ctrl+,** | Open Appearance |
| **Ctrl+Plus**, **Ctrl+Minus**, **Ctrl+0** | Larger text, smaller text, Windows text size |

**When the avatar has the focus:**

| Keys | In the main window | In the pop-out window |
|---|---|---|
| Arrows | Turn the view | Turn the view |
| **+** and **-** | Zoom | Zoom |
| **Page Up**, **Page Down** | Move the view up or down | Move the view up or down |
| **Home** | Reset the view | Reset the view |
| **Ctrl+arrows** | | Move the window |
| **Ctrl+Plus**, **Ctrl+Minus** | Text size, as above | Resize the window |
| Menu key | | Open the menu |
| **Esc** | | Bring the avatar back |

For the mouse in the pop-out window, see [Pop out the avatar](#pop-out-the-avatar).

## All settings

Settings marked **No** under *Saved* go back to their default when the app starts.

| Page | Setting | Default | Saved |
|---|---|---|---|
| **Avatar** | Avatar file, **Background…** | None, dark grey | Yes |
| | **Show the tracking skeleton instead** | Off | No |
| | **Happy when you smile**, **Sad when you look sad**, **Follow my eyes** | On | Yes |
| | **I wear glasses** | Off | Yes |
| | **Sensitivity** (expressions) | A third of the way along | Yes |
| | **Track eyebrows** and its **Strength** | On, middle | Yes |
| | [Idle animation](#idle-animation) | On, except **Auto-blink while tracked too** | Yes |
| **Camera** | **Camera** | The first in the list | No |
| | **Orientation**, for a camera whose picture is upside down | Image as delivered | Yes, for each camera |
| **Tracking** | **Pose model**: Lite is the fastest, Heavy the most accurate | Full | No |
| | **Run on**: the graphics card or the processor | GPU (DirectML) | No |
| | **Mirror**: move like a reflection | On | No |
| | **Hands & fingers**, **Face & head**, **Legs** | On | No |
| | **Move with me in the camera image** | On | No |
| | **Lean forward and back (seated)** | On | No |
| | **Keep feet on the floor** | On | No |
| | **Smoothing**: from responsive to steady | Middle | No |
| **Voice** | **Move the mouth when I talk** | Off | Yes |
| | **Microphone**, **Sensitivity**, your vowels | Windows default, middle, built-in | Yes |
| **Output** | **Send over VMC** | Off | No |
| | **Host** and **Port** | `127.0.0.1` and 39539 | No |
| **Command bar** | **Full body / Seated** | Full body | Yes |
| | **Start / Stop hand tracking** | Started | Yes |

## Start-up options

Add these after `VMagicAllBody.exe`, for example in a shortcut.

| Option | What it does |
|---|---|
| `--avatar <file.vrm>` | Opens this avatar without remembering it |
| `--pop-out` | Starts with the avatar popped out |
| `--language <en\|pt_BR\|es\|fr\|ja\|zh_CN>` | Uses this language for this run only |
| `--no-extensions` | Starts without running any extension, to find out whether one causes a problem |
| `--new-instance` | Opens another copy of the app. Normally, a second start brings the running window forward |

There are more for [developers](../native/README.md#command-line-options).

## Your files and privacy

**Tracking runs on your PC. The app doesn't send your camera picture, your voice or its logs anywhere.** The pose goes to another program only if you turn on VMC output or allow an extension to read it.

| What | Where |
|---|---|
| Log | `%LOCALAPPDATA%\VMagicAllBody\logs\`. Versions, warnings and errors, up to 1 MB plus the previous log. It may contain file paths |
| Crash reports | `%LOCALAPPDATA%\VMagicAllBody\crashes\` |
| Extensions | `%LOCALAPPDATA%\VMagicAllBody\extensions\`, and the files they save in `extension-data\` |
| Settings | `HKCU\Software\VMagicAllBody` in the registry |

**Open log folder** at the bottom of the **Avatar** page takes you there.

**If you uninstall the app,** the logs, crash reports and extensions are removed. Your settings and the files that extensions saved are kept.

## Troubleshooting

| Problem | What to do |
|---|---|
| The camera preview is upside down | The app usually notices and corrects it. If it doesn't, change **Orientation** on the **Camera** page. It is remembered for each camera |
| The avatar looks happy, sleepy or tilted while you are relaxed | [Calibrate](#calibrate) with a relaxed face |
| The movements shake | Move **Smoothing** toward **Steady**, and use more light |
| The movements lag behind you | Move **Smoothing** toward **Responsive**, or choose the **Lite** pose model |
| Hands aren't found in Full body mode | Hands are small when you stand far away. Come closer, or use Seated mode |
| Hands stay on the lap in Seated mode | Hand tracking may be stopped. Press **Start hand tracking** |
| The eyes wander | Move closer to the camera, or turn off **Follow my eyes** |
| Blinks are missed behind glasses | Turn on **I wear glasses** |
| The mouth opens when you are silent | Lower **Sensitivity** on the **Voice** page |
| The capture is black in OBS | Set **Capture Method** to **Windows 10 (1903 and up)**. See [Capture it in OBS](#capture-it-in-obs) |
| Another program doesn't receive the pose | Turn on **Send over VMC** again, as it isn't saved, and check that both programs use the same port |
| Stream Deck keys show ⚠ | Start the app. See [Stream Deck troubleshooting](../native/streamdeck/README.md#troubleshooting) |
| The app misbehaves after you installed an extension | Turn the extension off, or start the app with `--no-extensions` |
| Something else | Look in the log: **Avatar → About → Open log folder** |
