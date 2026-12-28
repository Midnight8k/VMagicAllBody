# Copyright (c) 2026 Midnight8k
# SPDX-License-Identifier: MIT
"""Connects a Python program to VMagic All Body as an extension. Needs nothing but Python 3.9 or newer.

    import vmab

    app = vmab.Extension()                      # connects and says hello
    app.send("status", level="ok", text="Ready")
    while True:
        message = app.receive(timeout=1.0)      # a dict, or None if nothing came
        if message and message["type"] == "shutdown":
            break

Call receive() at least every few seconds: it also answers the app's "are you still there?", and the app
ends an extension that stays silent for 15 seconds. The messages are described in PROTOCOL.md.
"""
import base64
import hashlib
import json
import math
import os
import select
import socket
import struct
import time
from pathlib import Path
from urllib.parse import urlsplit

API = 1
_WEBSOCKET_ID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"  # from the WebSocket standard, RFC 6455
_TEXT, _CLOSE, _PING, _PONG = 1, 8, 9, 10


class Closed(Exception):
    """The connection to the app has ended."""


class Refused(Exception):
    """The app did not let this extension in."""


class Extension:
    """The connection to the app. The app sets the environment variables it needs; to run your program
    yourself, paste what "Copy connection details" on the Extensions page gives you into PowerShell first.

    settings, state   always the newest values the app sent
    permissions       what the user allowed, such as ["pose.write"]
    language          of the app's window, such as "pt_BR"
    data              folder for this extension's own files
    bones, expressions   the names the app knows
    """

    def __init__(self):
        try:
            url = os.environ["VMAB_EXTENSION_URL"]
            token = os.environ["VMAB_EXTENSION_TOKEN"]
        except KeyError as missing:
            raise SystemExit(f"{missing.args[0]} is not set. VMagic All Body sets it when it starts an extension.") from None
        self.data = Path(os.environ.get("VMAB_EXTENSION_DATA", "."))
        self._received = b""
        self._parts = []
        self._socket = None
        self._connect(urlsplit(url))
        self.send("hello", api=API, token=token)
        welcome = self.receive(timeout=5.0)
        if not welcome or welcome["type"] != "welcome":
            raise Refused((welcome or {}).get("message", "no answer"))
        self.settings = welcome["settings"]
        self.state = welcome["state"]
        self.permissions = welcome["permissions"]
        self.language = welcome["language"]
        self.bones = welcome["bones"]
        self.expressions = welcome["expressions"]

    def send(self, type, **fields):
        """Sends one message, for example send("setPose", bones={...}, weight=0.5)."""
        self._send_frame(_TEXT, json.dumps({"type": type, **fields}).encode())

    def receive(self, timeout=None):
        """Waits for the next message and returns it as a dict, or None after `timeout` seconds."""
        deadline = None if timeout is None else time.perf_counter() + timeout
        while True:
            text = self._next_text()
            if text is not None:
                message = json.loads(text)
                if message["type"] == "settings":
                    self.settings = message["settings"]
                elif message["type"] == "state":
                    self.state = message["state"]
                return message
            left = None if deadline is None else max(0.0, deadline - time.perf_counter())
            if not select.select([self._socket], [], [], left)[0]:
                return None
            self._read()

    def close(self):
        """Ends the connection. The avatar goes back to tracking by itself."""
        try:
            self._send_frame(_CLOSE, struct.pack("!H", 1000))
        except Closed:
            pass
        self._socket.close()

    # ---------------------------------------------------------------- WebSocket (RFC 6455)

    def _connect(self, url):
        self._socket = socket.create_connection((url.hostname, url.port), timeout=5.0)
        self._socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        key = base64.b64encode(os.urandom(16))
        self._socket.sendall(b"GET / HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                             b"Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n" % (url.netloc.encode(), key))
        while b"\r\n\r\n" not in self._received:
            self._read()
        header, self._received = self._received.split(b"\r\n\r\n", 1)
        proof = base64.b64encode(hashlib.sha1(key + _WEBSOCKET_ID).digest())
        if b" 101 " not in header.split(b"\r\n")[0] + b" " or proof not in header:
            raise Refused("this is not VMagic All Body's extension channel")
        self._socket.settimeout(None)

    def _read(self):
        try:
            data = self._socket.recv(65536)
        except OSError as error:
            raise Closed(str(error)) from None
        if not data:
            raise Closed("the app closed the connection")
        self._received += data

    def _send_frame(self, kind, payload):
        size = len(payload)
        if size < 126:
            head = struct.pack("!BB", 0x80 | kind, 0x80 | size)
        elif size < 65536:
            head = struct.pack("!BBH", 0x80 | kind, 0x80 | 126, size)
        else:
            head = struct.pack("!BBQ", 0x80 | kind, 0x80 | 127, size)
        mask = os.urandom(4)
        pattern = (mask * (size // 4 + 1))[:size]
        masked = (int.from_bytes(payload, "big") ^ int.from_bytes(pattern, "big")).to_bytes(size, "big")
        try:
            self._socket.sendall(head + mask + masked)
        except OSError as error:
            raise Closed(str(error)) from None

    def _next_text(self):
        """The next complete text message among what has arrived, or None. Answers pings on the way."""
        while True:
            frame = self._next_frame()
            if frame is None:
                return None
            last, kind, payload = frame
            if kind == _PING:
                self._send_frame(_PONG, payload)
            elif kind == _CLOSE:
                raise Closed("the app closed the connection")
            elif kind != _PONG:  # text, or the continuation of one
                self._parts.append(payload)
                if last:
                    text, self._parts = b"".join(self._parts), []
                    return text

    def _next_frame(self):
        data = self._received
        if len(data) < 2:
            return None
        size, start = data[1] & 0x7F, 2
        if size == 126:
            start = 4
        elif size == 127:
            start = 10
        if len(data) < start:
            return None
        if start > 2:
            size = int.from_bytes(data[2:start], "big")
        if len(data) < start + size:
            return None
        self._received = data[start + size:]
        return bool(data[0] & 0x80), data[0] & 0x0F, data[start:start + size]


# -------------------------------------------------------------------- rotations, as [x, y, z, w]

def rotation(axis, degrees):
    """A turn about "x" (the avatar's left), "y" (up) or "z" (toward the camera); right-handed."""
    half = math.radians(degrees) / 2
    result = [0.0, 0.0, 0.0, math.cos(half)]
    result["xyz".index(axis)] = math.sin(half)
    return result


def combine(first, second):
    """`second` inside `first`: the bone is turned by `second` in its own axes, and then by `first`."""
    ax, ay, az, aw = first
    bx, by, bz, bw = second
    return [aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz]


def mirrored(q):
    """The same movement for the other side of the body."""
    x, y, z, w = q
    return [x, -y, -z, w]
