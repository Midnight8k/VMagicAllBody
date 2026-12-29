# Making themes for VMagic All Body

A theme changes how the whole app looks: colours, fonts, the way buttons and cards are drawn, and the picture behind them. It is made of text files and fonts, with no program in it, so a theme cannot run anything on the user's PC.

**To make one:**
1. Copy [the files of the four themes in the store](../store/theme-installer) and keep the theme that is closest to yours.
2. Change [the manifest](#the-package), with an `id` of your own, and [the theme file](#the-theme-file).
3. In the app, choose **Extensions → Developer tools → Load folder…** and pick your folder. Then choose the theme under **Appearance**.
4. If the app refuses it, the message says which [colours are too close](#it-has-to-be-readable).
5. Pack it with `pack_extension.ps1 <your folder>`, as [every extension](README.md#pack-it).

## The package

A theme package is an extension whose `manifest.json` has `themes` instead of `run`:

```json
{
  "manifest": 1,
  "id": "com.example.my-themes",
  "name": "My themes",
  "version": "1.0.0",
  "author": "You",
  "description": "Two quiet themes.",
  "api": 1,
  "minAppVersion": "0.3.0",
  "themes": ["themes/moss/theme.json", "themes/slate/theme.json"]
}
```

- It can have up to 20 themes, and `homepage` and `icon` as usual.
- It cannot have `run`, `permissions` or `settings`.

## The theme file

```json
{
  "theme": 1,
  "id": "moss",
  "name": "Moss",
  "description": { "en": "Soft greens.", "es": "Verdes suaves." },
  "style": "flat",
  "backdrop": "plain",
  "controlRadius": 6,
  "cardRadius": 10,
  "font": { "family": "Patrick Hand", "files": ["fonts/PatrickHand-Regular.ttf"], "size": 1.1 },
  "light": { "solidBackgroundBase": "#EEF3EA", "accentFill": "#2F6B3A" },
  "dark": { "solidBackgroundBase": "#18201A", "accentFill": "#8FD19B" }
}
```

| Field | What it is |
|---|---|
| `theme` | 1 |
| `id` | Lower-case letters, digits and `-`, up to 40 characters. Keep it: the app remembers the user's choice by it |
| `name`, `description` | Up to 40 and 200 characters. One text, or one per language with `en` |
| `style` | How controls are drawn: `flat` (the default), `gloss` (glass), `sketch` (by hand) or `fluent` (Windows 11, with its icons on the main buttons) |
| `backdrop` | Behind the cards: `plain` (the default), `sky`, `paper` or `mica` (the user's wallpaper, blurred) |
| `controlRadius`, `cardRadius` | Round corners, 0 to 16. Usually 4 and 8 |
| `font` | Optional. `family`; up to 4 `files` (.ttf or .otf, 4 MB each) beside the theme file, unless Windows has the font; and `size`, 0.8 to 1.3, for fonts that look smaller or larger than others |
| `light`, `dark` | Colours for each mode, as `#RRGGBB`. Both are needed; a colour you leave out keeps its usual value |

Letters that the font does not have are shown in the Windows font. Ship a font only if its license allows it, and put the license beside it.

## Colours

| Name | Used for |
|---|---|
| `solidBackgroundBase` | The window |
| `cardBackground`, `cardStroke` * | Cards, lists and menus, and the outline of cards |
| `controlFill`, `controlFillHover`, `controlFillPressed` | Buttons and fields |
| `controlStroke` | The outlines that show where a control is |
| `controlEdge` *, `controlEdgeStrong` * | The soft edges of buttons in the `fluent` style |
| `subtleFillHover`, `dividerStroke` | Tabs under the pointer, and lines between things |
| `textPrimary`, `textSecondary`, `textDisabled` | Text |
| `accentFill` | The main button, switches, sliders and the chosen tab. Leave it out to use the user's Windows accent colour. Its hover and pressed colours, and the text on it, are made from it |
| `focusStroke` | The ring around the control that the keyboard is on |
| `successForeground`, `cautionForeground`, `criticalForeground`, `criticalBackground` | Good news, warnings and errors |
| `viewportBackground`, `viewportGrid`, `viewportText` | The view of the avatar |
| `boneLeft`, `boneRight`, `boneCentre`, `faceDirection` | The skeleton |

\* Only decoration, so these three may be see-through: `#AARRGGBB`.

## It has to be readable

The app refuses a theme, in the light or in the dark, unless:
- text has a contrast of at least 4.5:1 with everything it can be on, the backdrop included;
- outlines, the focus ring and the skeleton have at least 3:1.

The message says which two colours are too close and what their contrast is. `VMagicAllBody.exe --check-extension <file>` shows it too.

What users set themselves always wins: their own font, their text size, and high contrast, in which a theme only changes the font.
