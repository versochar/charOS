#!/usr/bin/env python3
"""Faz 4.15: gercek OSTree GVariant commit + detached commitmeta fiksturu.

Host'taki `ostree` ile deterministik bir commit objesi uretir, ardindan
`ostree.sign.ed25519` anahtariyla commit bytes uzerine Ed25519 imzasi
hesaplayip GVariant `a{sv}` commitmeta'sini yazar.
"""
import base64, hashlib, json, os, shutil, subprocess
from pathlib import Path
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build/flatpak"
TMP = Path("/tmp/opencode/ostree64-gen")
SUBJECT = "charOS real OSTree commit"
BODY = "gvariant fixture"
STAMP = "2023-11-14T22:13:20Z"
BRANCH = "flatreal"
TREE_CONTENT = b"charOS real OSTree tree\n"

def build_meta(sig: bytes) -> bytes:
    key = b"ostree.sign.ed25519\0"
    if len(sig) != 64:
        raise SystemExit("imza 64 byte olmali")
    m = bytearray(95)
    m[0:20] = key
    # 20..23 padding (variant align 8 -> 24)
    m[24:88] = sig
    m[88] = 0x40  # aay: tek elemanin offseti (64)
    m[89] = 0x00  # variant ayirici
    m[90:93] = b"aay"
    m[93] = 20    # {sv} key framing offseti
    m[94] = 94    # a{sv} tek giris offseti
    return bytes(m)

def main():
    keyp = ROOT / "tests/keys/flatpak-signing.json"
    k = json.loads(keyp.read_text())
    seed = bytes.fromhex(k["ed_seed"])
    sk = Ed25519PrivateKey.from_private_bytes(seed)
    pub = sk.public_key().public_bytes_raw()
    if hashlib.sha256(pub).hexdigest()[:16] != k.get("ed_keyid"):
        raise SystemExit("ed25519 anahtar/keyid uyusmazligi")
    if TMP.exists():
        shutil.rmtree(TMP)
    tree = TMP / "tree"
    tree.mkdir(parents=True)
    (tree / "file.txt").write_bytes(TREE_CONTENT)
    repo = TMP / "repo"
    subprocess.run(["ostree", f"--repo={repo}", "init", "--mode=archive"], check=True)
    r = subprocess.run([
        "ostree", f"--repo={repo}", "commit", f"--branch={BRANCH}",
        f"--subject={SUBJECT}", f"--body={BODY}", f"--tree=dir={tree}",
        f"--timestamp={STAMP}", "--owner-uid=0", "--owner-gid=0",
    ], check=True, text=True, capture_output=True)
    commit_sha = (repo / "refs/heads" / BRANCH).read_text().strip()
    if len(commit_sha) != 64:
        raise SystemExit(f"beklenmeyen commit sha: {commit_sha}")
    cpath = repo / "objects" / commit_sha[:2] / (commit_sha[2:] + ".commit")
    commit = cpath.read_bytes()
    if hashlib.sha256(commit).hexdigest() != commit_sha:
        raise SystemExit("commit sha256 uyusmuyor")
    sig = sk.sign(commit)
    bad_sig = bytes([sig[0] ^ 0x01]) + sig[1:]
    meta = build_meta(sig)
    bad_meta = build_meta(bad_sig)
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "ostree-real.commit").write_bytes(commit)
    (OUT / "ostree-real.commitmeta").write_bytes(meta)
    (OUT / "ostree-real-bad.commitmeta").write_bytes(bad_meta)
    (OUT / "ostree-real.sig").write_bytes(sig)
    print(f"[ostree-fixture] commit={commit_sha} commit_len={len(commit)} "
          f"meta_len={len(meta)} branch={BRANCH} sig=b64:{base64.b64encode(sig[:8]).decode()}...")

if __name__ == "__main__":
    main()
