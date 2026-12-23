#!/usr/bin/env python3
r"""M3 takip: USB imajindan (build/charos64-usb-gui.img) etkilesimli GUI boot.

Fiziksel USB boot zincirinin QEMU karsiligi: OVMF q35 + qemu-xhci + usb-storage
uzerinden \boot\gui.mode iceren imaji baslatir, seri logda etkilesimli modu
dogrular ve QMP screendump ile masaustu piksellerini kontrol eder.

Kullanim: ./scripts/build_and_vm64.sh --gui  (veya once imaj sonra bu script)
Cikti: build/gui64-usb.ppm, build/gui64-usb-serial.log
"""
import os
import shutil
import socket
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient, read_ppm, px, rgb  # noqa: E402

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
if not os.path.exists(QEMU):
    QEMU = shutil.which("qemu-system-x86_64") or "qemu-system-x86_64"
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
IMG = os.path.join(REPO, "build/charos64-usb-gui.img")
SER = os.path.join(REPO, "build/gui64-usb-serial.log")
PPM = os.path.join(REPO, "build/gui64-usb.ppm")
QMP = "/tmp/opencode/gui64-usb-qmp.sock"
VARS = "/tmp/opencode/gui64-usb-vars.fd"
USBDISK = "/tmp/opencode/gui64-usb-disk.img"


def screendump(qmp):
    if os.path.exists(PPM):
        os.unlink(PPM)
    qmp.cmd("screendump", {"filename": PPM})
    for _ in range(100):
        if os.path.exists(PPM) and os.path.getsize(PPM) > 1000:
            break
        time.sleep(0.05)
    if not os.path.exists(PPM):
        raise RuntimeError("screendump olusmadi")
    return read_ppm(PPM)


def main():
    if not os.path.exists(IMG):
        raise SystemExit("USB GUI imaji yok: ./scripts/build_and_vm64.sh --gui "
                         "(veya imaj adimi)")
    os.makedirs("/tmp/opencode", exist_ok=True)
    if os.path.exists(QMP):
        os.unlink(QMP)
    shutil.copyfile(OVMF_VARS, VARS)
    shutil.copyfile(IMG, USBDISK)
    with open(SER, "w") as f:
        f.write("")

    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = (os.path.join(QROOT, "usr/lib/x86_64-linux-gnu") + ":" +
                              os.path.join(QROOT, "lib/x86_64-linux-gnu") + ":" +
                              env.get("LD_LIBRARY_PATH", ""))
    args = [
        QEMU, "-L", os.path.join(QROOT, "usr/share/qemu"),
        "-cpu", "host", "-smp", "2", "-m", "1024", "-machine", "q35",
        "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
        "-drive", f"if=pflash,format=raw,file={VARS}",
        "-device", "qemu-xhci,id=xhci",
        "-drive", f"if=none,id=usb,file={USBDISK},format=raw",
        "-device", "usb-storage,drive=usb,bus=xhci.0",
        "-serial", f"file:{SER}", "-display", "none", "-no-reboot",
        "-qmp", f"unix:{QMP},server=on,wait=off",
    ]
    if os.access("/dev/kvm", os.W_OK):
        args += ["-enable-kvm"]
    proc = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    qmp = None
    try:
        deadline = time.time() + 30
        while time.time() < deadline and not os.path.exists(QMP):
            time.sleep(0.05)
        for _ in range(50):
            try:
                qmp = QMPClient(QMP)
                break
            except OSError:
                time.sleep(0.1)
        if not qmp:
            raise SystemExit("QMP soketine baglanilamadi")

        deadline = time.time() + 90
        ready = False
        while time.time() < deadline:
            if proc.poll() is not None:
                break
            txt = open(SER, "rb").read()
            if (b"gui.mode bayragi=1" in txt and
                    b"[I3] compositor ready" in txt and
                    b"[I3] window mapped" in txt):
                ready = True
                break
            if b"GUI INTERACTIVE FAIL" in txt or b"TRAP" in txt:
                break
            time.sleep(0.15)
        if not ready:
            raise SystemExit("USB GUI boot hazir olmadi; seri: " + SER)

        ok = False
        w = h = 0
        pix = b""
        last = []
        deadline = time.time() + 10
        while time.time() < deadline:
            w, h, pix = screendump(qmp)
            bar_y = h - 24
            checks = [
                ("i3 odak cerceve", 0, 0, 0x00285577),
                ("terminal bg", 300, 300, 0x00101010),
                ("bar bg", 700, bar_y + 4, 0x00222222),
                ("ws1 aktif", 8, bar_y + 12, 0x00285577),
                ("ws2 bos", 38, bar_y + 12, 0x00222222),
            ]
            last = []
            all_ok = True
            for name, x, y, want in checks:
                if x >= w or y >= h:
                    all_ok = False
                    continue
                got = px(pix, w, x, y)
                last.append((name, x, y, want, got))
                if got != rgb(want):
                    all_ok = False
            if all_ok:
                ok = True
                break
            time.sleep(0.2)
        if ok:
            for name, x, y, want, got in last:
                print(f"PASS {name}")
        else:
            for name, x, y, want, got in last or []:
                if got != rgb(want):
                    print(f"FAIL {name} ({x},{y}) got={got} want={rgb(want)}")
            raise SystemExit(1)
        print(f"ekran: {w}x{h}, ppm={PPM}")
        print("SONUC: GUI64 USB BOOT PASS")
    finally:
        if qmp:
            qmp.close()
        try:
            proc.terminate()
            proc.wait(timeout=3)
        except Exception:
            try:
                proc.kill()
            except Exception:
                pass
        if os.path.exists(QMP):
            try:
                os.unlink(QMP)
            except OSError:
                pass


if __name__ == "__main__":
    main()
