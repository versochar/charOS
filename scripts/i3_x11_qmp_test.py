#!/usr/bin/env python3
"""charOS Faz 1: X11 protokol sunucusu + compositor entegrasyonu QMP testi.

x11test64 gercek X11 wire isteklerini (setup, CreateWindow, MapWindow,
ChangeProperty, DestroyWindow) WL_OP_X11_DATA uzerinden compositor icindeki
X11 sunucusuna gonderir. Test sunucu yanitlarini, i3 penceresinin map/close
olaylarini ve ekranda X11 penceresinin cizilmesini dogrular.

Kullanim: python3 scripts/i3_x11_qmp_test.py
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
SER = "/tmp/opencode/i3_x11.log"
QMP = "/tmp/opencode/i3-x11-qmp.sock"
VARS = "/tmp/opencode/i3-x11-vars.fd"
PPM = "/tmp/opencode/i3_x11.ppm"
X11_COLOR = 0x00CC44AA


class T:
    def __init__(self, qmp):
        self.q = qmp; self.w = self.h = 0; self.pix = b""
        self.checks = 0; self.fails = 0
    def key(self, k, mods=()):
        ev = []
        for m in mods: ev.append({"type":"key","data":{"down":True,"key":{"type":"qcode","data":m}}})
        ev.append({"type":"key","data":{"down":True,"key":{"type":"qcode","data":k}}})
        ev.append({"type":"key","data":{"down":False,"key":{"type":"qcode","data":k}}})
        for m in reversed(mods): ev.append({"type":"key","data":{"down":False,"key":{"type":"qcode","data":m}}})
        self.q.cmd("input-send-event", {"events": ev})
    def typ(self, s):
        for ch in s:
            if ch == " ": self.key("spc")
            elif ch == "-": self.key("minus")
            elif "A" <= ch <= "Z": self.key(ch.lower(), ("shift",))
            else: self.key(ch)
            time.sleep(0.025)
    def enter(self): self.key("ret")
    def cmd(self, s): self.typ(s); self.enter(); time.sleep(0.25)
    def shot(self, settle=0.25):
        time.sleep(settle)
        if os.path.exists(PPM): os.unlink(PPM)
        self.q.cmd("screendump", {"filename": PPM})
        for _ in range(100):
            if os.path.exists(PPM) and os.path.getsize(PPM) > 1000: break
            time.sleep(0.05)
        self.w, self.h, self.pix = read_ppm(PPM)
    def count(self, x0, y0, x1, y1, color):
        want = rgb(color); n = 0
        for y in range(max(0,y0), min(self.h,y1)):
            row = y*self.w*3
            for x in range(max(0,x0), min(self.w,x1)):
                o = row + x*3
                if (self.pix[o], self.pix[o+1], self.pix[o+2]) == want: n += 1
        return n
    def check(self, name, cond, detail=""):
        self.checks += 1
        if cond: print("PASS", name)
        else: print("FAIL", name, detail); self.fails += 1


def wait_log(needle, timeout=8.0, count=1):
    deadline = time.time() + timeout
    while time.time() < deadline:
        txt = open(SER, "rb").read() if os.path.exists(SER) else b""
        if txt.count(needle) >= count: return txt
        if b"TRAP" in txt: break
        time.sleep(0.08)
    return open(SER, "rb").read() if os.path.exists(SER) else b""


def main():
    if not os.path.exists(ISO): raise SystemExit("GUI ISO yok")
    os.makedirs("/tmp/opencode", exist_ok=True)
    if os.path.exists(QMP): os.unlink(QMP)
    shutil.copyfile(OVMF_VARS, VARS); open(SER, "w").close()
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = (os.path.join(QROOT,"usr/lib/x86_64-linux-gnu") + ":" +
                              os.path.join(QROOT,"lib/x86_64-linux-gnu") + ":" +
                              env.get("LD_LIBRARY_PATH",""))
    args = [QEMU, "-L", os.path.join(QROOT,"usr/share/qemu"), "-cpu", "host", "-smp", "2",
            "-m", "512", "-machine", "pc",
            "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
            "-drive", f"if=pflash,format=raw,file={VARS}",
            "-cdrom", ISO, "-serial", f"file:{SER}", "-display", "none", "-no-reboot",
            "-qmp", f"unix:{QMP},server=on,wait=off"]
    if os.access("/dev/kvm", os.W_OK): args += ["-enable-kvm"]
    proc = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    q = None
    try:
        for _ in range(200):
            if os.path.exists(QMP):
                try: q = QMPClient(QMP); break
                except OSError: pass
            time.sleep(0.05)
        if not q: raise SystemExit("QMP soketine baglanilamadi")
        deadline = time.time() + 60
        while time.time() < deadline:
            txt = open(SER,"rb").read() if os.path.exists(SER) else b""
            if b"[I3] compositor ready" in txt and b"[I3] window mapped" in txt: break
            if b"TRAP" in txt: break
            time.sleep(0.1)
        txt = open(SER,"rb").read() if os.path.exists(SER) else b""
        if b"[I3] compositor ready" not in txt: raise SystemExit("i3 hazir olmadi")
        t = T(q)
        t.check("X11 protokol sunucusu hazir", b"[I3] x11 protocol server ready" in txt)
        t.cmd("sh x11test64")
        txt = wait_log(b"[X11TEST] setup root=", 12, 1)
        t.check("X11 setup yaniti (root/base)", b"[X11TEST] setup root=" in txt, txt[-300:])
        txt = wait_log(b"[X11TEST] map-notify ok", 8, 1)
        t.check("MapWindow -> MapNotify", b"[X11TEST] map-notify ok" in txt, txt[-300:])
        txt = wait_log(b"[I3] x11 window mapped", 8, 1)
        t.check("i3 X11 penceresini yonetti (tile)", b"[I3] x11 window mapped" in txt, txt[-300:])
        txt = wait_log(b"[X11TEST] putimage ok", 8, 1)
        t.check("PutImage X11 istemci cizimi", b"[X11TEST] putimage ok" in txt, txt[-300:])
        txt = wait_log(b"[X11TEST] property-notify ok", 8, 1)
        t.check("ChangeProperty -> PropertyNotify", b"[X11TEST] property-notify ok" in txt, txt[-300:])
        txt = wait_log(b"[X11TEST] window mapped", 8, 1)
        t.check("X11 istemcisi pencereyi mapped bildirdi", b"[X11TEST] window mapped" in txt, txt[-300:])
        time.sleep(0.4)
        t.shot(0.3)
        px_count = t.count(0, 0, t.w, t.h - 24, X11_COLOR)
        t.check("X11 PutImage framebuffer'a yansidi", px_count > 100,
                f"renk={X11_COLOR:06x} piksel={px_count} boyut={t.w}x{t.h}")
        t.key("a")
        txt = wait_log(b"[X11TEST] key ok", 8, 1)
        t.check("X11 KeyPress istemciye ulasti", b"[X11TEST] key ok" in txt, txt[-300:])
        txt = wait_log(b"[X11TEST] done", 10, 1)
        t.check("DestroyWindow/istemci kapanisi", b"[X11TEST] done" in txt, txt[-300:])
        txt = wait_log(b"[I3] x11 window closed", 8, 1)
        t.check("i3 X11 penceresini kapatti", b"[I3] x11 window closed" in txt, txt[-300:])
        txt = open(SER, "rb").read()
        t.check("seri log temiz (TRAP/FAIL yok)", b"TRAP" not in txt and b"[FAIL]" not in txt)
        print(f"toplam kontrol: {t.checks}, hata: {t.fails}")
        if t.fails: raise SystemExit(1)
        print("SONUC: I3 X11 QMP TEST PASS")
    finally:
        if q: q.close()
        try: proc.terminate(); proc.wait(timeout=3)
        except Exception:
            try: proc.kill()
            except Exception: pass

if __name__ == "__main__":
    main()
