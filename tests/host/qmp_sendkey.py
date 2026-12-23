#!/usr/bin/env python3
"""31AE: QEMU QMP ile USB HID klavyeye tus gonderir.
Kullanim: qmp_sendkey.py <qmp-unix-socket> [qcode=default 'a']
Kernel 'USB HID keyboard ready' yazdiktan sonra bir kez cagrilir."""
import json
import socket
import sys
import time

path = sys.argv[1]
key = sys.argv[2] if len(sys.argv) > 2 else "a"
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
for _ in range(100):
    try:
        s.connect(path)
        break
    except Exception:
        time.sleep(0.02)
else:
    raise SystemExit("qmp connect failed")
s.settimeout(2.0)
try:
    s.recv(65536)
except Exception:
    pass
s.sendall(json.dumps({"execute": "qmp_capabilities"}).encode() + b"\n")
time.sleep(0.05)
try:
    s.recv(65536)
except Exception:
    pass
for down in (True, False):
    ev = {
        "execute": "input-send-event",
        "arguments": {
            "events": [{
                "type": "key",
                "data": {
                    "down": down,
                    "key": {"type": "qcode", "data": key},
                },
            }]
        },
    }
    s.sendall(json.dumps(ev).encode() + b"\n")
    time.sleep(0.08)
    try:
        s.recv(65536)
    except Exception:
        pass
s.close()
