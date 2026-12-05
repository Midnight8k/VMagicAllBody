"""Draws the Stream Deck plugin's images (keys, action list, category and plugin icons).

Usage (from native/):  tools/.venv/Scripts/python -I tools/make_streamdeck_icons.py
Writes into streamdeck/com.vmagicallbody.control.sdPlugin/imgs/. Each image is drawn large and scaled
down, so the 1x and @2x sizes match.
"""
from pathlib import Path

from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parent.parent / "streamdeck" / "com.vmagicallbody.control.sdPlugin" / "imgs"
S = 576  # drawing canvas (4x the 144-px @2x key)
WHITE = (245, 246, 248, 255)
DIM = (150, 156, 168, 255)
OFF_BG = (38, 41, 48, 255)
ON_BG = (31, 140, 128, 255)  # teal: this mode is active
TOGGLE_BG = (52, 58, 72, 255)
RED = (229, 72, 77, 255)


def k(v):
    """Key-space coordinate (0..144) to canvas pixels."""
    return v * S / 144


def line(d, pts, w, colour):
    pts = [(k(x), k(y)) for x, y in pts]
    d.line(pts, fill=colour, width=int(k(w)), joint="curve")
    r = k(w) / 2
    for x, y in (pts[0], pts[-1]):
        d.ellipse((x - r, y - r, x + r, y + r), fill=colour)


def circle(d, x, y, r, colour, width=None):
    box = (k(x - r), k(y - r), k(x + r), k(y + r))
    if width:
        d.ellipse(box, outline=colour, width=int(k(width)))
    else:
        d.ellipse(box, fill=colour)


def standing(d, c):
    circle(d, 72, 30, 12, c)
    line(d, [(72, 48), (72, 90)], 9, c)
    line(d, [(52, 78), (72, 56), (92, 78)], 8, c)
    line(d, [(58, 126), (72, 90), (86, 126)], 9, c)


def sitting(d, c):
    circle(d, 62, 30, 12, c)
    line(d, [(62, 48), (62, 88), (98, 88), (98, 124)], 9, c)
    line(d, [(62, 58), (86, 74)], 8, c)
    # Chair: back, seat and legs.
    line(d, [(42, 62), (42, 126)], 6, c)
    line(d, [(42, 100), (88, 100), (88, 126)], 6, c)


def hand(d, c):
    d.rounded_rectangle((k(48), k(68), k(98), k(122)), radius=k(16), fill=c)
    for x, top in ((50, 40), (62, 30), (74, 32), (86, 44)):
        d.rounded_rectangle((k(x), k(top), k(x + 10), k(84)), radius=k(5), fill=c)
    line(d, [(54, 100), (34, 76)], 11, c)


def slash(d, bg):
    line(d, [(30, 30), (114, 114)], 16, bg)  # gap around the slash
    line(d, [(30, 30), (114, 114)], 9, RED)


def target(d, c):
    circle(d, 72, 72, 38, c, width=7)
    circle(d, 72, 72, 18, c, width=6)
    circle(d, 72, 72, 5, c)
    for a, b in (((72, 16), (72, 40)), ((72, 104), (72, 128)), ((16, 72), (40, 72)), ((104, 72), (128, 72))):
        line(d, [a, b], 6, c)


def key(name, bg, draw, colour=WHITE):
    img = Image.new("RGBA", (S, S), bg)
    d = ImageDraw.Draw(img)
    draw(d, colour)
    save(img, f"keys/{name}", 72)


def glyph(name, draw, size, colour=WHITE):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    draw(ImageDraw.Draw(img), colour)
    save(img, name, size)


def save(img, name, size):
    path = OUT / f"{name}.png"
    path.parent.mkdir(parents=True, exist_ok=True)
    img.resize((size, size), Image.LANCZOS).save(path)
    img.resize((size * 2, size * 2), Image.LANCZOS).save(OUT / f"{name}@2x.png")


def stop_hand(bg):
    def draw(d, c):
        hand(d, c)
        slash(d, bg)
    return draw


def main():
    # Keys: state 0 = not active, state 1 = this mode is active (teal).
    for suffix, bg, colour in (("", OFF_BG, DIM), ("_on", ON_BG, WHITE)):
        key(f"stand{suffix}", bg, standing, colour)
        key(f"sit{suffix}", bg, sitting, colour)
        key(f"handson{suffix}", bg, hand, colour)
        key(f"handsoff{suffix}", bg, stop_hand(bg), colour)
    # Toggles show the current mode.
    key("toggle_stand", TOGGLE_BG, standing)
    key("toggle_sit", TOGGLE_BG, sitting)
    key("toggle_handson", TOGGLE_BG, hand)
    key("toggle_handsoff", TOGGLE_BG, stop_hand(TOGGLE_BG))
    key("calibrate", TOGGLE_BG, target)
    # Action list (20 px) and category (28 px) icons: white glyphs on transparent.
    for name, draw in (("stand", standing), ("sit", sitting), ("handson", hand), ("calibrate", target)):
        glyph(f"actions/{name}", draw, 20)
    glyph("actions/handsoff", stop_hand((0, 0, 0, 0)), 20)
    glyph("category", standing, 28)
    # Plugin icon (256 px): the sitting figure on the active colour.
    img = Image.new("RGBA", (S, S), ON_BG)
    sitting(ImageDraw.Draw(img), WHITE)
    save(img, "plugin", 256)
    print(f"wrote images to {OUT}")


if __name__ == "__main__":
    main()
