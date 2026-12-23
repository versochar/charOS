#!/usr/bin/env python3
"""Faz 3.5: hedefte POSIX conformance QMP testi (wconformdyn.elf)."""
import os, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = "/tmp/opencode/conform.log"
QMP = "/tmp/opencode/conform-qmp.sock"
VARS = "/tmp/opencode/conform-vars.fd"

class T:
    def __init__(self, q): self.q = q
    def key(self, k):
        ev = [{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": k}}},
              {"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": k}}}]
        self.q.cmd("input-send-event", {"events": ev})
    def typ(self, s):
        for ch in s:
            if ch == " ": self.key("spc")
            elif ch == "/": self.key("slash")
            elif ch == ".": self.key("dot")
            elif ch == "-": self.key("minus")
            elif "A" <= ch <= "Z": self.key(ch.lower())
            else: self.key(ch)
            time.sleep(0.015)
    def cmd(self, s):
        self.typ(s); self.key("ret"); time.sleep(0.25)

def read_ser():
    return open(SER, "rb").read() if os.path.exists(SER) else b""

def main():
    if not os.path.exists(ISO):
        raise SystemExit("GUI ISO yok")
    os.makedirs("/tmp/opencode", exist_ok=True)
    for pth in (QMP,):
        if os.path.exists(pth): os.unlink(pth)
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
            "-cdrom", ISO, "-serial", f"file:{SER}", "-display", "none",
            "-no-reboot", "-qmp", f"unix:{QMP},server=on,wait=off"]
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
        deadline = time.time() + 70
        while time.time() < deadline:
            txt = read_ser()
            if b"[I3] compositor ready" in txt: break
            if b"TRAP" in txt: break
            time.sleep(0.1)
        t = T(q)
        t.cmd("exec ldso64 /boot/apps/wconformdyn.elf")
        deadline = time.time() + 40
        ok = False
        while time.time() < deadline:
            txt = read_ser()
            if b"[CONF] ALL PASS" in txt:
                ok = True; break
            if b"[CONF] FAIL" in txt or b"TRAP" in txt:
                # biraz daha bekle, tum FAIL satirlari basilsin
                time.sleep(0.5); break
            time.sleep(0.1)
        txt = read_ser()
        for ln in txt.splitlines():
            if b"[CONF]" in ln or b"TRAP" in ln:
                print(ln.decode("utf-8", "replace"))
        if ok and b"TRAP" not in txt:
            print("SONUC: CONFORM QMP TEST PASS")
            return
        print("SONUC: CONFORM QMP TEST FAIL")
        raise SystemExit(1)
    finally:
        if q: q.close()
        try: proc.terminate(); proc.wait(timeout=3)
        except Exception:
            try: proc.kill()
            except Exception: pass

if __name__ == "__main__":
    main()
