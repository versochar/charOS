#!/usr/bin/env python3
"""Faz 4.3: cevrimdisi .flatpak bundle uretici (hedefteki libflat64 bicimi).

Bicim: 256B baslik (magic FPK64B1\\0, id/version/entry/runtime, nfiles) +
nfiles x 128B giris (path/size/offset/sha256) + veri. Host tarafi test
fiksturlerini (platform runtime, hello, X11 uygulamasi) uretir.
"""
import hashlib
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sdk64

HDR = 256
ENT = 128


def fixed(s: str, n: int) -> bytes:
    b = s.encode("utf-8")
    if len(b) >= n:
        raise SystemExit(f"alan cok uzun: {s}")
    return b + b"\0" * (n - len(b))



def load_signing_key(root: str):
    kp = os.path.join(root, "tests/keys/flatpak-signing.json")
    with open(kp, "r") as f:
        k = json.load(f)
    return k["keyid"], int(k["n"], 16), int(k["d"], 16)

def load_ed_key(root: str):
    kp = os.path.join(root, "tests/keys/flatpak-signing.json")
    with open(kp, "r") as f:
        k = json.load(f)
    return k["ed_keyid"], bytes.fromhex(k["ed_seed"])

def ed_sign(seed: bytes, message: bytes) -> bytes:
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
    return Ed25519PrivateKey.from_private_bytes(seed).sign(message)

def rsa_sign_sha256_raw(message: bytes, n: int, d: int, klen: int) -> bytes:
    prefix = bytes.fromhex("3031300d060960864801650304020105000420")
    t = prefix + hashlib.sha256(message).digest()
    pslen = klen - 3 - len(t)
    em = b"\x00\x01" + b"\xff" * pslen + b"\x00" + t
    return pow(int.from_bytes(em, "big"), d, n).to_bytes(klen, "big")

def write_bundle(out: str, app_id: str, version: str, entry: str, runtime: str,
                 files, sign_key=None, sign_ed=None):
    nf = len(files)
    if not (1 <= nf <= 8):
        raise SystemExit("1..8 dosya gerekli")
    data_off = HDR + nf * ENT
    hdr = bytearray(HDR)
    hdr[0:8] = b"FPK64B1\0"
    hdr[8:72] = fixed(app_id, 64)
    hdr[72:88] = fixed(version, 16)
    hdr[88:120] = fixed(entry, 32)
    struct.pack_into("<I", hdr, 120, nf)
    hdr[128:192] = fixed(runtime, 64)
    struct.pack_into("<I", hdr, 124, 1)  # bit0: imzali
    if sign_key:
        keyid, n, d = sign_key
        hdr[192:208] = keyid.encode("ascii")[:16]
        klen = (n.bit_length() + 7) // 8
        struct.pack_into("<I", hdr, 208, klen)
    elif sign_ed:
        edkeyid, edseed = sign_ed
        hdr[192:208] = edkeyid.encode("ascii")[:16]
        struct.pack_into("<I", hdr, 208, 64)
    payload = bytearray()
    ents = bytearray()
    for path, blob in files:
        if "/" in path or not path or len(path) >= 64:
            raise SystemExit(f"gecersiz dosya adi: {path}")
        e = bytearray(ENT)
        e[0:64] = fixed(path, 64)
        off = data_off + len(payload)
        struct.pack_into("<QQ", e, 64, len(blob), off)
        e[80:112] = hashlib.sha256(blob).digest()
        ents += e
        payload += blob
    blob = bytes(hdr) + bytes(ents) + bytes(payload)
    alg = "rsa-sha256"
    if sign_key:
        keyid, n, d = sign_key
        klen = (n.bit_length() + 7) // 8
        blob += rsa_sign_sha256_raw(blob, n, d, klen)
    elif sign_ed:
        edkeyid, edseed = sign_ed
        blob += ed_sign(edseed, blob)
        alg = "ed25519"
    else:
        blob += sdk64.rsa_sign_sha256(blob)
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "wb") as f:
        f.write(blob)
    print(f"[flatpak-build] {out}: id={app_id} version={version} "
          f"entry={entry} bytes={len(blob)} sig={alg}")


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    outdir = os.path.join(root, "build/flatpak")
    os.makedirs(outdir, exist_ok=True)
    runtime = "org.freedesktop.Platform/x86_64/23.08"
    want = sys.argv[1:] or ["platform", "hello", "x11", "remote", "ostree"]
    sign_key = load_signing_key(root)
    ed_key = load_ed_key(root)
    if "platform" in want:
        write_bundle(os.path.join(outdir, "platform.flatpak"),
                     "org.freedesktop.Platform", "23.08", "runtime", runtime,
                     [("info", b"charOS embedded org.freedesktop.Platform/23.08 "
                                b"minimal runtime (libc + libflat64 + TLS/CA)\n")],
                     sign_key)
    for key, elf_name, bundle_name, app_id, entry in [
        ("hello", "wflathello64dyn.elf", "hello.flatpak", "charos.hello", "hello"),
        ("x11", "wflatx11dyn.elf", "x11.flatpak", "charos.x11", "x11"),
        ("remote", "wflathello64dyn.elf", "remote.flatpak", "charos.remote", "hello"),
        ("hello-ed", "wflathello64dyn.elf", "hello-ed.flatpak", "charos.edhello", "hello"),
    ]:
        if key not in want:
            continue
        with open(os.path.join(root, "build/dyn64", elf_name), "rb") as f:
            blob = f.read()
        if key == "hello-ed":
            write_bundle(os.path.join(outdir, bundle_name), app_id, "1.0",
                         entry, runtime, [(entry, blob)], None, ed_key)
        else:
            write_bundle(os.path.join(outdir, bundle_name), app_id, "1.0",
                         entry, runtime, [(entry, blob)], sign_key)
    if "ostree" in want:
        keyid, n, d = sign_key
        klen = (n.bit_length() + 7) // 8
        data = b"charOS signed OSTree demo commit\n"
        import hashlib as _h
        hexhash = _h.sha256(data).hexdigest()
        canon = (f"ref=signedref\nsha256={hexhash}\nsize={len(data)}\n").encode()
        sig = rsa_sign_sha256_raw(canon, n, d, klen)
        bad = sig[:-1] + bytes([sig[-1] ^ 1])
        outdir2 = os.path.join(root, "build/flatpak")
        os.makedirs(outdir2, exist_ok=True)
        open(os.path.join(outdir2, "ostree-demo.txt"), "wb").write(data)
        open(os.path.join(outdir2, "ostree-demo.sig"), "wb").write(sig)
        open(os.path.join(outdir2, "ostree-demo-bad.sig"), "wb").write(bad)
        edkeyid, edseed = ed_key
        edcanon = (f"ref=signededref\nsha256={hexhash}\nsize={len(data)}\n").encode()
        edsig = ed_sign(edseed, edcanon)
        edbad = edsig[:-1] + bytes([edsig[-1] ^ 1])
        open(os.path.join(outdir2, "ostree-ed-demo.sig"), "wb").write(edsig)
        open(os.path.join(outdir2, "ostree-ed-demo-bad.sig"), "wb").write(edbad)
        print(f"[flatpak-build] ostree fixtures rsa_keyid={keyid} siglen={len(sig)} "
              f"ed_keyid={edkeyid} ed_siglen={len(edsig)}")


if __name__ == "__main__":
    main()
