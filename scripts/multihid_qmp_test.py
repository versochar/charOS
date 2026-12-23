#!/usr/bin/env python3
"""charOS coklu USB HID testi (xHCI ve EHCI, ayni denetleyicide klavye+fare).

Her iki denetleyici icin ayri QEMU baslatir; iki HID cihazinin birlikte
enumere edildigini, klavye raporunun terminale, fare raporunun i3bar
workspace tiklama davranisina ulastigini seri log + piksel ile dogrular.

Kullanim: python3 scripts/multihid_qmp_test.py
"""
import os, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient, read_ppm, px, rgb

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
if not os.path.exists(QEMU): QEMU = shutil.which("qemu-system-x86_64") or "qemu-system-x86_64"
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
TERM_FG = 0x00E0E0E0
FOCUS = 0x00285577

class T:
    def __init__(self, qmp): self.q = qmp; self.w = self.h = 0; self.pix = b""
    def key(self, k, mods=()):
        ev = []
        for m in mods: ev.append({"type":"key","data":{"down":True,"key":{"type":"qcode","data":m}}})
        ev.append({"type":"key","data":{"down":True,"key":{"type":"qcode","data":k}}})
        ev.append({"type":"key","data":{"down":False,"key":{"type":"qcode","data":k}}})
        for m in reversed(mods): ev.append({"type":"key","data":{"down":False,"key":{"type":"qcode","data":m}}})
        self.q.cmd("input-send-event", {"events": ev})
    def typ(self, s):
        for ch in s:
            self.key("spc" if ch == " " else ch); time.sleep(0.025)
    def mouse_move(self, dx, dy):
        rx, ry = dx, dy
        while rx or ry:
            sx = max(-50, min(50, rx)); sy = max(-50, min(50, ry))
            rx -= sx; ry -= sy
            ev = []
            if sx: ev.append({"type":"rel","data":{"axis":"x","value":sx}})
            if sy: ev.append({"type":"rel","data":{"axis":"y","value":sy}})
            if ev:
                self.q.cmd("input-send-event", {"events": ev}); time.sleep(0.01)
    def click(self):
        self.q.cmd("input-send-event", {"events":[{"type":"btn","data":{"down":True,"button":"left"}}]})
        time.sleep(0.1)
        self.q.cmd("input-send-event", {"events":[{"type":"btn","data":{"down":False,"button":"left"}}]})
        time.sleep(0.1)
    def shot(self, settle=0.2):
        time.sleep(settle)
        ppm = "/tmp/opencode/multihid.ppm"
        if os.path.exists(ppm): os.unlink(ppm)
        self.q.cmd("screendump", {"filename": ppm})
        for _ in range(100):
            if os.path.exists(ppm) and os.path.getsize(ppm) > 1000: break
            time.sleep(0.05)
        self.w, self.h, self.pix = read_ppm(ppm)
    def px(self, x, y): return px(self.pix, self.w, x, y)
    def count(self, x0, y0, x1, y1, color):
        want = rgb(color); n = 0
        for y in range(max(0,y0), min(self.h,y1)):
            row = y*self.w*3
            for x in range(max(0,x0), min(self.w,x1)):
                o = row + x*3
                if (self.pix[o], self.pix[o+1], self.pix[o+2]) == want: n += 1
        return n

