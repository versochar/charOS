#!/usr/bin/env python3
"""charOS 64-bit SDK: temiz kaynak -> dinamik PIE -> .char paket -> kurulum.

Paket bicimi kernel/arch/x86_64/charpkg64.c ile uyumludur:
  magic u32 'CHAR' (0x52414843), name[32], ver[16], arch[8], nfiles u32,
  sonra nfiles x { path[64], offset u64, size u64, hash u64 } (LE).
  Veri baslik+tablo sonrasinda; hash FNV-1a 64-bit'tir.
"""
import argparse
import os
import struct
import subprocess
import sys
import hashlib
import tempfile

MAGIC = 0x52414843
HEADER_LEN = 64
ENTRY_LEN = 88
FNV_OFFSET = 0xcbf29ce484222325
FNV_PRIME = 0x100000001b3
MASK64 = (1 << 64) - 1

# Test root RSA-1024 anahtari (PKCS#1 v1.5 + SHA-256). Uretimde degistirilmeli.
RSA_N = 135773574582232417150505492650605646089359725674291264898035918187216791575617658756271993903901307355189425027845951420156122567343621353084975361013211220083902319143265730894282566632428099035420557117234009171543552482161336034599898040828669125746766074465468400839200105245857976750983085734161402675783
RSA_E = 65537
RSA_D = 27377630775046178382347835350683638449591662340140059289066400031189555528507367753545850427087840100993763091734199734766058253008925586783312470753766360416533018980833054970395712830471740966859178300459314285861635453894009449102303932135523935607681816471409860131371215277424110483214782046102277056433
RSA_SIG_LEN = 128


def fnv1a64(data: bytes) -> int:
    h = FNV_OFFSET
    for b in data:
        h ^= b
        h = (h * FNV_PRIME) & MASK64
    return h


def fixed_str(s: str, n: int) -> bytes:
    b = s.encode("utf-8")[: n - 1]
    return b + b"\0" * (n - len(b))


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def rsa_sign_sha256(message: bytes) -> bytes:
    prefix = bytes.fromhex("3031300d060960864801650304020105000420")
    t = prefix + hashlib.sha256(message).digest()
    pslen = RSA_SIG_LEN - 3 - len(t)
    em = b"\x00\x01" + b"\xff" * pslen + b"\x00" + t
    sig = pow(int.from_bytes(em, "big"), RSA_D, RSA_N).to_bytes(RSA_SIG_LEN, "big")
    return sig


def make_manifest(name: str, version: str, arch: str, payload_files, depends) -> bytes:
    lines = ["charpkgsig1"]
    lines.append(f"name={name}")
    lines.append(f"version={version}")
    lines.append(f"arch={arch}")
    for d in depends:
        lines.append(f"dep={d}")
    for target, data in payload_files:
        lines.append(f"file={target} {len(data)} {fnv1a64(data):016x} {sha256_hex(data)}")
    return ("\n".join(lines) + "\n").encode("utf-8")


def write_package(path: str, name: str, version: str, arch: str, files):
    # files: [(target_path, bytes)]
    header = struct.pack("<I", MAGIC)
    header += fixed_str(name, 32)
    header += fixed_str(version, 16)
    header += fixed_str(arch, 8)
    header += struct.pack("<I", len(files))
    assert len(header) == HEADER_LEN
    data_off = HEADER_LEN + ENTRY_LEN * len(files)
    table = b""
    payload = b""
    cur = data_off
    for target, data in files:
        table += fixed_str(target, 64)
        table += struct.pack("<QQQ", cur, len(data), fnv1a64(data))
        payload += data
        cur += len(data)
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as f:
        f.write(header + table + payload)
    return data_off + len(payload)


def read_package(path: str):
    with open(path, "rb") as f:
        raw = f.read()
    if len(raw) < HEADER_LEN:
        raise ValueError("paket cok kisa")
    (magic,) = struct.unpack_from("<I", raw, 0)
    if magic != MAGIC:
        raise ValueError(f"gecersiz magic 0x{magic:08x}")
    name = raw[4:36].split(b"\0", 1)[0].decode("utf-8", "replace")
    ver = raw[36:52].split(b"\0", 1)[0].decode("utf-8", "replace")
    arch = raw[52:60].split(b"\0", 1)[0].decode("utf-8", "replace")
    (nfiles,) = struct.unpack_from("<I", raw, 60)
    if nfiles > 1024:
        raise ValueError("dosya sayisi siniri asildi")
    end_table = HEADER_LEN + nfiles * ENTRY_LEN
    if end_table > len(raw):
        raise ValueError("baslik/tablo kesik")
    files = []
    for i in range(nfiles):
        off = HEADER_LEN + i * ENTRY_LEN
        target = raw[off : off + 64].split(b"\0", 1)[0].decode("utf-8", "replace")
        data_off, size, h = struct.unpack_from("<QQQ", raw, off + 64)
        if data_off < end_table or data_off + size > len(raw):
            raise ValueError(f"dosya araligi gecersiz: {target}")
        data = raw[data_off : data_off + size]
        if fnv1a64(data) != h:
            raise ValueError(f"checksum uyumsuz: {target}")
        files.append((target, data, h))
    return name, ver, arch, files


def install_package(pkg_path: str, root: str):
    name, ver, arch, files = read_package(pkg_path)
    root_abs = os.path.abspath(root)
    for target, data, _h in files:
        if target.startswith("/pkg/"):
            continue
        rel = target.lstrip("/")
        if not rel or ".." in rel.split("/"):
            raise ValueError(f"guvensiz paket yolu: {target}")
        dest = os.path.abspath(os.path.join(root_abs, rel))
        if not (dest == root_abs or dest.startswith(root_abs + os.sep)):
            raise ValueError(f"kok disina cikan yol: {target}")
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        with open(dest, "wb") as f:
            f.write(data)
        os.chmod(dest, 0o755)
    return name, ver, arch, files


