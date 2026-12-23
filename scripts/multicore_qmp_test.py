#!/usr/bin/env python3
"""Faz 3.9: 4 vCPU cok cekirdekli kernel-thread dagitim QMP testi."""
import os, re, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = "/tmp/opencode/multicore.log"
QMP = "/tmp/opencode/multicore-qmp.sock"
VARS = "/tmp/opencode/multicore-vars.fd"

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
            else: self.key(ch)
            time.sleep(0.02)
    def cmd(self, s):
        self.typ(s); self.key("ret"); time.sleep(0.25)

def read_ser():
    return open(SER, "rb").read() if os.path.exists(SER) else b""

def main():
    if not os.path.exists(ISO): raise SystemExit("GUI ISO yok")
    os.makedirs("/tmp/opencode", exist_ok=True)
    if os.path.exists(QMP): os.unlink(QMP)
    shutil.copyfile(OVMF_VARS, VARS)
    open(SER, "w").close()
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = (os.path.join(QROOT, "usr/lib/x86_64-linux-gnu") + ":" +
                              os.path.join(QROOT, "lib/x86_64-linux-gnu") + ":" +
                              env.get("LD_LIBRARY_PATH", ""))
    args = [QEMU, "-L", os.path.join(QROOT, "usr/share/qemu"), "-cpu", "host",
            "-smp", "4", "-m", "512", "-machine", "pc",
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
        deadline = time.time() + 75
        while time.time() < deadline:
            txt = read_ser()
            if b"[I3] compositor ready" in txt: break
            if b"TRAP" in txt: break
            time.sleep(0.1)
        checks = 0; fails = 0
        def check(name, cond, detail=""):
            nonlocal checks, fails
            checks += 1
            if cond: print("PASS", name)
            else: print("FAIL", name, detail); fails += 1
        txt = read_ser()
        check("syscall tablosu 136/136", b"syscall table 136/136 [PASS]" in txt)
        t = T(q)
        t.cmd("exec ldso64 /boot/apps/wmulticoredyn.elf")
        deadline = time.time() + 45
        while time.time() < deadline:
            txt = read_ser()
            if b"[MC] ALL PASS" in txt or b"[MC] FAIL" in txt or b"TRAP" in txt: break
            time.sleep(0.1)
        txt = read_ser()
        for ln in txt.splitlines():
            if b"[MC]" in ln or b"TRAP" in ln: print(ln.decode("utf-8", "replace"))
        check("cok cekirdekli thread dagitimi tamam", b"[MC] ALL PASS" in txt, txt[-1200:])
        m = re.search(rb"\[MC\] unique_cpus=(\d+) mask=0x([0-9a-f]+)", txt)
        cpus = int(m.group(1)) if m else 0
        check("threadler en az 2 farkli cpu_slot kullandi", cpus >= 2, f"unique_cpus={cpus}")
        wcpu = re.findall(rb"\[MC\] worker id=(\d+) cpu=(\d+)", txt)
        check("3 worker marker + stdio locks", len(wcpu) == 3 and b"TRAP" not in txt,
              f"workers={wcpu}")
        check("cross-CPU pthread_kill + handler propagation",
              b"[MC] pthread_kill ok cpu=" in txt and
              b"[MC] FAIL pthread_kill" not in txt, txt[-1200:])
        m2 = re.search(rb"\[MC\] exit_worker cpu=(\d+)", txt)
        check("cross-CPU worker _exit entire thread group (status 55)",
              b"[MC] worker_exit status=55" in txt and m2 is not None and
              b"[MC] FAIL worker_exit" not in txt,
              f"exit_cpu={m2.group(1) if m2 else None}")
        check("VFS /tmp yolu + cok thread'li surecte lider execve",
              b"[MC] mtexec_vfs status=0" in txt and
              txt.count(b"[EXECARGV] ALL PASS") >= 1 and
              b"[MC] FAIL mtexec_vfs" not in txt, txt[-1200:])
        check("seccomp TSYNC + NEW_LISTENER + user-notify blocking/reply",
              b"[MC] seccomp_tsync_notify tok=" in txt and
              b"nr=6" in txt and b"result=4242" in txt and
              b"allow=0" in txt and
              b"seccomp_tsync_notify FAIL" not in txt, txt[-1400:])
        print(f"toplam kontrol: {checks}, hata: {fails}")
        if fails: raise SystemExit(1)
        print("SONUC: MULTICORE QMP TEST PASS")
    finally:
        if q: q.close()
        try: proc.terminate(); proc.wait(timeout=3)
        except Exception:
            try: proc.kill()
            except Exception: pass

if __name__ == "__main__":
    main()