def wait_log(ser, needles, timeout=12.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        txt = open(ser, "rb").read() if os.path.exists(ser) else b""
        if all(n in txt for n in needles): return txt
        if b"TRAP" in txt: break
        time.sleep(0.08)
    return open(ser, "rb").read() if os.path.exists(ser) else b""

def run_one(ctrl, checks):
    ser = f"/tmp/opencode/multihid_{ctrl}.log"
    qmp = f"/tmp/opencode/multihid_{ctrl}.sock"
    varsf = f"/tmp/opencode/multihid_{ctrl}.fd"
    if os.path.exists(qmp): os.unlink(qmp)
    shutil.copyfile(OVMF_VARS, varsf); open(ser, "w").close()
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = (os.path.join(QROOT,"usr/lib/x86_64-linux-gnu") + ":" +
                              os.path.join(QROOT,"lib/x86_64-linux-gnu") + ":" +
                              env.get("LD_LIBRARY_PATH",""))
    dev = "qemu-xhci" if ctrl == "xhci" else "usb-ehci"
    args = [QEMU, "-L", os.path.join(QROOT,"usr/share/qemu"), "-cpu", "host", "-smp", "2",
            "-m", "512", "-machine", "pc",
            "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
            "-drive", f"if=pflash,format=raw,file={varsf}",
            "-cdrom", ISO, "-device", f"{dev},id=usbctl",
            "-device", "usb-kbd,bus=usbctl.0", "-device", "usb-mouse,bus=usbctl.0",
            "-serial", f"file:{ser}", "-display", "none", "-no-reboot",
            "-qmp", f"unix:{qmp},server=on,wait=off"]
    if os.access("/dev/kvm", os.W_OK): args += ["-enable-kvm"]
    proc = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    q = None; fails = 0
    try:
        for _ in range(200):
            if os.path.exists(qmp):
                try: q = QMPClient(qmp); break
                except OSError: pass
            time.sleep(0.05)
        if not q: raise RuntimeError("QMP yok")
        txt = wait_log(ser, [b"[I3] compositor ready", b"[I3] window mapped"], 60)
        if b"[I3] compositor ready" not in txt:
            raise RuntimeError("i3 hazir olmadi")
        if ctrl == "xhci":
            ok = (b"GUI interactive USB HID ready count=2" in txt and
                  b"xHCI HID dev0 proto=1" in txt and b"xHCI HID dev1 proto=2" in txt)
        else:
            ok = (b"GUI interactive EHCI HID ready count=2" in txt and
                  b"EHCI HID dev0 proto=1" in txt and b"EHCI HID dev1 proto=2" in txt)
        print(("PASS" if ok else "FAIL"), ctrl, "iki HID cihazi enumere (klavye+fare)")
        checks[0] += 1; fails += 0 if ok else 1
        t = T(q); t.shot(0.8); w, h = t.w, t.h; bar_y = h - 24
        fg0 = t.count(0, 0, w, bar_y, TERM_FG)
        t.typ("help"); t.key("ret")
        tag = b"HID report dev0 proto=1"
        txt = wait_log(ser, [tag], 6)
        t.shot(0.6); fg1 = t.count(0, 0, w, bar_y, TERM_FG)
        ok = (tag in txt and fg1 > fg0 + 1000)
        print(("PASS" if ok else "FAIL"), ctrl, "USB klavye raporu -> terminal", f"fg {fg0}->{fg1}")
        checks[0] += 1; fails += 0 if ok else 1
        # fare: ws2 sekmesine tikla
        t.mouse_move(38 - w // 2, (bar_y + 12) - h // 2)
        time.sleep(0.2); t.click()
        tag2 = b"HID report dev1 proto=2"
        txt = wait_log(ser, [tag2], 6)
        t.shot(0.6)
        ok = (tag2 in txt and t.px(52, bar_y + 12) == rgb(FOCUS))
        print(("PASS" if ok else "FAIL"), ctrl, "USB fare raporu -> ws2 tikla",
              f"px={t.px(52,bar_y+12)} want={rgb(FOCUS)}")
        checks[0] += 1; fails += 0 if ok else 1
        txt = open(ser, "rb").read()
        ok = b"TRAP" not in txt and b"[FAIL]" not in txt
        print(("PASS" if ok else "FAIL"), ctrl, "seri log temiz")
        checks[0] += 1; fails += 0 if ok else 1
        return fails
    finally:
        if q: q.close()
        try: proc.terminate(); proc.wait(timeout=3)
        except Exception: proc.kill()

def main():
    if not os.path.exists(ISO): raise SystemExit("GUI ISO yok")
    os.makedirs("/tmp/opencode", exist_ok=True)
    checks = [0]; fails = 0
    for ctrl in ("xhci", "ehci"):
        fails += run_one(ctrl, checks)
    print(f"toplam kontrol: {checks[0]}, hata: {fails}")
    if fails: raise SystemExit(1)
    print("SONUC: MULTI-HID QMP TEST PASS")

if __name__ == "__main__":
    main()
