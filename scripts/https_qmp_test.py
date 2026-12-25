#!/usr/bin/env python3
"""Faz 4.1: in-image TLS/CA + wcurl64dyn HTTPS testi (yerel TLS 1.2 sunucusu)."""
import gzip, os, shutil, socket, ssl, subprocess, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = "/tmp/opencode/https.log"
QMP = "/tmp/opencode/https-qmp.sock"
VARS = "/tmp/opencode/https-vars.fd"
CERTS = os.path.join(REPO, "tests/certs")
import json as _json
_HUFF = _json.load(open(os.path.join(REPO, "tests/hpack_huffman.json")))
HUFF = {int(sym): (int(code), int(bits)) for sym, code, bits in _HUFF}
H2_STATS = {}

def hp_int(v, prefix):
    maxv = (1 << prefix) - 1
    if v < maxv:
        return bytes([v])
    out = bytearray([maxv]); v -= maxv
    while v >= 128:
        out.append((v & 0x7f) | 0x80); v >>= 7
    out.append(v)
    return bytes(out)

def hp_str(data, huff=True):
    if huff:
        bits = 0; nb = 0; out = bytearray()
        for b in data:
            code, ln = HUFF[b]
            bits = (bits << ln) | code; nb += ln
            while nb >= 8:
                nb -= 8
                out.append((bits >> nb) & 0xff)
                bits &= (1 << nb) - 1
        if nb:
            pad = 8 - nb
            out.append(((bits << pad) | ((1 << pad) - 1)) & 0xff)
        if len(out) >= 127:
            raise RuntimeError("huffman test string too long")
        return bytes([0x80 | len(out)]) + bytes(out)
    return bytes([len(data)]) + data

def hp_lit_idx(name_idx, value, prefix=4, huff=True):
    base = 0x0f if prefix == 4 else 0x3f
    if name_idx < ((1 << prefix) - 1):
        first = name_idx
        return bytes([first]) + hp_str(value, huff)
    return bytes([base]) + hp_int(name_idx - ((1 << prefix) - 1), 7) + hp_str(value, huff)


class T:
    def __init__(self, q): self.q = q
    def key(self, k, mods=()):
        ev = []
        for m in mods:
            ev.append({"type": "key", "data": {"down": True,
                       "key": {"type": "qcode", "data": m}}})
        ev.append({"type": "key", "data": {"down": True,
                   "key": {"type": "qcode", "data": k}}})
        ev.append({"type": "key", "data": {"down": False,
                   "key": {"type": "qcode", "data": k}}})
        for m in reversed(mods):
            ev.append({"type": "key", "data": {"down": False,
                       "key": {"type": "qcode", "data": m}}})
        self.q.cmd("input-send-event", {"events": ev})
    def typ(self, s):
        for ch in s:
            if ch == " ": self.key("spc")
            elif ch == "/": self.key("slash")
            elif ch == ".": self.key("dot")
            elif ch == "-": self.key("minus")
            elif ch == ":": self.key("semicolon", ("shift",))
            elif ch == "=": self.key("equal")
            elif ch == "_": self.key("minus", ("shift",))
            elif "A" <= ch <= "Z": self.key(ch.lower(), ("shift",))
            else: self.key(ch)
            time.sleep(0.022)
    def cmd(self, s):
        self.typ(s); self.key("ret"); time.sleep(0.4)

def read_ser():
    return open(SER, "rb").read() if os.path.exists(SER) else b""

def wait_log(pat, timeout=20.0, count=1):
    end = time.time() + timeout
    while time.time() < end:
        txt = read_ser()
        if txt.count(pat) >= count: return txt
        if b"TRAP" in txt: break
        time.sleep(0.08)
    return read_ser()

def recv_req(tls):
    data = b""
    while b"\r\n\r\n" not in data:
        try: chunk = tls.recv(4096)
        except Exception: break
        if not chunk: break
        data += chunk
        if len(data) > 16384: break
    if b"\r\n\r\n" not in data:
        return data, b""
    head, rest = data.split(b"\r\n\r\n", 1)
    clen = 0
    for line in head.split(b"\r\n")[1:]:
        if line.lower().startswith(b"content-length:"):
            try: clen = int(line.split(b":", 1)[1].strip())
            except Exception: clen = 0
    while len(rest) < clen:
        try: chunk = tls.recv(4096)
        except Exception: break
        if not chunk: break
        rest += chunk
    return head, rest[:clen]

import random as _rnd
_r = _rnd.Random(1)
_GW = [b"alpha", b"beta", b"gamma", b"delta", b"ephemeral", b"charOS", b"gzip",
       b"inflate", b"dynamic", b"huffman", b"cookie", b"timeout"]
GZIP_BODY = (b"GZIP-OK: charOS gzip inflate; " +
             b" ".join(_r.choice(_GW) for _ in range(80)) + b"\n")
GZIP_GZ = gzip.compress(GZIP_BODY, 9)

def serve(port, cert, key, body, cipher="AES128-GCM-SHA256:@SECLEVEL=0"):
    stop = False
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", port)); s.listen(8); s.settimeout(0.3)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers(cipher)
    ctx.set_alpn_protocols(["http/1.1"])
    ctx.load_cert_chain(cert, key)
    def run():
        while not stop:
            try: c, _ = s.accept()
            except socket.timeout: continue
            except OSError: break
            try:
                tls = ctx.wrap_socket(c, server_side=True)
                tls.settimeout(5)
                if tls.selected_alpn_protocol() != "http/1.1":
                    raise RuntimeError("ALPN http/1.1 secilemedi")
                head, reqbody = recv_req(tls)
                lines = head.split(b"\r\n")
                try:
                    parts = lines[0].decode("ascii", "replace").split()
                    method, path = parts[0], parts[1]
                except Exception:
                    method, path = "", "/"
                hdrs = {}
                for ln in lines[1:]:
                    if b":" in ln:
                        k, v = ln.split(b":", 1)
                        hdrs[k.strip().lower()] = v.strip()
                if path == "/setcookie":
                    resp = (b"HTTP/1.1 200 OK\r\n"
                            b"Set-Cookie: sid=abc123; Path=/; HttpOnly\r\n"
                            b"Set-Cookie: theme=dark; Path=/\r\n"
                            b"Content-Length: 11\r\nConnection: close\r\n\r\n"
                            b"COOKIE-SET\n")
                elif path == "/getcookie":
                    b2 = b"COOKIE-ECHO " + hdrs.get(b"cookie", b"(none)") + b"\n"
                    resp = (b"HTTP/1.1 200 OK\r\nContent-Length: " +
                            str(len(b2)).encode() + b"\r\nConnection: close\r\n\r\n" + b2)
                elif path == "/cookie-redirect":
                    resp = (b"HTTP/1.1 302 Found\r\n"
                            b"Set-Cookie: hop=one; Path=/\r\n"
                            b"Location: /getcookie\r\n"
                            b"Content-Length: 0\r\nConnection: close\r\n\r\n")
                elif path == "/gzip":
                    if b"gzip" not in hdrs.get(b"accept-encoding", b""):
                        b2 = b"gzip required\n"
                        resp = (b"HTTP/1.1 406 Not Acceptable\r\nContent-Length: " +
                                str(len(b2)).encode() + b"\r\nConnection: close\r\n\r\n" + b2)
                    else:
                        resp = (b"HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n"
                                b"Content-Length: " + str(len(GZIP_GZ)).encode() +
                                b"\r\nConnection: close\r\n\r\n" + GZIP_GZ)
                elif path == "/chunked":
                    resp = (b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n"
                            b"Connection: close\r\n\r\n"
                            b"7\r\ncharOS \r\n8\r\nchunked\n\r\n0\r\n\r\n")
                elif path == "/redirect":
                    resp = (b"HTTP/1.1 302 Found\r\nLocation: /\r\n"
                            b"Content-Length: 0\r\nConnection: close\r\n\r\n")
                elif path == "/missing":
                    b2 = b"missing\n"
                    resp = (b"HTTP/1.1 404 Not Found\r\nContent-Length: " +
                            str(len(b2)).encode() + b"\r\nConnection: close\r\n\r\n" + b2)
                elif path == "/echo":
                    xh = hdrs.get(b"x-test", b"")
                    b2 = (b"ECHO " + method.encode() + b" body=" + reqbody +
                          b" x-test=" + xh + b"\n")
                    resp = (b"HTTP/1.1 200 OK\r\nContent-Length: " +
                            str(len(b2)).encode() + b"\r\nConnection: close\r\n\r\n" + b2)
                else:
                    resp = (b"HTTP/1.1 200 OK\r\nContent-Length: " +
                            str(len(body)).encode() + b"\r\nConnection: close\r\n\r\n" + body)
                tls.sendall(resp)
                tls.close()
            except Exception as e:
                if "UNEXPECTED_EOF" not in str(e): print("TLSERR", repr(e), flush=True)
                try: c.close()
                except Exception: pass
        s.close()
    th = threading.Thread(target=run, daemon=True); th.start()
    return lambda: None

