# Copyright (c) 2026 Midnight8k
# SPDX-License-Identifier: MIT
"""Example extension: records the avatar's pose to a CSV file, from one button press to the next.

Shows how to read the pose (subscribe) and where an extension keeps its own files.
"""
import csv
import os
import sys
import time
from pathlib import Path

sys.path.append(str(Path(__file__).resolve().parents[2] / "python"))  # not needed with vmab.py beside this file
import vmab


class Recording:
    """One CSV file: a row for each pose, with the time in seconds since the first one."""

    def __init__(self, folder, bones, expressions):
        folder.mkdir(parents=True, exist_ok=True)
        self.path = folder / time.strftime("pose-%Y-%m-%d_%H-%M-%S.csv")
        self.rows = 0
        self._bones, self._expressions = bones, expressions
        self._file = open(self.path, "w", newline="", encoding="utf-8")
        self._csv = csv.writer(self._file)
        self._csv.writerow(["time", "hips_x", "hips_y", "hips_z"]
                           + [f"{bone}_{part}" for bone in bones for part in "xyzw"] + expressions)
        self._first = None

    def add(self, pose):
        if self._first is None:
            self._first = pose["time"]
        row = [round(pose["time"] - self._first, 3), *pose["hips"]]
        for bone in self._bones:
            row += pose["bones"][bone]
        row += [pose["expressions"][name] for name in self._expressions]
        self._csv.writerow(row)
        self.rows += 1

    def close(self):
        self._file.close()


def main():
    app = vmab.Extension()
    app.send("status", level="ok", text="Ready to record")
    recording = None
    try:
        while True:
            message = app.receive()
            kind, key = message["type"], message.get("key")
            if kind == "shutdown":
                break
            if kind == "error":
                print("The app says:", message["message"], flush=True)  # goes to this extension's log
            elif kind == "pose" and recording:
                recording.add(message)
                if recording.rows % int(app.settings["rate"]) == 0:  # about once a second
                    app.send("status", level="ok", text=f"Recording: {recording.rows} poses")
            elif kind == "action" and key == "start" and not recording:
                recording = Recording(app.data, app.bones, app.expressions)
                app.send("subscribe", stage="final", rate=int(app.settings["rate"]))
            elif kind == "settings" and recording:
                app.send("subscribe", stage="final", rate=int(app.settings["rate"]))
            elif kind == "action" and key == "stop" and recording:
                app.send("subscribe", rate=0)
                recording.close()
                app.send("status", level="ok", text=f"Saved {recording.rows} poses to {recording.path.name}")
                recording = None
            elif kind == "action" and key == "open":
                app.data.mkdir(parents=True, exist_ok=True)
                os.startfile(app.data)
    finally:
        if recording:
            recording.close()
    app.close()


if __name__ == "__main__":
    try:
        main()
    except vmab.Closed:
        pass  # the app is gone
