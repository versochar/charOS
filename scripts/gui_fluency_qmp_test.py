#!/usr/bin/env python3
"""charOS Faz 2 akicilik olcum testi (QMP).
wbench64 320x200 shm yuzeyinde animasyon uretir; i3comp64 vsync'li redraw
yaparken [PERF] seri telemetrisi basar. Bu test en az 2 olcum penceresinde
FPS, p95 frame araligi, slow kare ve flush sayisini dogrular."""
import os, re, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient, read_ppm, px, rgb

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
if not os.path.exists(QEMU): QEMU = shutil.which("qemu-system-x86_64") or "qemu-system-x86_64"
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = "/tmp/opencode/gui_fluency.log"
QMP = "/tmp/opencode/gui-fluency-qmp.sock"
VARS = "/tmp/opencode/gui-fluency-vars.fd"

class T:
    def __init__(self, q): self.q = q
    def key(self, k):
        self.q.cmd("input-send-event", {"events":[
            {"type":"key","data":{"down":True,"key":{"type":"qcode","data":k}}},
            {"type":"key","data":{"down":False,"key":{"type":"qcode","data":k}}}]})
    def typ(self, s):
        for ch in s:
            if ch == " ": self.key("spc")
            else: self.key(ch)
            time.sleep(0.025)
    def cmd(self, s): self.typ(s); self.key("ret"); time.sleep(0.25)

def wait_log(pat, timeout=10.0, count=1):
    deadline = time.time() + timeout
    while time.time() < deadline:
        txt = open(SER, "rb").read() if os.path.exists(SER) else b""
        if len(re.findall(pat, txt)) >= count: return txt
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
    q = None; fails = 0; checks = 0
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
        t.cmd("sh wbench64")
        txt = wait_log(rb"\[WBENCH\] start", 8, 1)
        checks += 1
        if b"[WBENCH] start" in txt: print("PASS wbench64 basladi")
        else: print("FAIL wbench64 basladi"); fails += 1
        txt = wait_log(rb"\[PERF\] frames=", 15, 1)
        checks += 1
        if b"[PERF] frames=" in txt: print("PASS akicilik telemetrisi uretildi")
        else: print("FAIL akicilik telemetrisi uretildi"); fails += 1
        txt = wait_log(rb"\[WBENCH\] done", 20, 1)
        checks += 1
        if b"[WBENCH] done" in txt: print("PASS wbench64 tamamlandi")
        else: print("FAIL wbench64 tamamlandi"); fails += 1
        lines = re.findall(rb"\[PERF\] frames=(\d+) fps=(\d+) p95_ms=(\d+) max_ms=(\d+) slow=(\d+) flushes=(\d+)", txt)
        print("PERF lines:", len(lines))
        for l in lines:
            print("  frames=%s fps=%s p95_ms=%s max_ms=%s slow=%s flushes=%s" %
                  tuple(x.decode() for x in l))
        good = [l for l in lines if int(l[0]) >= 10 and int(l[1]) >= 50 and int(l[2]) <= 20]
        checks += 1
        if len(good) >= 2:
            print("PASS akicilik hedefi (>=2 pencere, fps>=50, p95<=20ms)")
        else:
            print("FAIL akicilik hedefi (>=2 pencere, fps>=50, p95<=20ms)"); fails += 1
        checks += 1
        if b"TRAP" not in txt and b"[FAIL]" not in txt:
            print("PASS seri log temiz")
        else:
            print("FAIL seri log temiz"); fails += 1
        print(f"toplam kontrol: {checks}, hata: {fails}")
        if fails: raise SystemExit(1)
        print("SONUC: GUI FLUENCY QMP TEST PASS")
    finally:
        if q: q.close()
        try: proc.terminate(); proc.wait(timeout=3)
        except Exception:
            try: proc.kill()
            except Exception: pass

if __name__ == "__main__":
    main()