def serve_stall(port, cert, key):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", port)); s.listen(8); s.settimeout(0.3)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    ctx.maximum_version = ssl.TLSVersion.TLSv1_3
    ctx.set_alpn_protocols(["http/1.1"])
    ctx.load_cert_chain(cert, key)
    def handle(c):
        try:
            tls = ctx.wrap_socket(c, server_side=True)
            try: tls.recv(4096)
            except Exception: pass
            time.sleep(7)
            try: tls.close()
            except Exception: pass
        except Exception:
            try: c.close()
            except Exception: pass
    def run():
        while True:
            try: c, _ = s.accept()
            except socket.timeout: continue
            except OSError: break
            threading.Thread(target=handle, args=(c,), daemon=True).start()
    threading.Thread(target=run, daemon=True).start()

def serve_tls13_ecdsa(port, cert, key, body):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", port)); s.listen(4); s.settimeout(0.3)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    ctx.maximum_version = ssl.TLSVersion.TLSv1_3
    ctx.set_alpn_protocols(["http/1.1"])
    ctx.load_cert_chain(cert, key)
    def run():
        while True:
            try: c, _ = s.accept()
            except socket.timeout: continue
            except OSError: break
            try:
                tls = ctx.wrap_socket(c, server_side=True)
                tls.settimeout(5)
                if tls.selected_alpn_protocol() != "http/1.1":
                    raise RuntimeError("ALPN http/1.1 secilemedi")
                head, _ = recv_req(tls)
                resp = (b"HTTP/1.1 200 OK\r\nContent-Length: " +
                        str(len(body)).encode() + b"\r\nConnection: close\r\n\r\n" + body)
                tls.sendall(resp)
                tls.close()
            except Exception as e:
                print("ECDSA13ERR", repr(e), flush=True)
                try: c.close()
                except Exception: pass
        s.close()
    threading.Thread(target=run, daemon=True).start()

def _h2_frame(typ, flags, sid, payload=b""):
    return len(payload).to_bytes(3, "big") + bytes([typ, flags]) + (sid & 0x7fffffff).to_bytes(4, "big") + payload

def _rx_frame(tls):
    hdr = b""
    while len(hdr) < 9:
        x = tls.recv(9 - len(hdr))
        if not x: return None
        hdr += x
    ln = int.from_bytes(hdr[:3], "big")
    typ = hdr[3]; flags = hdr[4]; sid = int.from_bytes(hdr[5:9], "big") & 0x7fffffff
    pl = b""
    while len(pl) < ln:
        x = tls.recv(ln - len(pl))
        if not x: break
        pl += x
    return typ, flags, sid, pl

def serve_h2(port, cert, key):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", port)); s.listen(8); s.settimeout(0.3)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers("ECDHE-RSA-AES128-GCM-SHA256:@SECLEVEL=0")
    ctx.set_alpn_protocols(["h2"])
    ctx.load_cert_chain(cert, key)
    def run():
        while True:
            try: c, _ = s.accept()
            except socket.timeout: continue
            except OSError: break
            try:
                tls = ctx.wrap_socket(c, server_side=True)
                tls.settimeout(5)
                if tls.selected_alpn_protocol() != "h2": raise RuntimeError("h2 secilemedi")
                pre = b""
                while len(pre) < 24:
                    x = tls.recv(24 - len(pre))
                    if not x: break
                    pre += x
                if pre != b"PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n": raise RuntimeError("h2 preface")
                tls.sendall(_h2_frame(4, 0, 0))
                body = b""; done = False
                while not done:
                    fr = _rx_frame(tls)
                    if not fr: break
                    typ, flags, sid, pl = fr
                    if typ == 4 and not (flags & 1):
                        tls.sendall(_h2_frame(4, 1, 0))
                    elif typ == 1 and (flags & 1):
                        done = True
                    elif typ == 0:
                        body += pl
                        if flags & 1: done = True
                resp = b"HTTP2-OK " + body + b"\n"
                tls.sendall(_h2_frame(1, 4, 1, b"\x88"))
                tls.sendall(_h2_frame(0, 1, 1, resp))
                tls.close()
            except Exception as e:
                print("H2SRVERR", repr(e), flush=True)
                try: c.close()
                except Exception: pass
        s.close()
    threading.Thread(target=run, daemon=True).start()

def serve_h2_adv(port, cert, key):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", port)); s.listen(8); s.settimeout(0.3)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers("ECDHE-RSA-AES128-GCM-SHA256:@SECLEVEL=0")
    ctx.set_alpn_protocols(["h2"])
    ctx.load_cert_chain(cert, key)
    def run():
        while True:
            try: c, _ = s.accept()
            except socket.timeout: continue
            except OSError: break
            try:
                tls = ctx.wrap_socket(c, server_side=True)
                tls.settimeout(5)
                if tls.selected_alpn_protocol() != "h2": raise RuntimeError("h2 secilemedi")
                pre = b""
                while len(pre) < 24:
                    x = tls.recv(24 - len(pre))
                    if not x: break
                    pre += x
                if pre != b"PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n": raise RuntimeError("h2 preface")
                # SETTINGS: INITIAL_WINDOW_SIZE=1 (id 4) -> istemci DATA akis kontrolu
                tls.sendall(_h2_frame(4, 0, 0, (4).to_bytes(2, "big") + (1).to_bytes(4, "big")))
                path = ""; body = bytearray(); done = False
                hpack_done = False; flow_done = False
                while not done:
                    fr = _rx_frame(tls)
                    if not fr: break
                    typ, flags, sid, pl = fr
                    if typ == 4 and not (flags & 1):
                        H2_STATS["settings_ack"] = H2_STATS.get("settings_ack", 0) + 1
                        tls.sendall(_h2_frame(4, 1, 0))
                    elif typ == 8:
                        H2_STATS["window_updates"] = H2_STATS.get("window_updates", 0) + 1
                    elif typ == 6 and not (flags & 1):
                        tls.sendall(_h2_frame(6, 1, 0, pl))
                    elif typ == 1:
                        raw = pl
                        if flags & 0x8: raw = raw[1 + raw[0]:]
                        if flags & 0x20: raw = raw[5:]
                        if b"/hpack" in raw: path = "hpack"
                        elif b"/flow" in raw: path = "flow"
                        if flags & 1 and path == "hpack": done = True
                    elif typ == 0:
                        data = pl
                        if flags & 0x8: data = data[1 + data[0]:]
                        if path == "flow":
                            H2_STATS["flow_frames"] = H2_STATS.get("flow_frames", 0) + 1
                            if len(data) > 1:
                                H2_STATS["flow_bad"] = H2_STATS.get("flow_bad", 0) + 1
                            body += data
                            if len(data):
                                tls.sendall(_h2_frame(8, 0, 1, len(data).to_bytes(4, "big")))
                            if flags & 1:
                                H2_STATS["flow_body"] = bytes(body)
                                done = True
                        else:
                            body += data
                            if flags & 1: done = True
                if path == "hpack" and not hpack_done:
                    hpack_done = True
                    H2_STATS["hpack_sent"] = 1
                    # 103 Early Hints: :status 103 (indexed name 8, incremental indexing -> dynamic 62)
                    hb103 = bytes([0x48]) + hp_str(b"103", True)
                    tls.sendall(_h2_frame(1, 4, 1, hb103))
                    # PUSH_PROMISE stream 2 (multiplexed push stream)
                    pp = (2).to_bytes(4, "big") + b"\x82\x87" + b"\x04" + hp_str(b"/pushed", False) + b"\x01" + hp_str(b"10.0.2.2:18451", False)
                    tls.sendall(_h2_frame(5, 4, 1, pp))
                    # Pushed response stream 2: x-pushed: yes incremental -> dynamic 62, shifts status to 63
                    hb2 = b"\x88" + bytes([0x40]) + hp_str(b"x-pushed", True) + hp_str(b"yes", True)
                    tls.sendall(_h2_frame(1, 4, 2, hb2))
                    tls.sendall(_h2_frame(0, 1, 2, b"PUSHED"))
                    # Final stream 1 HEADERS: dynamic name index 63 (:status), Huffman value 200
                    hb200 = bytes([0x0f, 0x30]) + hp_str(b"200", True)
                    tls.sendall(_h2_frame(1, 4, 1, hb200))
                    tls.sendall(_h2_frame(0, 0, 1, b"HPACK-"))
                    tls.sendall(_h2_frame(0, 1, 1, b"OK\n"))
                elif path == "flow" and not flow_done:
                    flow_done = True
                    tls.sendall(_h2_frame(1, 4, 1, b"\x88"))
                    tls.sendall(_h2_frame(0, 1, 1, b"FLOW-OK " + bytes(body) + b"\n"))
                # istemcinin SETTINGS ACK / WINDOW_UPDATE frame'lerini kisa sure topla
                try:
                    tls.settimeout(0.5)
                    while True:
                        fr = _rx_frame(tls)
                        if not fr: break
                        typ, flags, sid, pl = fr
                        if typ == 8:
                            H2_STATS["window_updates"] = H2_STATS.get("window_updates", 0) + 1
                        elif typ == 4 and (flags & 1):
                            H2_STATS["settings_ack"] = H2_STATS.get("settings_ack", 0) + 1
                except Exception:
                    pass
                tls.close()
            except Exception as e:
                print("H2ADVERR", repr(e), flush=True)
                try: c.close()
                except Exception: pass
        s.close()
    threading.Thread(target=run, daemon=True).start()