def sdk_compile(source: str, elf_out: str):
    required = ["build/dyn64/libc.so"]
    for r in required:
        if not os.path.exists(r):
            raise SystemExit(f"[sdk] eksik hedef kutuphane: {r}")
    os.makedirs(os.path.dirname(os.path.abspath(elf_out)), exist_ok=True)
    link_flags = [
        "-m64", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
        "-fno-asynchronous-unwind-tables", "-mno-red-zone", "-mno-sse",
        "-mno-sse2", "-mno-mmx", "-fPIC", "-nostdlib", "-Iinclude", "-pie",
        "-Wl,-e,_start", "-Wl,--dynamic-linker=/lib/ld64.so.1",
        "-Wl,-rpath,/boot/apps", "-Wl,--hash-style=sysv", "-Wl,-z,now",
        "-Wl,-z,norelro", "-Wl,-z,max-page-size=4096", "-Wl,--build-id=none",
        "-Wl,--allow-shlib-undefined", "-Lbuild/dyn64", "-Wl,--no-as-needed",
    ]
    ext = os.path.splitext(source)[1].lower()
    is_cxx = ext in (".cpp", ".cc", ".cxx", ".c++")
    link_src = source
    obj = None
    if is_cxx:
        obj = os.path.join(os.path.dirname(os.path.abspath(elf_out)),
                           os.path.basename(elf_out) + ".cxx.o")
        ccmd = [
            "g++", "-m64", "-ffreestanding", "-Os", "-Wall", "-Wextra",
            "-fno-builtin", "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
            "-mno-red-zone", "-mno-sse", "-mno-sse2", "-mno-mmx", "-fPIC",
            "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics",
            "-fno-use-cxa-atexit", "-fno-unwind-tables", "-Iinclude",
            "-c", source, "-o", obj,
        ]
        if subprocess.run(ccmd).returncode != 0:
            raise SystemExit("[sdk] C++ derleme hatasi")
        link_src = obj
    cmd = ["gcc"] + link_flags + [link_src, "-lc", "-o", elf_out]
    r = subprocess.run(cmd)
    if obj and os.path.exists(obj):
        os.unlink(obj)
    if r.returncode != 0:
        raise SystemExit(r.returncode)


def cmd_build(args):
    work = os.path.join("build", "sdk", ".work", args.name)
    os.makedirs(work, exist_ok=True)
    tmp_elf = os.path.join(work, args.app)
    sdk_compile(args.source, tmp_elf)
    with open(tmp_elf, "rb") as f:
        payload = f.read()
    target = "/boot/apps/" + args.app
    payload_files = [(target, payload)]
    depends = list(args.depends or [])
    manifest = make_manifest(args.name, args.version, "x86_64", payload_files, depends)
    sig = rsa_sign_sha256(manifest)
    if getattr(args, "corrupt_signature", False):
        sig = bytes([sig[0] ^ 0xff]) + sig[1:]
    all_files = payload_files + [("/pkg/manifest", manifest), ("/pkg/signature", sig)]
    size = write_package(args.package, args.name, args.version, "x86_64", all_files)
    # Bagimsiz dogrulama + kurulum
    name, ver, arch, files = install_package(args.package, args.stage)
    print(f"[sdk] compile OK: {args.source} -> {len(payload)}B ELF")
    print(f"[sdk] package OK: {args.package} ({name} {ver} {arch}, {len(files)} dosya, {size}B, rsa-sha256)")
    installed = os.path.join(args.stage, target.lstrip("/"))
    print(f"[sdk] verify+install OK: {target} -> {installed}")


def cmd_verify(args):
    name, ver, arch, files = read_package(args.package)
    print(f"[sdk] verify OK: {name} {ver} {arch}, {len(files)} dosya")
    for t, data, h in files:
        print(f"[sdk]   {t} size={len(data)} fnv1a64=0x{h:016x}")


def cmd_install(args):
    name, ver, arch, files = install_package(args.package, args.root)
    print(f"[sdk] install OK: {name} {ver} {arch}, {len(files)} dosya -> {args.root}")


def main():
    ap = argparse.ArgumentParser(description="charOS 64-bit SDK/paket araci")
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build", help="temiz kaynaktan derle, paketle, dogrula, kur")
    b.add_argument("--source", required=True)
    b.add_argument("--name", required=True)
    b.add_argument("--version", default="1.0")
    b.add_argument("--app", default=None, help="hedef ELF adi (ornek: wsdkhellodyn.elf)")
    b.add_argument("--package", required=True)
    b.add_argument("--stage", default="build/sdk-root")
    b.add_argument("--depends", action="append", default=[],
                   help="bagimlilik (ornek: libbase>=1.0), tekrarlanabilir")
    b.add_argument("--corrupt-signature", action="store_true",
                   help="yalniz negatif imza testi icin imzayi boz")
    v = sub.add_parser("verify", help=".char paketini dogrula")
    v.add_argument("--package", required=True)
    ins = sub.add_parser("install", help=".char paketini kok dizine kur")
    ins.add_argument("--package", required=True)
    ins.add_argument("--root", default="build/sdk-root")
    args = ap.parse_args()
    if args.cmd == "build":
        if not args.app:
            args.app = args.name + ".elf"
        cmd_build(args)
    elif args.cmd == "verify":
        cmd_verify(args)
    else:
        cmd_install(args)


if __name__ == "__main__":
    main()
