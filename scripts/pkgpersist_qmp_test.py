#!/usr/bin/env python3
"""Faz 3.14: disk VFS uzerinde kalici wpkg64 kurulumu (iki boot, ayni disk)."""
import os, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = "/tmp/opencode/pkgpersist.log"
QMP = "/tmp/opencode/pkgpersist-qmp.sock"
VARS = "/tmp/opencode/pkgpersist-vars.fd"
DISK = "/tmp/opencode/pkgpersist-disk.img"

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
            time.sleep(0.018)
    def cmd(self, s):
        self.typ(s); self.key("ret"); time.sleep(0.25)

def read_ser():
    return open(SER, "rb").read() if os.path.exists(SER) else b""

def wait_log(pat, timeout=15.0, count=1):
    end = time.time() + timeout
    while time.time() < end:
        txt = read_ser()
        if txt.count(pat) >= count: return txt
        if b"TRAP" in txt: break
        time.sleep(0.08)
    return read_ser()

def boot(fresh_disk):
    if os.path.exists(QMP): os.unlink(QMP)
    shutil.copyfile(OVMF_VARS, VARS)
    if fresh_disk:
        with open(DISK, "wb") as f: f.truncate(16 * 1024 * 1024)
    open(SER, "w").close()
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = (os.path.join(QROOT, "usr/lib/x86_64-linux-gnu") + ":" +
                              os.path.join(QROOT, "lib/x86_64-linux-gnu") + ":" +
                              env.get("LD_LIBRARY_PATH", ""))
    args = [QEMU, "-L", os.path.join(QROOT, "usr/share/qemu"), "-cpu", "host",
            "-smp", "2", "-m", "512", "-machine", "pc",
            "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
            "-drive", f"if=pflash,format=raw,file={VARS}",
            "-cdrom", ISO,
            "-drive", f"file={DISK},format=raw,if=ide,index=0,media=disk",
            "-serial", f"file:{SER}", "-display", "none", "-no-reboot",
            "-qmp", f"unix:{QMP},server=on,wait=off"]
    if os.access("/dev/kvm", os.W_OK): args += ["-enable-kvm"]
    proc = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    q = None
    for _ in range(200):
        if os.path.exists(QMP):
            try: q = QMPClient(QMP); break
            except OSError: pass
        time.sleep(0.05)
    if not q:
        proc.kill(); raise SystemExit("QMP soketine baglanilamadi")
    end = time.time() + 75
    while time.time() < end:
        txt = read_ser()
        if b"[I3] compositor ready" in txt: break
        if b"TRAP" in txt: break
        time.sleep(0.1)
    return proc, q

def stop(proc, q):
    if q: q.close()
    try: proc.terminate(); proc.wait(timeout=3)
    except Exception:
        try: proc.kill()
        except Exception: pass

def main():
    if not os.path.exists(ISO): raise SystemExit("GUI ISO yok")
    os.makedirs("/tmp/opencode", exist_ok=True)
    checks = fails = 0
    def check(name, cond, detail=""):
        nonlocal checks, fails
        checks += 1
        if cond: print("PASS", name)
        else: print("FAIL", name, detail); fails += 1

    proc, q = boot(True)
    try:
        txt = read_ser()
        check("ilk boot disk VFS + syscall 136/136",
              b"GUI interactive ATA FS mounted" in txt and
              b"syscall table 136/136 [PASS]" in txt, txt[-800:])
        t = T(q)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf cp /boot/apps/wsdkdep-1.0.char /tmp/wsdkdep.char")
        time.sleep(0.6)
        t.cmd("exec ldso64 /boot/apps/wpkg64dyn.elf install /tmp/wsdkdep.char /var/lib/wpkgroot")
        itxt = wait_log(b"root=/var/lib/wpkgroot deps=0 sig=rsa-sha256", 15, 1)
        check("disk VFS /var/lib/wpkgroot imzali paket kurulumu",
              b"[PKG] install ok name=wsdkdep files=1 root=/var/lib/wpkgroot" in itxt,
              itxt[-800:])
        t.cmd("exec ldso64 /boot/apps/wpkg64dyn.elf check /tmp/wsdkdep.char /var/lib/wpkgroot")
        ctxt = wait_log(b"check ok name=wsdkdep files=1 root=/var/lib/wpkgroot", 15, 1)
        check("ilk boot kurulum geri-okuma", b"check ok name=wsdkdep" in ctxt, ctxt[-600:])
    finally:
        stop(proc, q)

    proc, q = boot(False)
    try:
        txt = read_ser()
        check("ikinci boot ayni disk FS mount",
              b"GUI interactive ATA FS mounted" in txt and b"ram-only" not in txt[:2000],
              txt[-800:])
        t = T(q)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf cp /boot/apps/wsdkdep-1.0.char /tmp/wsdkdep2.char")
        time.sleep(0.6)
        t.cmd("exec ldso64 /boot/apps/wpkg64dyn.elf check /tmp/wsdkdep2.char /var/lib/wpkgroot")
        pctxt = wait_log(b"check ok name=wsdkdep files=1 root=/var/lib/wpkgroot", 15, 1)
        check("reboot sonrasi kalici paket dogrulama",
              b"check ok name=wsdkdep files=1 root=/var/lib/wpkgroot" in pctxt,
              pctxt[-800:])
    finally:
        stop(proc, q)
    print(f"toplam kontrol: {checks}, hata: {fails}")
    if fails: raise SystemExit(1)
    print("SONUC: PKG PERSIST QMP TEST PASS")

if __name__ == "__main__":
    main()
