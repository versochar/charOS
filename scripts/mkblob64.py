#!/usr/bin/env python3
"""M2: ELF64 GUI ikilisini kernel k64_gui_blob_hdr + code + data blob'una cevirir.

Kullanim: scripts/mkblob64.py input.elf output.blob
Beklenen yerlesim: .text/.rodata 0x40004000, .data/.bss 0x40030000.
"""
import struct
import sys

K64_GUI_BLOB_MAGIC = 0x4734364B
K64_GUI_BLOB_VERSION = 1
K64_GUI_CODE_VA = 0x40004000
K64_GUI_DATA_VA = 0x40030000
K64_GUI_CODE_MAX = 128 * 1024
K64_GUI_DATA_MAX = 128 * 1024


def parse_elf(path):
    data = open(path, "rb").read()
    if len(data) < 64 or data[:4] != b"\x7fELF" or data[4] != 2:
        raise SystemExit("mkblob64: ELF64 degil")
    e_entry = struct.unpack_from("<Q", data, 24)[0]
    e_shoff = struct.unpack_from("<Q", data, 40)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 58)
    secs = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh = struct.unpack_from("<IIQQQQIIQQ", data, off)
        secs.append({
            "name_off": sh[0], "type": sh[1], "flags": sh[2],
            "addr": sh[3], "offset": sh[4], "size": sh[5],
        })
    shstr = secs[e_shstrndx]
    names = data[shstr["offset"]:shstr["offset"] + shstr["size"]]
    for s in secs:
        end = names.find(b"\0", s["name_off"])
        s["name"] = names[s["name_off"]:end].decode("ascii", "replace")
    return data, e_entry, secs


def section_bytes(data, s):
    if s["type"] == 8:  # SHT_NOBITS
        return b""
    return data[s["offset"]:s["offset"] + s["size"]]


def build_blob(elf_path, out_path):
    data, entry, secs = parse_elf(elf_path)
    by_name = {s["name"]: s for s in secs}
    code_secs = [by_name[n] for n in (".text", ".rodata") if n in by_name and by_name[n]["size"]]
    if not code_secs:
        raise SystemExit("mkblob64: .text bulunamadi")
    code_min = min(s["addr"] for s in code_secs)
    code_max = max(s["addr"] + s["size"] for s in code_secs)
    if code_min != K64_GUI_CODE_VA:
        raise SystemExit(f"mkblob64: kod VA 0x{code_min:x}, beklenen 0x{K64_GUI_CODE_VA:x}")
    code = bytearray(code_max - code_min)
    for s in code_secs:
        b = section_bytes(data, s)
        code[s["addr"] - code_min:s["addr"] - code_min + len(b)] = b

    data_size = 0
    data_bytes = bytearray()
    bss_size = 0
    if ".data" in by_name and by_name[".data"]["size"]:
        ds = by_name[".data"]
        if ds["addr"] != K64_GUI_DATA_VA:
            raise SystemExit(f"mkblob64: veri VA 0x{ds['addr']:x}, beklenen 0x{K64_GUI_DATA_VA:x}")
        data_bytes = bytearray(section_bytes(data, ds))
        data_size = len(data_bytes)
    if ".bss" in by_name:
        bs = by_name[".bss"]
        bss_size = bs["size"]
        if data_size == 0 and bss_size and bs["addr"] != K64_GUI_DATA_VA:
            raise SystemExit(f"mkblob64: bss VA 0x{bs['addr']:x}, beklenen 0x{K64_GUI_DATA_VA:x}")
    if not (code_min <= entry < code_max):
        raise SystemExit(f"mkblob64: entry 0x{entry:x} kod araliginda degil")
    if len(code) > K64_GUI_CODE_MAX:
        raise SystemExit(f"mkblob64: kod {len(code)}B > {K64_GUI_CODE_MAX}B")
    if data_size + bss_size > K64_GUI_DATA_MAX:
        raise SystemExit(f"mkblob64: veri+bss {data_size + bss_size}B > {K64_GUI_DATA_MAX}B")

    hdr = struct.pack("<6IQ", K64_GUI_BLOB_MAGIC, K64_GUI_BLOB_VERSION,
                      len(code), data_size, bss_size, 0, entry)
    blob = hdr + bytes(code) + bytes(data_bytes)
    with open(out_path, "wb") as f:
        f.write(blob)
    print(f"GUI blob: {out_path} code={len(code)} data={data_size} bss={bss_size} entry=0x{entry:x} total={len(blob)}B")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("Kullanim: mkblob64.py input.elf output.blob")
    build_blob(sys.argv[1], sys.argv[2])
