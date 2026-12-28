# Copyright (c) 2026 Midnight8k
# SPDX-License-Identifier: MIT
"""Example extension: waves when its button on the Extensions page is pressed.

Shows how to move the avatar (setPose), change its expression (setExpressions), and use settings and a button.
"""
import math
import sys
import time
from pathlib import Path

sys.path.append(str(Path(__file__).resolve().parents[2] / "python"))  # not needed with vmab.py beside this file
import vmab

DURATION = 2.8          # seconds
RAISE = 0.45            # seconds to raise the arm, and to lower it again
MESSAGES_PER_SECOND = 30  # the app smooths what is in between
FINGERS = [finger + joint for finger in ("Thumb", "Index", "Middle", "Ring", "Little")
           for joint in ("Proximal", "Intermediate", "Distal")]


def strength(t):
    """0 to 1: raises the arm gently, and lowers it at the end."""
    x = max(0.0, min(1.0, t / RAISE, (DURATION - t) / RAISE))
    return x * x * (3 - 2 * x)


def wave_pose(t, hand, speed):
    """The arm at `t` seconds. Zero rotations are a T-pose: arms out to the sides, palms down."""
    swing = 20 * math.sin(2 * math.pi * 1.6 * speed * t)
    # For the right arm, which points toward -x: turning about z by a positive angle lowers it.
    pose = {
        "UpperArm": vmab.rotation("z", 20),
        # Points the forearm up, and turns the palm to the camera; the hand does the rest of that turn.
        "LowerArm": vmab.combine(vmab.rotation("z", -105 + swing), vmab.rotation("x", -60)),
        "Hand": vmab.combine(vmab.rotation("z", swing / 3), vmab.rotation("x", -30)),
    }
    pose.update({finger: [0, 0, 0, 1] for finger in FINGERS})  # an open hand
    if hand == "left":
        return {"Left" + bone: vmab.mirrored(q) for bone, q in pose.items()}
    return {"Right" + bone: q for bone, q in pose.items()}


def main():
    app = vmab.Extension()
    app.send("status", level="ok", text="Ready to wave")
    started = None  # when the current wave began
    hand = "right"
    while True:
        # Between two poses, or while nothing happens, wait for what the app has to say.
        message = app.receive(timeout=1 / MESSAGES_PER_SECOND if started is not None else 5.0)
        if message:
            if message["type"] == "shutdown":
                break
            if message["type"] == "error":
                print("The app says:", message["message"], flush=True)  # goes to this extension's log
            if message["type"] == "action" and message["key"] == "wave" and started is None:
                started = time.perf_counter()
                hand = app.settings["hand"]
                if app.settings["smile"]:
                    app.send("setExpressions", values={"happy": 0.8}, mode="add", holdMs=int(DURATION * 1000))
            else:
                continue
        if started is None:
            continue
        t = time.perf_counter() - started
        if t >= DURATION:
            started = None
            app.send("release")
            continue
        app.send("setPose", bones=wave_pose(t, hand, app.settings["speed"]), weight=strength(t))
    app.close()


if __name__ == "__main__":
    try:
        main()
    except vmab.Closed:
        pass  # the app is gone