def main():
    if not os.path.exists(ISO): raise SystemExit("GUI ISO yok")
    os.makedirs("/tmp/opencode", exist_ok=True)
    body = b"charOS HTTPS OK: TLS1.2 RSA-AES128-GCM-SHA256\n"
    serve(18443, os.path.join(CERTS, "server.crt"), os.path.join(CERTS, "server.key"), body,
          "ECDHE-RSA-AES128-GCM-SHA256:@SECLEVEL=0")
    serve(18444, os.path.join(CERTS, "bad.crt"), os.path.join(CERTS, "bad.key"), body,
          "ECDHE-RSA-AES128-GCM-SHA256:@SECLEVEL=0")
    serve(18446, os.path.join(CERTS, "server.crt"), os.path.join(CERTS, "server.key"), body,
          "AES128-GCM-SHA256:@SECLEVEL=0")
    serve(18467, os.path.join(CERTS, "server.crt"), os.path.join(CERTS, "server.key"),
          b"TLS12-AES256-ECDHE-OK\n", "ECDHE-RSA-AES256-GCM-SHA384:@SECLEVEL=0")
    serve(18468, os.path.join(CERTS, "server.crt"), os.path.join(CERTS, "server.key"),
          b"TLS12-AES256-RSA-OK\n", "AES256-GCM-SHA384:@SECLEVEL=0")
    serve(18469, os.path.join(CERTS, "server.crt"), os.path.join(CERTS, "server.key"),
          b"TLS12-CHACHA20-OK\n", "ECDHE-RSA-CHACHA20-POLY1305:@SECLEVEL=0")
    serve(18470, os.path.join(CERTS, "ec-server.crt"), os.path.join(CERTS, "ec-server.key"),
          b"TLS12-ECDSA-AES128-OK\n", "ECDHE-ECDSA-AES128-GCM-SHA256:@SECLEVEL=0")
    serve(18471, os.path.join(CERTS, "ec-server.crt"), os.path.join(CERTS, "ec-server.key"),
          b"TLS12-ECDSA-CHACHA20-OK\n", "ECDHE-ECDSA-CHACHA20-POLY1305:@SECLEVEL=0")
    serve(18473, os.path.join(CERTS, "ec-server.crt"), os.path.join(CERTS, "ec-server.key"),
          b"TLS12-ECDSA-AES256-OK\n", "ECDHE-ECDSA-AES256-GCM-SHA384:@SECLEVEL=0")
    serve_tls13_ecdsa(18474, os.path.join(CERTS, "eku-server.crt"), os.path.join(CERTS, "server.key"),
                      b"EKU-SERVER-OK\n")
    serve_tls13_ecdsa(18475, os.path.join(CERTS, "eku-client.crt"), os.path.join(CERTS, "server.key"),
                      b"EKU-CLIENT-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18476, os.path.join(CERTS, "nc-good-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"NC-GOOD-OK\n")
    serve_tls13_ecdsa(18477, os.path.join(CERTS, "nc-bad-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"NC-BAD-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18478, os.path.join(CERTS, "ncel-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"NCEL-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18479, os.path.join(CERTS, "ncdns-good-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"NCDNS-GOOD-OK\n")
    serve_tls13_ecdsa(18480, os.path.join(CERTS, "ncdns-bad-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"NCDNS-BAD-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18481, os.path.join(CERTS, "ncdns-excl-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"NCDNS-EXCL-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18482, os.path.join(CERTS, "rsa-sha384-server.crt"), os.path.join(CERTS, "server.key"),
                      b"RSA-SHA384-CERT-OK\n")
    serve_tls13_ecdsa(18483, os.path.join(CERTS, "rsa-sha512-server.crt"), os.path.join(CERTS, "server.key"),
                      b"RSA-SHA512-CERT-OK\n")
    serve_tls13_ecdsa(18484, os.path.join(CERTS, "ecdsa-sha384-server.crt"), os.path.join(CERTS, "server.key"),
                      b"ECDSA-SHA384-CERT-OK\n")
    serve_tls13_ecdsa(18485, os.path.join(CERTS, "ecdsa-sha512-server.crt"), os.path.join(CERTS, "server.key"),
                      b"ECDSA-SHA512-CERT-OK\n")
    serve_tls13_ecdsa(18486, os.path.join(CERTS, "p384-ca-rsa-sha384.crt"), os.path.join(CERTS, "server.key"),
                      b"P384-CA-RSA-SHA384-OK\n")
    serve_tls13_ecdsa(18487, os.path.join(CERTS, "p384-ca-rsa-sha512.crt"), os.path.join(CERTS, "server.key"),
                      b"P384-CA-RSA-SHA512-OK\n")
    serve_tls13_ecdsa(18488, os.path.join(CERTS, "p384-ec-ca-leaf.crt"), os.path.join(CERTS, "p384-server.key"),
                      b"P384-LEAF-CV-OK\n")
    serve_tls13_ecdsa(18489, os.path.join(CERTS, "p384-full-leaf.crt"), os.path.join(CERTS, "p384-server.key"),
                      b"P384-FULL-CHAIN-OK\n")
    serve_tls13_ecdsa(18492, os.path.join(CERTS, "rsapss-sha256-server.crt"), os.path.join(CERTS, "server.key"),
                      b"RSAPSS-SHA256-CERT-OK\n")
    serve_tls13_ecdsa(18493, os.path.join(CERTS, "rsapss-sha384-server.crt"), os.path.join(CERTS, "server.key"),
                      b"RSAPSS-SHA384-CERT-OK\n")
    serve_tls13_ecdsa(18494, os.path.join(CERTS, "rsapss-sha512-server.crt"), os.path.join(CERTS, "server.key"),
                      b"RSAPSS-SHA512-CERT-OK\n")
    serve_tls13_ecdsa(18495, os.path.join(CERTS, "crl-good-server.crt"), os.path.join(CERTS, "server.key"),
                      b"CRL-GOOD-OK\n")
    serve_tls13_ecdsa(18496, os.path.join(CERTS, "crl-revoked-server.crt"), os.path.join(CERTS, "server.key"),
                      b"CRL-REVOKED-CERT-OK\n")
    serve_tls13_ecdsa(18497, os.path.join(CERTS, "cdp-good-server.crt"), os.path.join(CERTS, "server.key"),
                      b"CDP-GOOD-OK\n")
    serve_tls13_ecdsa(18498, os.path.join(CERTS, "cdp-revoked-server.crt"), os.path.join(CERTS, "server.key"),
                      b"CDP-REVOKED-CERT-OK\n")
    serve_tls13_ecdsa(18499, os.path.join(CERTS, "cdp-missing-server.crt"), os.path.join(CERTS, "server.key"),
                      b"CDP-MISSING-CERT-OK\n")
    serve_tls13_ecdsa(18512, os.path.join(CERTS, "cdp-good-server.crt"), os.path.join(CERTS, "server.key"),
                      b"DELTA-REVOKED-CERT-OK\n")
    serve_tls13_ecdsa(18503, os.path.join(CERTS, "p521-ca-rsa-sha512.crt"), os.path.join(CERTS, "server.key"),
                      b"P521-CA-RSA-SHA512-OK\n")
    serve_tls13_ecdsa(18504, os.path.join(CERTS, "p521-ec-ca-leaf.crt"), os.path.join(CERTS, "p521-server.key"),
                      b"P521-LEAF-CV-OK\n")
    serve_tls13_ecdsa(18505, os.path.join(CERTS, "p521-full-leaf.crt"), os.path.join(CERTS, "p521-server.key"),
                      b"P521-FULL-CHAIN-OK\n")
    serve_tls13_ecdsa(18506, os.path.join(CERTS, "ed448-ca-rsa.crt"), os.path.join(CERTS, "server.key"),
                      b"ED448-CA-RSA-OK\n")
    serve_tls13_ecdsa(18507, os.path.join(CERTS, "ed448-ec-ca-leaf.crt"), os.path.join(CERTS, "ed448-server.key"),
                      b"ED448-LEAF-CV-OK\n")
    serve_tls13_ecdsa(18508, os.path.join(CERTS, "ed448-full-leaf.crt"), os.path.join(CERTS, "ed448-server.key"),
                      b"ED448-FULL-CHAIN-OK\n")
    PSK_STATS = {"resumed": 0, "full": 0}
    def serve_psk_resume(port, cert, key):
        ss = socket.socket()
        ss.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        ss.bind(("127.0.0.1", port)); ss.listen(4); ss.settimeout(600)
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.minimum_version = ssl.TLSVersion.TLSv1_3
        ctx.maximum_version = ssl.TLSVersion.TLSv1_3
        ctx.set_alpn_protocols(["http/1.1"])
        ctx.load_cert_chain(cert, key)
        while True:
            try: c, _ = ss.accept()
            except Exception: return
            try:
                tls = ctx.wrap_socket(c, server_side=True)
                reused = bool(getattr(tls, "session_reused", False))
                tls.settimeout(10)
                head, _ = recv_req(tls)
                if reused:
                    PSK_STATS["resumed"] += 1
                    body = b"RESUMED-PSK-OK\n"
                    resp = (b"HTTP/1.1 200 OK\r\nContent-Length: " +
                            str(len(body)).encode() + b"\r\nConnection: close\r\n\r\n" + body)
                else:
                    PSK_STATS["full"] += 1
                    resp = (b"HTTP/1.1 302 Found\r\nLocation: /final\r\n"
                            b"Content-Length: 0\r\nConnection: close\r\n\r\n")
                tls.sendall(resp)
                tls.close()
            except Exception as e:
                print("PSKERR", repr(e), flush=True)
                try: c.close()
                except Exception: pass
    threading.Thread(target=serve_psk_resume,
                     args=(18515, os.path.join(CERTS, "crl-good-server.crt"),
                           os.path.join(CERTS, "server.key")), daemon=True).start()
    time.sleep(0.3)
    # Faz 4.38: ctypes libssl KeyUpdate sunuculari (18513=not_requested, 18514=requested)
    import ctypes as _ct, select as _sel
    _libssl = _ct.CDLL("libssl.so.3", use_errno=True)
    _libssl.TLS_server_method.restype = _ct.c_void_p
    _libssl.SSL_CTX_new.restype = _ct.c_void_p
    _libssl.SSL_CTX_new.argtypes = [_ct.c_void_p]
    _libssl.SSL_CTX_use_certificate_file.argtypes = [_ct.c_void_p, _ct.c_char_p, _ct.c_int]
    _libssl.SSL_CTX_use_PrivateKey_file.argtypes = [_ct.c_void_p, _ct.c_char_p, _ct.c_int]
    _libssl.SSL_new.restype = _ct.c_void_p
    _libssl.SSL_new.argtypes = [_ct.c_void_p]
    _libssl.SSL_set_fd.argtypes = [_ct.c_void_p, _ct.c_int]
    _libssl.SSL_accept.argtypes = [_ct.c_void_p]
    _libssl.SSL_read.argtypes = [_ct.c_void_p, _ct.c_void_p, _ct.c_int]
    _libssl.SSL_write.argtypes = [_ct.c_void_p, _ct.c_void_p, _ct.c_int]
    _libssl.SSL_key_update.argtypes = [_ct.c_void_p, _ct.c_int]
    _libssl.SSL_shutdown.argtypes = [_ct.c_void_p]
    _libssl.SSL_free.argtypes = [_ct.c_void_p]
    _libssl.SSL_CTX_free.argtypes = [_ct.c_void_p]
    _libssl.SSL_get_error.argtypes = [_ct.c_void_p, _ct.c_int]
    _libssl.SSL_get_error.restype = _ct.c_int
    def serve_keyupdate(port, mode, body):
        ctx = _libssl.SSL_CTX_new(_libssl.TLS_server_method())
        _libssl.SSL_CTX_use_certificate_file(ctx, os.path.join(CERTS, "crl-good-server.crt").encode(), 1)
        _libssl.SSL_CTX_use_PrivateKey_file(ctx, os.path.join(CERTS, "server.key").encode(), 1)
        ls = socket.socket(); ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        ls.bind(("127.0.0.1", port)); ls.listen(4); ls.settimeout(600)
        while True:
            try: conn, _ = ls.accept()
            except Exception: return
            conn.settimeout(30)
            sslobj = _libssl.SSL_new(ctx)
            _libssl.SSL_set_fd(sslobj, conn.fileno())
            r = _libssl.SSL_accept(sslobj)
            while r != 1 and _libssl.SSL_get_error(sslobj, r) in (2, 3):
                _sel.select([conn], [], [], 10)
                r = _libssl.SSL_accept(sslobj)
            if r != 1:
                _libssl.SSL_free(sslobj); conn.close(); continue
            _libssl.SSL_key_update(sslobj, mode)
            buf = b""
            while b"\r\n\r\n" not in buf:
                tmp = _ct.create_string_buffer(4096)
                n = _libssl.SSL_read(sslobj, tmp, 4096)
                while n <= 0 and _libssl.SSL_get_error(sslobj, n) in (2, 3):
                    _sel.select([conn], [], [], 10)
                    n = _libssl.SSL_read(sslobj, tmp, 4096)
                if n <= 0: break
                buf += tmp.raw[:n]
            resp = (b"HTTP/1.1 200 OK\r\nContent-Length: " + str(len(body)).encode() +
                    b"\r\nConnection: close\r\n\r\n" + body)
            flagged = _ct.create_string_buffer(resp, len(resp))
            _libssl.SSL_write(sslobj, flagged, len(resp))
            _libssl.SSL_shutdown(sslobj)
            _libssl.SSL_free(sslobj); conn.close()
    threading.Thread(target=serve_keyupdate, args=(18513, 0, b"KEYUPDATE-GOOD-OK\n"), daemon=True).start()
    threading.Thread(target=serve_keyupdate, args=(18514, 1, b"KEYUPDATE-REQ-OK\n"), daemon=True).start()
    time.sleep(0.3)
    CRL_HTTP = {"test": 0, "missing": 0}
    class CrlHandler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/test.crl":
                CRL_HTTP["test"] += 1
                data = open(os.path.join(CERTS, "crl-server.pem"), "rb").read()
                self.send_response(200)
                self.send_header("Content-Type", "application/pkix-crl")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
            else:
                CRL_HTTP["missing"] += 1
                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()
        def log_message(self, fmt, *args):
            pass
    crlhttpsrv = ThreadingHTTPServer(("127.0.0.1", 18080), CrlHandler)
    threading.Thread(target=crlhttpsrv.serve_forever, daemon=True).start()
    serve_stall(18454, os.path.join(CERTS, "server.crt"), os.path.join(CERTS, "server.key"))
    serve_h2(18448, os.path.join(CERTS, "server.crt"), os.path.join(CERTS, "server.key"))
    H2_STATS.clear()
    serve_h2_adv(18451, os.path.join(CERTS, "server.crt"), os.path.join(CERTS, "server.key"))
    ecdsa_body = b"ECDSA13-OK: TLS1.3 ECDSA P-256\n"
    serve_tls13_ecdsa(18449, os.path.join(CERTS, "ec-server.crt"), os.path.join(CERTS, "ec-server.key"), ecdsa_body)
    ed_body = b"ED25519-13-OK: TLS1.3 Ed25519\n"
    serve_tls13_ecdsa(18450, os.path.join(CERTS, "ed-server.crt"), os.path.join(CERTS, "ed-server.key"), ed_body)
    serve_tls13_ecdsa(18455, os.path.join(CERTS, "ec-ca-server.crt"), os.path.join(CERTS, "server.key"),
                      b"EC-CA-LEAF-OK: ECDSA CA\n")
    serve_tls13_ecdsa(18456, os.path.join(CERTS, "ed-ca-server.crt"), os.path.join(CERTS, "server.key"),
                      b"ED-CA-LEAF-OK: Ed25519 CA\n")
    serve_tls13_ecdsa(18457, os.path.join(CERTS, "chain-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"CHAIN-LEAF-OK: RSA root -> EC inter -> leaf\n")
    serve_tls13_ecdsa(18458, os.path.join(CERTS, "chain-leaf.crt"), os.path.join(CERTS, "server.key"),
                      b"SHOULD-NOT-VERIFY\n")
    serve(18459, os.path.join(CERTS, "ec-ca-server.crt"), os.path.join(CERTS, "server.key"),
          b"EC-CA-TLS12-OK\n", "ECDHE-RSA-AES128-GCM-SHA256:@SECLEVEL=0")
    serve_tls13_ecdsa(18460, os.path.join(CERTS, "san-only.crt"), os.path.join(CERTS, "server.key"),
                      b"SAN-ONLY-OK: CN farkli SAN IP dogru\n")
    serve_tls13_ecdsa(18461, os.path.join(CERTS, "san-wrong.crt"), os.path.join(CERTS, "server.key"),
                      b"SAN-WRONG-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18462, os.path.join(CERTS, "expired.crt"), os.path.join(CERTS, "server.key"),
                      b"EXPIRED-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18463, os.path.join(CERTS, "notyet.crt"), os.path.join(CERTS, "server.key"),
                      b"NOTYET-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18464, os.path.join(CERTS, "bad-inter-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"BAD-INTER-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18465, os.path.join(CERTS, "nokey-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"NOKEY-SHOULD-NOT-VERIFY\n")
    serve_tls13_ecdsa(18466, os.path.join(CERTS, "pathlen-bundle.crt"), os.path.join(CERTS, "server.key"),
                      b"PATHLEN-SHOULD-NOT-VERIFY\n")
    tls13srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18447",
        "-cert", os.path.join(CERTS, "server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.3", "-max_protocol", "TLSv1.3",
        "-ciphersuites", "TLS_AES_128_GCM_SHA256",
        "-cipher", "DEFAULT@SECLEVEL=0", "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    chacha13srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18452",
        "-cert", os.path.join(CERTS, "server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.3", "-max_protocol", "TLSv1.3",
        "-ciphersuites", "TLS_CHACHA20_POLY1305_SHA256",
        "-cipher", "DEFAULT@SECLEVEL=0", "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    aes25613srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18453",
        "-cert", os.path.join(CERTS, "server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.3", "-max_protocol", "TLSv1.3",
        "-ciphersuites", "TLS_AES_256_GCM_SHA384",
        "-cipher", "DEFAULT@SECLEVEL=0", "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    pss384srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18490",
        "-cert", os.path.join(CERTS, "server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.3", "-max_protocol", "TLSv1.3",
        "-ciphersuites", "TLS_AES_256_GCM_SHA384",
        "-sigalgs", "RSA-PSS+SHA384", "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    pss512srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18491",
        "-cert", os.path.join(CERTS, "server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.3", "-max_protocol", "TLSv1.3",
        "-ciphersuites", "TLS_AES_256_GCM_SHA384",
        "-sigalgs", "RSA-PSS+SHA512", "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    ocsp_trace_path = "/tmp/opencode/ocsp-staple-good.log"
    ocsp_trace = open(ocsp_trace_path, "wb")
    ocsp_good_srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18500",
        "-cert", os.path.join(CERTS, "crl-good-server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.3", "-max_protocol", "TLSv1.3",
        "-ciphersuites", "TLS_AES_256_GCM_SHA384",
        "-status_file", os.path.join(CERTS, "ocsp-good.der"),
        "-trace", "-www", "-naccept", "4"],
        stdout=ocsp_trace, stderr=subprocess.STDOUT)
    ocsp_revoked_srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18501",
        "-cert", os.path.join(CERTS, "crl-revoked-server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.3", "-max_protocol", "TLSv1.3",
        "-ciphersuites", "TLS_AES_256_GCM_SHA384",
        "-status_file", os.path.join(CERTS, "ocsp-revoked.der"),
        "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    ocsp_wrong_srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18502",
        "-cert", os.path.join(CERTS, "crl-good-server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.3", "-max_protocol", "TLSv1.3",
        "-ciphersuites", "TLS_AES_256_GCM_SHA384",
        "-status_file", os.path.join(CERTS, "ocsp-wrongsigner.der"),
        "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    ocsp12_trace_path = "/tmp/opencode/ocsp12-staple-good.log"
    ocsp12_trace = open(ocsp12_trace_path, "wb")
    ocsp12_good_srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18509",
        "-cert", os.path.join(CERTS, "crl-good-server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.2", "-max_protocol", "TLSv1.2",
        "-cipher", "ECDHE-RSA-AES128-GCM-SHA256:@SECLEVEL=0",
        "-status_file", os.path.join(CERTS, "ocsp-good.der"),
        "-trace", "-www", "-naccept", "4"],
        stdout=ocsp12_trace, stderr=subprocess.STDOUT)
    ocsp12_revoked_srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18510",
        "-cert", os.path.join(CERTS, "crl-revoked-server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.2", "-max_protocol", "TLSv1.2",
        "-cipher", "ECDHE-RSA-AES128-GCM-SHA256:@SECLEVEL=0",
        "-status_file", os.path.join(CERTS, "ocsp-revoked.der"),
        "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    ocsp12_wrong_srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18511",
        "-cert", os.path.join(CERTS, "crl-good-server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.2", "-max_protocol", "TLSv1.2",
        "-cipher", "ECDHE-RSA-AES128-GCM-SHA256:@SECLEVEL=0",
        "-status_file", os.path.join(CERTS, "ocsp-wrongsigner.der"),
        "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    rsa384srv = subprocess.Popen([
        "openssl", "s_server", "-accept", "18472",
        "-cert", os.path.join(CERTS, "server.crt"),
        "-key", os.path.join(CERTS, "server.key"),
        "-min_protocol", "TLSv1.2", "-max_protocol", "TLSv1.2",
        "-cipher", "ECDHE-RSA-AES256-GCM-SHA384:@SECLEVEL=0",
        "-sigalgs", "RSA+SHA384", "-www", "-naccept", "4"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.3)
    if os.path.exists(QMP): os.unlink(QMP)
    shutil.copyfile(OVMF_VARS, VARS)
    open(SER, "w").close()
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = (os.path.join(QROOT, "usr/lib/x86_64-linux-gnu") + ":" +
                              os.path.join(QROOT, "lib/x86_64-linux-gnu") + ":" +
                              env.get("LD_LIBRARY_PATH", ""))
    args = [QEMU, "-L", os.path.join(QROOT, "usr/share/qemu"), "-cpu", "host",
            "-smp", "2", "-m", "512", "-machine", "pc",
            "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
            "-drive", f"if=pflash,format=raw,file={VARS}",
            "-cdrom", ISO,
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-serial", f"file:{SER}", "-display", "none", "-no-reboot",
            "-qmp", f"unix:{QMP},server=on,wait=off"]
    if os.access("/dev/kvm", os.W_OK): args += ["-enable-kvm"]
    proc = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    q = None; checks = 0; fails = 0
    def check(name, cond, detail=""):
        nonlocal checks, fails
        checks += 1
        if cond: print("PASS", name)
        else: print("FAIL", name, detail); fails += 1
    try:
        for _ in range(200):
            if os.path.exists(QMP):
                try: q = QMPClient(QMP); break
                except OSError: pass
            time.sleep(0.05)
        if not q: raise SystemExit("QMP soketine baglanilamadi")
        deadline = time.time() + 80
        while time.time() < deadline:
            txt = read_ser()
            if b"[I3] compositor ready" in txt: break
            if b"TRAP" in txt: break
            time.sleep(0.1)
        txt = read_ser()
        check("syscall tablosu 136/136", b"syscall table 136/136 [PASS]" in txt)
        check("GUI e1000 ag hazir", b"GUI network e1000 ready" in txt, txt[-800:])
        t = T(q)
        def wait_new(pat, needle=None, timeout=25.0):
            base = read_ser().count(pat)
            end = time.time() + timeout
            while time.time() < end:
                txt = read_ser()
                if txt.count(pat) > base and (needle is None or needle in txt): return txt
                if b"TRAP" in txt: break
                time.sleep(0.08)
            return read_ser()
        def wait_seen(needle, timeout=25.0):
            end = time.time() + timeout
            txt = read_ser()
            while time.time() < end:
                if needle in txt: return txt
                if b"TRAP" in txt: break
                time.sleep(0.05)
                txt = read_ser()
            return txt
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --version")
        txt = wait_log(b"[CURL] wcurl64 1.0", 20, 1)
        check("curl --version ozellik raporu",
              b"[CURL] wcurl64 1.0" in txt and
              b"ECDHE-RSA" in txt and b"RSA-AES128-GCM-SHA256" in txt and
              b"ECDSA-P256" in txt and b"Ed25519" in txt and
              b"ChaCha20-Poly1305" in txt and b"AES256-GCM-SHA384" in txt and
              b"TLS1.2-AES256-GCM-SHA384" in txt and b"TLS1.2-CHACHA20-POLY1305" in txt and
              b"TLS1.2-ECDHE-ECDSA/RSA-SHA384" in txt and
              b"HPACK-Huffman" in txt and b"flow-control" in txt and
              b"POST" in txt and b"redirect" in txt and
              b"cookie" in txt and b"max-time" in txt and b"gzip" in txt, txt[-1000:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18443/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", body)
        check("HTTPS GET (TLS1.2 ECDHE-RSA-AES128-GCM + CA/X.509)",
              b"[CURL] HTTPS OK status=200" in txt and body in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf -X POST -d ad=charos -H x-test:abc https://10.0.2.2:18443/echo")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"ECHO POST body=ad=charos x-test=abc")
        check("HTTPS POST + ozel baslik + govde",
              b"ECHO POST body=ad=charos x-test=abc" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf -L https://10.0.2.2:18443/redirect")
        txt = wait_new(b"[CURL] HTTPS OK status=200", body)
        check("HTTP 302 Location yonlendirme takibi (-L)",
              b"[CURL] HTTPS OK status=200" in txt and body in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18443/chunked")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"charOS chunked")
        check("TLS ALPN http/1.1 + HTTP chunked cozumleme",
              b"charOS chunked" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --fail https://10.0.2.2:18443/missing")
        txt = wait_new(b"[CURL] HTTP FAIL status=404")
        check("HTTP 404 --fail hata durumu",
              b"[CURL] HTTP FAIL status=404" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18446/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", body)
        check("TLS1.2 RSA-AES128-GCM fallback (ECDHE olmadan)",
              b"[CURL] HTTPS OK status=200" in txt and body in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18467/")
        txt = wait_seen(b"TLS12-AES256-ECDHE-OK")
        check("TLS 1.2 ECDHE-RSA-AES256-GCM-SHA384 (SHA-384 PRF + AES-256-GCM)",
              b"[CURL] HTTPS OK status=200" in txt and b"TLS12-AES256-ECDHE-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18468/")
        txt = wait_seen(b"TLS12-AES256-RSA-OK")
        check("TLS 1.2 RSA-AES256-GCM-SHA384 (SHA-384 PRF + AES-256-GCM)",
              b"[CURL] HTTPS OK status=200" in txt and b"TLS12-AES256-RSA-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18469/")
        txt = wait_seen(b"TLS12-CHACHA20-OK")
        check("TLS 1.2 ECDHE-RSA-CHACHA20-POLY1305-SHA256 (RFC7905 nonce)",
              b"[CURL] HTTPS OK status=200" in txt and b"TLS12-CHACHA20-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18470/")
        txt = wait_seen(b"TLS12-ECDSA-AES128-OK")
        check("TLS 1.2 ECDHE-ECDSA-AES128-GCM-SHA256 (P-256 leaf auth)",
              b"[CURL] HTTPS OK status=200" in txt and b"TLS12-ECDSA-AES128-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18471/")
        txt = wait_seen(b"TLS12-ECDSA-CHACHA20-OK")
        check("TLS 1.2 ECDHE-ECDSA-CHACHA20-POLY1305 (P-256 leaf auth)",
              b"[CURL] HTTPS OK status=200" in txt and b"TLS12-ECDSA-CHACHA20-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18473/")
        txt = wait_seen(b"TLS12-ECDSA-AES256-OK")
        check("TLS 1.2 ECDHE-ECDSA-AES256-GCM-SHA384 (ecdsa_secp256r1_sha384)",
              b"[CURL] HTTPS OK status=200" in txt and b"TLS12-ECDSA-AES256-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18472/")
        txt = wait_seen(b"Cipher    : ECDHE-RSA-AES256-GCM-SHA384")
        check("TLS 1.2 ECDHE-RSA-AES256-GCM-SHA384 rsa_pkcs1_sha384 SKE",
              b"[CURL] HTTPS OK status=200" in txt and b"Cipher    : ECDHE-RSA-AES256-GCM-SHA384" in txt, txt[-1800:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18447/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"<HTML>")
        check("TLS 1.3 (X25519 + AES128-GCM-SHA256 + RSA-PSS CertificateVerify)",
              b"[CURL] HTTPS OK status=200" in txt and b"<HTML>" in txt, txt[-1500:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18452/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"Cipher    : TLS_CHACHA20_POLY1305_SHA256")
        check("TLS 1.3 ChaCha20-Poly1305-SHA256 + X25519 + RSA-PSS",
              b"[CURL] HTTPS OK status=200" in txt and
              b"Cipher    : TLS_CHACHA20_POLY1305_SHA256" in txt, txt[-1500:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18453/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"Cipher    : TLS_AES_256_GCM_SHA384")
        check("TLS 1.3 AES-256-GCM-SHA384 + X25519 + RSA-PSS",
              b"[CURL] HTTPS OK status=200" in txt and
              b"Cipher    : TLS_AES_256_GCM_SHA384" in txt, txt[-1500:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18490/")
        txt = wait_seen(b"Shared Signature Algorithms: RSA-PSS+SHA384")
        check("TLS 1.3 RSA-PSS-SHA384 CertificateVerify",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and
              b"Shared Signature Algorithms: RSA-PSS+SHA384" in txt, txt[-1500:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18491/")
        txt = wait_seen(b"Shared Signature Algorithms: RSA-PSS+SHA512")
        check("TLS 1.3 RSA-PSS-SHA512 CertificateVerify",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and
              b"Shared Signature Algorithms: RSA-PSS+SHA512" in txt, txt[-1500:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18449/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"ECDSA13-OK")
        check("TLS 1.3 ECDSA P-256 sertifika + ecdsa_secp256r1_sha256 CertificateVerify",
              b"[CURL] HTTPS OK status=200" in txt and b"ECDSA13-OK" in txt, txt[-1500:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18450/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"ED25519-13-OK")
        check("TLS 1.3 Ed25519 sertifika + ed25519 CertificateVerify",
              b"[CURL] HTTPS OK status=200" in txt and b"ED25519-13-OK" in txt, txt[-1500:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --http2 https://10.0.2.2:18448/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"HTTP2-OK")
        check("HTTP/2 (ALPN h2) GET + HEADERS/DATA frame",
              b"HTTP2-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --http2 -X POST -d h2body https://10.0.2.2:18448/echo")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"HTTP2-OK h2body")
        check("HTTP/2 POST + DATA frame govdesi",
              b"HTTP2-OK h2body" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --http2 https://10.0.2.2:18451/hpack")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"HPACK-OK")
        time.sleep(0.6)
        check("HTTP/2 HPACK Huffman + dinamik tablo + PUSH_PROMISE/multiplexing",
              b"[CURL] HTTPS OK status=200" in txt and b"HPACK-OK" in txt and
              b"PUSHED" not in txt and H2_STATS.get("hpack_sent") == 1 and
              H2_STATS.get("window_updates", 0) >= 1, txt[-1600:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --http2 -X POST -d flow123 https://10.0.2.2:18451/flow")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"FLOW-OK flow123")
        time.sleep(0.5)
        check("HTTP/2 akis kontrolu (INITIAL_WINDOW_SIZE=1 + WINDOW_UPDATE + parcali DATA)",
              b"FLOW-OK flow123" in txt and H2_STATS.get("flow_frames") == 7 and
              H2_STATS.get("flow_body") == b"flow123" and
              H2_STATS.get("settings_ack", 0) >= 1 and
              H2_STATS.get("window_updates", 0) >= 1, txt[-1600:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --cookie-jar /tmp/cj.txt https://10.0.2.2:18443/setcookie")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"COOKIE-SET")
        check("cookie jar kaydetme (Set-Cookie -> /tmp/cj.txt)",
              b"[CURL] HTTPS OK status=200" in txt and b"COOKIE-SET" in txt, txt[-1500:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf -b /tmp/cj.txt https://10.0.2.2:18443/getcookie")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"COOKIE-ECHO sid=abc123; theme=dark")
        check("cookie jar yukleme + Cookie istek basligi",
              b"COOKIE-ECHO sid=abc123; theme=dark" in txt, txt[-1500:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf -L https://10.0.2.2:18443/cookie-redirect")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"COOKIE-ECHO hop=one")
        check("Set-Cookie + 302 yonlendirme sonrasi cerez aktarimi (-L)",
              b"COOKIE-ECHO hop=one" in txt, txt[-1500:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf -b lit=7 https://10.0.2.2:18443/getcookie")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"COOKIE-ECHO lit=7")
        check("literal cookie verisi (-b ad=deger)",
              b"COOKIE-ECHO lit=7" in txt, txt[-1500:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --compressed https://10.0.2.2:18443/gzip")
        txt = wait_new(b"[CURL] HTTPS OK status=200", GZIP_BODY)
        check("gzip Content-Encoding inflate (--compressed + Accept-Encoding: gzip)",
              b"[CURL] HTTPS OK status=200" in txt and GZIP_BODY in txt, txt[-1800:])
        t0 = time.time()
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --max-time 2 https://10.0.2.2:18454/")
        txt = wait_new(b"[CURL] FAIL code=-13", timeout=15.0)
        dt = time.time() - t0
        check("--max-time 2 zaman asimi (code=-13, poll tabanli)",
              b"[CURL] FAIL code=-13" in txt and dt < 9.0,
              f"dt={dt:.2f} " + repr(txt[-800:]))
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18455/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"EC-CA-LEAF-OK")
        check("TLS 1.3 ECDSA P-256 CA ile imzali yaprak sertifika",
              b"[CURL] HTTPS OK status=200" in txt and b"EC-CA-LEAF-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18456/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"ED-CA-LEAF-OK")
        check("TLS 1.3 Ed25519 CA ile imzali yaprak sertifika",
              b"[CURL] HTTPS OK status=200" in txt and b"ED-CA-LEAF-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18457/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"CHAIN-LEAF-OK")
        check("TLS 1.3 tam sertifika zinciri (RSA kok -> EC ara -> RSA yaprak)",
              b"[CURL] HTTPS OK status=200" in txt and b"CHAIN-LEAF-OK" in txt, txt[-1600:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18459/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"EC-CA-TLS12-OK")
        check("TLS 1.2 ECDSA CA ile imzali yaprak sertifika",
              b"[CURL] HTTPS OK status=200" in txt and b"EC-CA-TLS12-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18458/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18458/"
        txt = wait_seen(want)
        check("eksik ara sertifika zinciri reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/ec-ca.pem https://10.0.2.2:18455/")
        txt = wait_new(b"[CURL] HTTPS OK status=200", b"EC-CA-LEAF-OK")
        check("--ca EC-only PEM tek kok CA yukleme",
              b"[CURL] HTTPS OK status=200" in txt and b"EC-CA-LEAF-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/ec-ca.pem https://10.0.2.2:18443/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18443/"
        txt = wait_seen(want)
        check("--ca EC-only PEM RSA kok zincirini reddeder", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18460/")
        txt = wait_seen(b"SAN-ONLY-OK")
        check("SAN IP eslesmesi (CN farkli olsa da kabul)",
              b"[CURL] HTTPS OK status=200" in txt and b"SAN-ONLY-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18461/")
        want = b"[CURL] FAIL code=-15 url=https://10.0.2.2:18461/"
        txt = wait_seen(want)
        check("SAN IP uyusmazligi CN dogru olsa da reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18462/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18462/"
        txt = wait_seen(want)
        check("suresi dolmus sertifika reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18463/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18463/"
        txt = wait_seen(want)
        check("henuz gecerli olmayan sertifika reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18464/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18464/"
        txt = wait_seen(want)
        check("CA:FALSE ara sertifika reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18465/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18465/"
        txt = wait_seen(want)
        check("keyCertSign olmayan ara sertifika reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18466/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18466/"
        txt = wait_seen(want)
        check("pathLen:0 ihlali reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18474/")
        txt = wait_seen(b"EKU-SERVER-OK")
        check("EKU serverAuth sertifika kabul edilir",
              b"[CURL] HTTPS OK status=200" in txt and b"EKU-SERVER-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18475/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18475/"
        txt = wait_seen(want)
        check("EKU clientAuth-only sertifika reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18476/")
        txt = wait_seen(b"NC-GOOD-OK")
        check("nameConstraints permitted IP altinda yaprak kabul edilir",
              b"[CURL] HTTPS OK status=200" in txt and b"NC-GOOD-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18477/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18477/"
        txt = wait_seen(want)
        check("nameConstraints permitted disi IP reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18478/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18478/"
        txt = wait_seen(want)
        check("nameConstraints excluded IP reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18479/")
        txt = wait_seen(b"NCDNS-GOOD-OK")
        check("nameConstraints permitted DNS altinda yaprak kabul edilir",
              b"[CURL] HTTPS OK status=200" in txt and b"NCDNS-GOOD-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18480/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18480/"
        txt = wait_seen(want)
        check("nameConstraints permitted disi DNS reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18481/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18481/"
        txt = wait_seen(want)
        check("nameConstraints excluded DNS reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18482/")
        txt = wait_seen(b"RSA-SHA384-CERT-OK")
        check("RSA-SHA384 sertifika imzasi kabul edilir",
              b"[CURL] HTTPS OK status=200" in txt and b"RSA-SHA384-CERT-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18483/")
        txt = wait_seen(b"RSA-SHA512-CERT-OK")
        check("RSA-SHA512 sertifika imzasi kabul edilir",
              b"[CURL] HTTPS OK status=200" in txt and b"RSA-SHA512-CERT-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18484/")
        txt = wait_seen(b"ECDSA-SHA384-CERT-OK")
        check("ECDSA P-256 SHA384 sertifika imzasi kabul edilir",
              b"[CURL] HTTPS OK status=200" in txt and b"ECDSA-SHA384-CERT-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18485/")
        txt = wait_seen(b"ECDSA-SHA512-CERT-OK")
        check("ECDSA P-256 SHA512 sertifika imzasi kabul edilir",
              b"[CURL] HTTPS OK status=200" in txt and b"ECDSA-SHA512-CERT-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/p384-ca.pem https://10.0.2.2:18486/")
        txt = wait_seen(b"P384-CA-RSA-SHA384-OK")
        check("P-384 CA + ECDSA-SHA384 sertifika imzasi (RSA leaf)",
              b"[CURL] HTTPS OK status=200" in txt and b"P384-CA-RSA-SHA384-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/p384-ca.pem https://10.0.2.2:18487/")
        txt = wait_seen(b"P384-CA-RSA-SHA512-OK")
        check("P-384 CA + ECDSA-SHA512 sertifika imzasi (RSA leaf)",
              b"[CURL] HTTPS OK status=200" in txt and b"P384-CA-RSA-SHA512-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/ec-ca.pem https://10.0.2.2:18488/")
        txt = wait_seen(b"P384-LEAF-CV-OK")
        check("TLS 1.3 ECDSA P-384 CertificateVerify (ecdsa_secp384r1_sha384)",
              b"[CURL] HTTPS OK status=200" in txt and b"P384-LEAF-CV-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/p384-ca.pem https://10.0.2.2:18489/")
        txt = wait_seen(b"P384-FULL-CHAIN-OK")
        check("P-384 kok -> P-384 yaprak tam zincir + CertificateVerify",
              b"[CURL] HTTPS OK status=200" in txt and b"P384-FULL-CHAIN-OK" in txt, txt[-1400:])
        for port, marker, label in [
            (18492, b"RSAPSS-SHA256-CERT-OK", "X.509 RSASSA-PSS SHA256 sertifika imzasi"),
            (18493, b"RSAPSS-SHA384-CERT-OK", "X.509 RSASSA-PSS SHA384 sertifika imzasi"),
            (18494, b"RSAPSS-SHA512-CERT-OK", "X.509 RSASSA-PSS SHA512 sertifika imzasi"),
        ]:
            ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
            t.cmd(f"exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:{port}/")
            txt = wait_seen(marker, timeout=8.0)
            check(label, txt.count(b"[CURL] HTTPS OK status=200") > ok0 and marker in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18496/")
        txt = wait_seen(b"CRL-REVOKED-CERT-OK", timeout=5.0)
        check("CRL verilmeden revoked sertifika kabul edilir (revocation opsiyonel)",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"CRL-REVOKED-CERT-OK" in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --crl /boot/apps/test-crl.pem https://10.0.2.2:18495/")
        txt = wait_seen(b"CRL-GOOD-OK", timeout=5.0)
        check("CRL ile revoked olmayan sertifika kabul edilir",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"CRL-GOOD-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --crl /boot/apps/test-crl.pem https://10.0.2.2:18496/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18496/"
        txt = wait_seen(want, timeout=5.0)
        check("CRL ile revoked sertifika reddedilir", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --crl /boot/apps/ec-ca.pem https://10.0.2.2:18495/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18495/"
        txt = wait_seen(want, timeout=5.0)
        check("gecersiz CRL dosyasi reddedilir (fail-closed)", want in txt, txt[-1200:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        hits0 = CRL_HTTP["test"]
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18497/")
        txt = wait_seen(b"CDP-GOOD-OK", timeout=5.0)
        check("CDP otomatik CRL indirme + iyi sertifika kabulu",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"CDP-GOOD-OK" in txt and
              CRL_HTTP["test"] > hits0, txt[-1400:])
        hits0 = CRL_HTTP["test"]
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18498/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18498/"
        txt = wait_seen(want, timeout=5.0)
        check("CDP otomatik CRL indirme + revoked reddi",
              want in txt and CRL_HTTP["test"] > hits0, txt[-1200:])
        hits0 = CRL_HTTP["missing"]
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18499/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18499/"
        txt = wait_seen(want, timeout=5.0)
        check("CDP CRL indirilemezse fail-closed",
              want in txt and CRL_HTTP["missing"] > hits0, txt[-1200:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18500/")
        end = time.time() + 5.0
        txt = read_ser(); traced = False
        while time.time() < end:
            txt = read_ser()
            if txt.count(b"[CURL] HTTPS OK status=200") > ok0:
                try:
                    traced = b"status_request(5)" in open(ocsp_trace_path, "rb").read()
                except Exception:
                    traced = False
                if traced: break
            if b"TRAP" in txt: break
            time.sleep(0.05)
        check("TLS 1.3 OCSP stapling iyi durum kabul",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and traced, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18501/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18501/"
        txt = wait_seen(want, timeout=5.0)
        check("TLS 1.3 OCSP stapling revoked reddi", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18502/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18502/"
        txt = wait_seen(want, timeout=5.0)
        check("TLS 1.3 OCSP stapling yanlis imza fail-closed", want in txt, txt[-1200:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/p521-ca.pem https://10.0.2.2:18503/")
        txt = wait_seen(b"P521-CA-RSA-SHA512-OK", timeout=5.0)
        check("P-521 CA + ECDSA-SHA512 sertifika imzasi (RSA leaf)",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"P521-CA-RSA-SHA512-OK" in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/ec-ca.pem https://10.0.2.2:18504/")
        txt = wait_seen(b"P521-LEAF-CV-OK", timeout=5.0)
        check("TLS 1.3 ECDSA P-521 CertificateVerify (ecdsa_secp521r1_sha512)",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"P521-LEAF-CV-OK" in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/p521-ca.pem https://10.0.2.2:18505/")
        txt = wait_seen(b"P521-FULL-CHAIN-OK", timeout=5.0)
        check("P-521 kok -> P-521 yaprak tam zincir + CertificateVerify",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"P521-FULL-CHAIN-OK" in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/ed448-ca.pem https://10.0.2.2:18506/")
        txt = wait_seen(b"ED448-CA-RSA-OK", timeout=5.0)
        check("Ed448 CA sertifika imzasi (RSA leaf)",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"ED448-CA-RSA-OK" in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/ec-ca.pem https://10.0.2.2:18507/")
        txt = wait_seen(b"ED448-LEAF-CV-OK", timeout=5.0)
        check("TLS 1.3 Ed448 CertificateVerify (0x0808)",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"ED448-LEAF-CV-OK" in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --ca /boot/apps/ed448-ca.pem https://10.0.2.2:18508/")
        txt = wait_seen(b"ED448-FULL-CHAIN-OK", timeout=5.0)
        check("Ed448 kok -> Ed448 yaprak tam zincir + CertificateVerify",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"ED448-FULL-CHAIN-OK" in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18509/")
        end = time.time() + 5.0
        txt = read_ser(); traced = False
        while time.time() < end:
            txt = read_ser()
            if txt.count(b"[CURL] HTTPS OK status=200") > ok0:
                try:
                    traced = b"CertificateStatus" in open(ocsp12_trace_path, "rb").read()
                except Exception:
                    traced = False
                if traced: break
            if b"TRAP" in txt: break
            time.sleep(0.05)
        check("TLS 1.2 OCSP stapling iyi durum kabul",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and traced, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18510/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18510/"
        txt = wait_seen(want, timeout=5.0)
        check("TLS 1.2 OCSP stapling revoked reddi", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18511/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18511/"
        txt = wait_seen(want, timeout=5.0)
        check("TLS 1.2 OCSP stapling yanlis imza fail-closed", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --crl /boot/apps/test-crl-delta-bundle.pem https://10.0.2.2:18512/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18512/"
        txt = wait_seen(want, timeout=5.0)
        check("delta CRL bundle ile revoked sertifika reddedilir", want in txt, txt[-1200:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --crl /boot/apps/test-crl-delta-bundle.pem https://10.0.2.2:18499/")
        txt = wait_seen(b"CDP-MISSING-CERT-OK", timeout=5.0)
        check("delta CRL bundle ile revoked olmayan sertifika kabul edilir",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"CDP-MISSING-CERT-OK" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --crl-delta /boot/apps/test-crl-delta.pem https://10.0.2.2:18512/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18512/"
        txt = wait_seen(want, timeout=5.0)
        check("delta CRL tek basina (base yok) fail-closed", want in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf --crl /boot/apps/test-crl.pem --crl-delta /boot/apps/test-crl-delta.pem https://10.0.2.2:18512/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18512/"
        txt = wait_seen(want, timeout=5.0)
        check("acik base+delta CRL cifti ile revoked reddedilir", want in txt, txt[-1200:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18513/")
        txt = wait_seen(b"KEYUPDATE-GOOD-OK", timeout=8.0)
        check("TLS 1.3 KeyUpdate (not_requested) sonrasi yanit okunur",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"KEYUPDATE-GOOD-OK" in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18514/")
        txt = wait_seen(b"KEYUPDATE-REQ-OK", timeout=8.0)
        check("TLS 1.3 KeyUpdate (requested) yanit + anahtar rotasyonu",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"KEYUPDATE-REQ-OK" in txt, txt[-1400:])
        ok0 = read_ser().count(b"[CURL] HTTPS OK status=200")
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf -L https://10.0.2.2:18515/")
        end = time.time() + 8.0
        txt = read_ser()
        while time.time() < end:
            txt = read_ser()
            if txt.count(b"[CURL] HTTPS OK status=200") > ok0 and PSK_STATS.get("resumed", 0) >= 1:
                break
            if b"TRAP" in txt: break
            time.sleep(0.05)
        check("TLS 1.3 PSK resumption (302 sonrasi resumed baglanti)",
              txt.count(b"[CURL] HTTPS OK status=200") > ok0 and b"RESUMED-PSK-OK" in txt and
              PSK_STATS.get("resumed", 0) >= 1 and PSK_STATS.get("full", 0) >= 1, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wcurl64dyn.elf https://10.0.2.2:18444/")
        want = b"[CURL] FAIL code=-14 url=https://10.0.2.2:18444/"
        txt2 = wait_seen(want)
        check("guvenilmeyen sertifika reddi", want in txt2, txt2[-800:])
        print(f"toplam kontrol: {checks}, hata: {fails}")
        if fails: raise SystemExit(1)
        print("SONUC: HTTPS QMP TEST PASS")
    finally:
        if q: q.close()
        try: tls13srv.terminate(); tls13srv.wait(timeout=2)
        except Exception:
            try: tls13srv.kill()
            except Exception: pass
        try: chacha13srv.terminate(); chacha13srv.wait(timeout=2)
        except Exception:
            try: chacha13srv.kill()
            except Exception: pass
        try: aes25613srv.terminate(); aes25613srv.wait(timeout=2)
        except Exception:
            try: aes25613srv.kill()
            except Exception: pass
        try: pss384srv.terminate(); pss384srv.wait(timeout=2)
        except Exception:
            try: pss384srv.kill()
            except Exception: pass
        try: pss512srv.terminate(); pss512srv.wait(timeout=2)
        except Exception:
            try: pss512srv.kill()
            except Exception: pass
        try: rsa384srv.terminate(); rsa384srv.wait(timeout=2)
        except Exception:
            try: rsa384srv.kill()
            except Exception: pass
        try: crlhttpsrv.shutdown(); crlhttpsrv.server_close()
        except Exception: pass
        try: ocsp_good_srv.terminate(); ocsp_good_srv.wait(timeout=2)
        except Exception:
            try: ocsp_good_srv.kill()
            except Exception: pass
        try: ocsp_revoked_srv.terminate(); ocsp_revoked_srv.wait(timeout=2)
        except Exception:
            try: ocsp_revoked_srv.kill()
            except Exception: pass
        try: ocsp_wrong_srv.terminate(); ocsp_wrong_srv.wait(timeout=2)
        except Exception:
            try: ocsp_wrong_srv.kill()
            except Exception: pass
        try: ocsp_trace.close()
        except Exception: pass
        try: ocsp12_good_srv.terminate(); ocsp12_good_srv.wait(timeout=2)
        except Exception:
            try: ocsp12_good_srv.kill()
            except Exception: pass
        try: ocsp12_revoked_srv.terminate(); ocsp12_revoked_srv.wait(timeout=2)
        except Exception:
            try: ocsp12_revoked_srv.kill()
            except Exception: pass
        try: ocsp12_wrong_srv.terminate(); ocsp12_wrong_srv.wait(timeout=2)
        except Exception:
            try: ocsp12_wrong_srv.kill()
            except Exception: pass
        try: ocsp12_trace.close()
        except Exception: pass
        try: proc.terminate(); proc.wait(timeout=3)
        except Exception:
            try: proc.kill()
            except Exception: pass

if __name__ == "__main__":
    main()
