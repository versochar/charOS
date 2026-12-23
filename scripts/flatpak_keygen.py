#!/usr/bin/env python3
"""Faz 4.9/4.12: Flatpak/OSTree icin RSA-2048 + Ed25519 test/entegrasyon
imza anahtarlari uretir. Ozel anahtarlar tests/keys/flatpak-signing.json
(host tarafi), genel anahtarlar etc/flatpak/trusted-keys (imaja gomulur).
Gercek uretimde bu dosyalar HSM/ayri imza sunucusunda tutulmalidir; buradaki
anahtarlar test/entegrasyon icindir.
"""
import hashlib, json, os, sys
from cryptography.hazmat.primitives.asymmetric import rsa, ed25519
from cryptography.hazmat.primitives import serialization
from pathlib import Path

root = Path(__file__).resolve().parent.parent
def main():
    force = "--force" in sys.argv
    keyp = root / "tests/keys/flatpak-signing.json"
    pubp = root / "etc/flatpak/trusted-keys"
    if keyp.exists() and pubp.exists() and not force:
        try:
            d0=json.loads(keyp.read_text())
            if d0.get("ed_seed") and "alg=ed25519" in pubp.read_text():
                print("[flatpak-keygen] mevcut RSA-2048 + Ed25519 anahtarlari kullaniliyor")
                return
        except Exception:
            pass
    data = {}
    if keyp.exists() and not force:
        try: data = json.loads(keyp.read_text())
        except Exception: data = {}
    if data.get("keyid") and data.get("n") and data.get("d"):
        keyid = data["keyid"]; n = int(data["n"], 16); e = int(data["e"]); d = int(data["d"], 16)
        nb = n.to_bytes((n.bit_length()+7)//8, "big")
    else:
        k = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        nums = k.private_numbers(); n = nums.public_numbers.n; e = nums.public_numbers.e; d = nums.d
        nb = n.to_bytes((n.bit_length()+7)//8, "big")
        keyid = hashlib.sha256(nb).hexdigest()[:16]
        data = {"keyid": keyid, "n": hex(n), "e": e, "d": hex(d)}
    ed_seed = data.get("ed_seed")
    have_ed = pubp.exists() and "alg=ed25519" in pubp.read_text()
    if not ed_seed or force:
        esk = ed25519.Ed25519PrivateKey.generate()
        seed = esk.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw,
                                 serialization.NoEncryption())
        epub = esk.public_key().public_bytes(serialization.Encoding.Raw,
                                             serialization.PublicFormat.Raw)
        ed_keyid = hashlib.sha256(epub).hexdigest()[:16]
        data["ed_keyid"] = ed_keyid
        data["ed_seed"] = seed.hex()
        have_ed = False
    else:
        ed_keyid = data["ed_keyid"]
        epub = ed25519.Ed25519PrivateKey.from_private_bytes(bytes.fromhex(ed_seed)).public_key().public_bytes(
            serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    keyp.parent.mkdir(parents=True, exist_ok=True)
    keyp.write_text(json.dumps(data, indent=2)+"\n")
    pubp.parent.mkdir(parents=True, exist_ok=True)
    if not have_ed:
        txt = pubp.read_text() if pubp.exists() else ""
        if "alg=ed25519" not in txt:
            if txt and not txt.endswith("\n"): txt += "\n"
            if txt and not txt.endswith("\n\n"): txt += "\n"
            txt += ("keyid=%s\nalg=ed25519\npub=%s\n" % (ed_keyid, epub.hex()))
            pubp.write_text(txt)
    print(f"[flatpak-keygen] rsa_keyid={keyid} bits={n.bit_length()} ed_keyid={ed_keyid} -> {pubp}")

if __name__ == "__main__":
    main()
