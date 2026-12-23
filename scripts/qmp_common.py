#!/usr/bin/env python3
"""QMP/PPM yardimcilari (i3 test scriptleri tarafindan paylasilir)."""
import json
import socket


class QMPClient:
    def __init__(self, path, timeout=10):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(timeout)
        self.sock.connect(path)
        self.f = self.sock.makefile("rwb", buffering=0)
        self.buf = b""
        self.seq = 0
        self._read_json()
        self.cmd("qmp_capabilities")

    def _readline(self):
        while b"\n" not in self.buf:
            chunk = self.f.read(4096)
            if not chunk:
                raise RuntimeError("QMP baglantisi kapandi")
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        return line.strip()

    def _read_json(self):
        while True:
            line = self._readline()
            if not line:
                continue
            try:
                return json.loads(line.decode())
            except Exception:
                continue

    def cmd(self, execute, arguments=None):
        self.seq += 1
        obj = {"execute": execute, "id": self.seq}
        if arguments is not None:
            obj["arguments"] = arguments
        self.f.write((json.dumps(obj) + "\r\n").encode())
        while True:
            msg = self._read_json()
            if msg.get("id") == self.seq:
                if "error" in msg:
                    raise RuntimeError(f"{execute}: {msg['error']}")
                return msg.get("return")

    def close(self):
        try:
            self.f.close()
        except Exception:
            pass
        try:
            self.sock.close()
        except Exception:
            pass


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    if not data.startswith(b"P6"):
        raise RuntimeError("gecersiz PPM")
    idx = 2
    toks = []
    while len(toks) < 3:
        while idx < len(data) and data[idx:idx + 1].isspace():
            idx += 1
        if data[idx:idx + 1] == b"#":
            while idx < len(data) and data[idx] != 10:
                idx += 1
            continue
        start = idx
        while idx < len(data) and not data[idx:idx + 1].isspace():
            idx += 1
        toks.append(int(data[start:idx]))
    idx += 1
    w, h, maxv = toks
    if maxv != 255:
        raise RuntimeError("PPM maxval 255 degil")
    return w, h, data[idx:idx + w * h * 3]


def px(pixels, w, x, y):
    o = (y * w + x) * 3
    return pixels[o], pixels[o + 1], pixels[o + 2]


def rgb(v):
    return (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF
