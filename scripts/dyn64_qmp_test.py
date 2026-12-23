#!/usr/bin/env python3
"""Faz 3.1/3.2/3.3: dinamik ELF64 yükleyici + paylaşımlı kütüphane QMP testi.

GUI ISO boot edilir; terminalden `exec ldso64 /boot/apps/wdyn64.elf arg1`
çalıştırılır. ldso64 ET_DYN uygulamayı, libc.so/libdl.so/libutil64.so
zincirini, RELA/GLOB_DAT/JUMP_SLOT relokasyonlarını, W^X mprotect'i,
init_array'i ve runtime dlopen/libextra.so + dlsym çözümünü çalıştırır.
"""
import os, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
if not os.path.exists(QEMU):
    QEMU = shutil.which("qemu-system-x86_64") or "qemu-system-x86_64"
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = "/tmp/opencode/dyn64.log"
QMP = "/tmp/opencode/dyn64-qmp.sock"
VARS = "/tmp/opencode/dyn64-vars.fd"


class T:
    def __init__(self, q): self.q = q
    def key(self, k, mods=()):
        ev = []
        for m in mods:
            ev.append({"type": "key", "data": {"down": True,
                       "key": {"type": "qcode", "data": m}}})
        ev.append({"type": "key", "data": {"down": True,
                   "key": {"type": "qcode", "data": k}}})
        ev.append({"type": "key", "data": {"down": False,
                   "key": {"type": "qcode", "data": k}}})
        for m in reversed(mods):
            ev.append({"type": "key", "data": {"down": False,
                       "key": {"type": "qcode", "data": m}}})
        self.q.cmd("input-send-event", {"events": ev})
    def typ(self, s):
        for ch in s:
            if ch == " ": self.key("spc")
            elif ch == "/": self.key("slash")
            elif ch == ".": self.key("dot")
            elif ch == "-": self.key("minus")
            elif ch == "_": self.key("minus", ("shift",))
            elif ch == "=": self.key("equal")
            elif ch == '"': self.key("apostrophe", ("shift",))
            elif ch == "'": self.key("apostrophe")
            elif ch == "$": self.key("4", ("shift",))
            elif ch == "{": self.key("bracket_left", ("shift",))
            elif ch == "}": self.key("bracket_right", ("shift",))
            elif ch == "(": self.key("9", ("shift",))
            elif ch == ")": self.key("0", ("shift",))
            elif ch == ",": self.key("comma")
            elif ch == ":": self.key("semicolon", ("shift",))
            elif ch == ";": self.key("semicolon")
            elif "A" <= ch <= "Z": self.key(ch.lower(), ("shift",))
            else: self.key(ch)
            time.sleep(0.018)
    def cmd(self, s):
        self.typ(s); self.key("ret"); time.sleep(0.25)


def read_ser():
    return open(SER, "rb").read() if os.path.exists(SER) else b""


def wait_log(pat, timeout=12.0, count=1):
    deadline = time.time() + timeout
    while time.time() < deadline:
        txt = read_ser()
        if txt.count(pat) >= count:
            idx = txt.rfind(pat)
            if txt.find(b"\n", idx) >= 0:
                return txt
        if b"TRAP" in txt: break
        time.sleep(0.08)
    return read_ser()


def main():
    if not os.path.exists(ISO):
        raise SystemExit("GUI ISO yok")
    os.makedirs("/tmp/opencode", exist_ok=True)
    if os.path.exists(QMP): os.unlink(QMP)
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
    proc = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    q = None; checks = 0; fails = 0
    def check(name, cond, detail=""):
        nonlocal checks, fails
        checks += 1
        if cond: print("PASS", name)
        else: print("FAIL", name, detail); fails += 1
    try:
        for _ in range(200):
            if os.path.exists(QMP):
                try: q = QMPClient(QMP); break
                except OSError: pass
            time.sleep(0.05)
        if not q: raise SystemExit("QMP soketine baglanilamadi")
        deadline = time.time() + 70
        ready = False
        while time.time() < deadline:
            txt = read_ser()
            if b"[I3] compositor ready" in txt:
                ready = True; break
            if b"TRAP" in txt: break
            time.sleep(0.1)
        if not ready: raise SystemExit("i3 compositor hazir olmadi")
        txt = read_ser()
        check("syscall tablosu 136/136", b"syscall table 136/136 [PASS]" in txt)
        check("dinamik dosyalar boot paketinde", b"i3.conf bundle" in txt)

        t = T(q)
        t.cmd("exec wabi64")
        txt = wait_log(b"[ABI] ALL PASS", 10, 1)
        check("mprotect W^X + mremap + madvise",
              b"[ABI] mprotect W^X ok" in txt and
              b"[ABI] mremap ok" in txt and
              b"[ABI] madvise ok" in txt and
              b"[ABI] ALL PASS" in txt, txt[-400:])
        # statik ET_EXEC dinamik yukleyici tarafindan reddedilmeli (guvenlik)
        t.cmd("exec ldso64 /boot/apps/wlpad64")
        txt = wait_log(b"[LD] FAIL load target", 8, 1)
        check("ET_EXEC dinamik yukleyicide red", b"[LD] FAIL load target" in txt, txt[-300:])
        t.cmd("exec ldso64 /boot/apps/wcatdyn.elf /etc/motd")
        txt = wait_log(b"[CATDYN] done", 10, 1)
        check("ikinci dinamik uygulama + libc dosya G/C",
              b"charOS 64-bit i3 masaustu" in txt and b"[CATDYN] done" in txt,
              txt[-400:])
        t.cmd("exec ldso64 /boot/apps/wposixdyn.elf")
        txt = wait_log(b"[POSIX] ALL PASS", 12, 1)
        check("paylasimli tam POSIX libc kapsami",
              b"[POSIX] printf 42 ok" in txt and b"[POSIX] ALL PASS" in txt,
              txt[-700:])
        t.cmd("exec ldso64 /boot/apps/wconformdyn.elf")
        txt = wait_log(b"[CONF] ALL PASS", 25, 1)
        check("hedefte POSIX conformance paketi (92 kontrol)",
              b"[CONF] ALL PASS" in txt and b"[CONF] pass=92 fail=0" in txt,
              txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wsdkhellodyn.elf")
        txt = wait_log(b"[SDK] hello charOS ALL PASS", 12, 1)
        check("SDK temiz derleme + .char paket + hedefte calistirma",
              b"[SDK] hello charOS ALL PASS" in txt, txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wsdkhellocppdyn.elf")
        txt = wait_log(b"[SDKCPP] ALL PASS", 12, 1)
        check("C++ SDK ornegi (sanal sinif/template/new-delete) hedefte",
              b"[SDKCPP] ALL PASS" in txt and b"[SDKCPP] FAIL" not in txt,
              txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf cp /boot/apps/wsdkhello-1.0.char /tmp/wsdkhello.char")
        time.sleep(0.5)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf cp /boot/apps/wsdkdep-1.0.char /tmp/wsdkdep.char")
        time.sleep(0.5)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf cp /boot/apps/wsdkbad-1.0.char /tmp/wsdkbad.char")
        time.sleep(0.5)
        t.cmd("exec ldso64 /boot/apps/wpkg64dyn.elf verify /tmp/wsdkhello.char")
        vtxt = wait_log(b"[PKG] verify ok", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wpkg64dyn.elf verify /tmp/wsdkbad.char")
        btxt = wait_log(b"[PKG] FAIL signature", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wpkg64dyn.elf install /tmp/wsdkhello.char /tmp/pkgroot")
        ftxt = wait_log(b"[PKG] FAIL missing dependency wsdkdep", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wpkg64dyn.elf install /tmp/wsdkdep.char /tmp/pkgroot")
        d_itxt = wait_log(b"[PKG] install ok name=wsdkdep", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wpkg64dyn.elf install /tmp/wsdkhello.char /tmp/pkgroot")
        itxt = wait_log(b"[PKG] install ok name=wsdkhello", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wpkg64dyn.elf check /tmp/wsdkhello.char /tmp/pkgroot")
        ctxt = wait_log(b"[PKG] check ok name=wsdkhello", 12, 1)
        check("hedef-ici paket imza/dependency/kurulum/geri-okuma (wpkg64dyn)",
              b"[PKG] verify ok name=wsdkhello files=1 sig=rsa-sha256 deps=1" in vtxt and
              b"[PKG] FAIL signature" in btxt and
              b"[PKG] FAIL missing dependency wsdkdep" in ftxt and
              b"[PKG] install ok name=wsdkdep files=1 root=/tmp/pkgroot deps=0 sig=rsa-sha256" in d_itxt and
              b"[PKG] install ok name=wsdkhello files=1 root=/tmp/pkgroot deps=1 sig=rsa-sha256" in itxt and
              b"[PKG] check ok name=wsdkhello files=1 root=/tmp/pkgroot" in ctxt,
              ctxt[-1000:])
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf rm -r /tmp/pkgroot")
        time.sleep(0.4)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf rm /tmp/wsdkhello.char /tmp/wsdkdep.char /tmp/wsdkbad.char")
        time.sleep(0.5)
        t.cmd("exec ldso64 /boot/apps/wtlsdyn.elf")
        txt = wait_log(b"[TLS] lib+app ALL PASS", 12, 1)
        check("PT_TLS + __tls_get_addr + fs_base TLS",
              b"[TLS] lib+app ALL PASS" in txt, txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wmathdyn.elf")
        txt = wait_log(b"[MATH] libm+SSE ALL PASS", 12, 1)
        check("FPU/SSE context + paylasimli libm.so",
              b"[MATH] libm+SSE ALL PASS" in txt, txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wcopydyn.elf")
        txt = wait_log(b"[COPY] OK", 12, 1)
        check("R_X86_64_COPY relokasyonu", b"[COPY] OK" in txt, txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wlazydyn.elf")
        txt = wait_log(b"[LAZY] ALL PASS", 12, 1)
        check("lazy binding PLT/GOT resolver",
              b"[LAZY] ALL PASS" in txt and b"[LD] lazy resolve lazy_add" in txt,
              txt[-700:])
        t.cmd("exec ldso64 /boot/apps/wenvdyn.elf")
        txt = wait_log(b"[ENV] default val=0x11 ALL PASS", 12, 1)
        check("LD_LIBRARY_PATH yokken varsayilan kutuphane",
              b"[ENV] default val=0x11 ALL PASS" in txt, txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf mkdir -p /tmp/envlib")
        time.sleep(0.6)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf cp /boot/apps/libenv64_alt.so /tmp/envlib/libenv64.so")
        time.sleep(0.8)
        t.cmd("exec ldso64 LD_LIBRARY_PATH=/tmp/envlib /boot/apps/wenvdyn.elf")
        txt = wait_log(b"[ENV] LD_LIBRARY_PATH val=0x22 ALL PASS", 12, 1)
        check("env LD_LIBRARY_PATH arama + uygulamaya export",
              b"[ENV] LD_LIBRARY_PATH val=0x22 ALL PASS" in txt and
              b"[LD] env LD_LIBRARY_PATH=/tmp/envlib" in txt, txt[-800:])
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf rm -r /tmp/envlib")
        time.sleep(0.5)
        t.cmd("exec ldso64 /boot/apps/wverdyn.elf")
        txt = wait_log(b"[VER] VER_1=1 VER_2=2 ALL PASS", 12, 1)
        check("sembol versiyonlama (VER_1/VER_2 ayni ad)",
              b"[VER] VER_1=1 VER_2=2 ALL PASS" in txt, txt[-600:])
        t.cmd("exec ldso64 /boot/apps/wdlclosedyn.elf")
        txt = wait_log(b"[DLCLOSE] unload+reload ALL PASS", 12, 1)
        check("dlclose unmap + slot yeniden kullanim",
              b"[DLCLOSE] unload+reload ALL PASS" in txt and
              txt.count(b"[LD] dlclose unload") >= 2 and
              txt.count(b"[LD] dlopen yukleniyor:") >= 2,
              txt[-900:])
        # --- 20 uygulama matrisi: sed/awk/tar/git/nano ---
        t.cmd("exec ldso64 /boot/apps/wseddyn.elf -n s/charOS/CharOS/;s/i3/I3/;p /etc/motd")
        txt = wait_log(b"CharOS 64-bit I3 masaustu", 12, 1)
        check("uygulama matrisi: wsed (coklu s + -n/p)",
              b"CharOS 64-bit I3 masaustu" in txt, txt[-500:])
        t.cmd('exec ldso64 /boot/apps/wawkdyn.elf "{print NR, NF, $1, $3}" /etc/motd')
        txt = wait_log(b"1 4 charOS i3", 12, 1)
        check("uygulama matrisi: wawk (alanlar/NR/NF/print)",
              b"1 4 charOS i3" in txt, txt[-600:])
        t.cmd("exec ldso64 /boot/apps/wnanodyn.elf -w /tmp/nano.txt birinci ikinci")
        txt = wait_log(b"[NANO] write", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wnanodyn.elf -a /tmp/nano.txt ucuncu")
        txt = wait_log(b"[NANO] append", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wnanodyn.elf -r /tmp/nano.txt ikinci IKINCI")
        txt = wait_log(b"[NANO] replace count=1", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wnanodyn.elf -s /tmp/nano.txt")
        txt = wait_log(b"IKINCI", 12, 1)
        check("uygulama matrisi: wnano (yaz/ekle/degistir/goster)",
              b"[NANO] write" in txt and b"[NANO] append" in txt and
              b"[NANO] replace count=1" in txt and b"IKINCI" in txt and
              b"ucuncu" in txt, txt[-700:])
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf mkdir -p /tmp/tarsrc")
        time.sleep(0.6)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf cp /etc/motd /tmp/tarsrc/hello.txt")
        time.sleep(0.8)
        t.cmd("exec ldso64 /boot/apps/wtardyn.elf -cvf /tmp/test.tar -C /tmp/tarsrc hello.txt")
        txt = wait_log(b"a hello.txt", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wtardyn.elf -tf /tmp/test.tar")
        txt = wait_log(b"hello.txt\n", 12, 2)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf mkdir -p /tmp/tarout")
        time.sleep(0.6)
        t.cmd("exec ldso64 /boot/apps/wtardyn.elf -xvf /tmp/test.tar -C /tmp/tarout")
        txt = wait_log(b"x hello.txt", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wcat64dyn.elf /tmp/tarout/hello.txt")
        txt = wait_log(b"charOS 64-bit i3 masaustu", 12, 2)
        check("uygulama matrisi: wtar (create/list/extract)",
              b"a hello.txt" in txt and b"x hello.txt" in txt and
              txt.count(b"charOS 64-bit i3 masaustu") >= 2, txt[-900:])
        t.cmd("exec ldso64 /boot/apps/wgzipdyn.elf -o /tmp/test.gz /tmp/tarsrc/hello.txt")
        txt = wait_log(b"[GZIP] compress", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wgzipdyn.elf -d -o /tmp/gzout.txt /tmp/test.gz")
        txt = wait_log(b"[GZIP] decompress", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wcat64dyn.elf /tmp/gzout.txt")
        txt = wait_log(b"charOS 64-bit i3 masaustu", 12, 3)
        check("uygulama matrisi: wgzip (stored deflate/CRC32)",
              b"[GZIP] compress" in txt and b"[GZIP] decompress" in txt and
              txt.count(b"charOS 64-bit i3 masaustu") >= 3, txt[-900:])
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf mkdir -p /tmp/gitrepo")
        time.sleep(0.6)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf cp /etc/motd /tmp/gitrepo/hello.txt")
        time.sleep(0.8)
        t.cmd("exec ldso64 /boot/apps/wgitdyn.elf init /tmp/gitrepo")
        txt = wait_log(b"[GIT] init ok", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wgitdyn.elf -C /tmp/gitrepo add hello.txt")
        txt = wait_log(b"[GIT] added hello.txt", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wgitdyn.elf -C /tmp/gitrepo commit -m ilk-kayit")
        txt = wait_log(b"ilk-kayit", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wnanodyn.elf -a /tmp/gitrepo/hello.txt ikinci-satir")
        txt = wait_log(b"[NANO] append", 12, 2)
        t.cmd("exec ldso64 /boot/apps/wgitdyn.elf -C /tmp/gitrepo add hello.txt")
        txt = wait_log(b"[GIT] added hello.txt", 12, 2)
        t.cmd("exec ldso64 /boot/apps/wgitdyn.elf -C /tmp/gitrepo commit -m ikinci-kayit")
        txt = wait_log(b"ikinci-kayit", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wgitdyn.elf -C /tmp/gitrepo log")
        txt = wait_log(b"    ilk-kayit", 12, 1)
        t.cmd("exec ldso64 /boot/apps/wgitdyn.elf -C /tmp/gitrepo status")
        txt = wait_log(b"A  hello.txt", 12, 1)
        check("uygulama matrisi: wgit (init/add/commit/log/status)",
              b"[GIT] init ok" in txt and b"[GIT] added hello.txt" in txt and
              b"    ilk-kayit" in txt and b"    ikinci-kayit" in txt and
              b"A  hello.txt" in txt and txt.count(b"[GIT] commit") >= 2,
              txt[-1100:])
        t.cmd("exec ldso64 /boot/apps/wecho64dyn.elf hello dynamic")
        txt = wait_log(b"hello dynamic", 10, 1)
        check("dinamik coreutils: wecho64dyn",
              b"hello dynamic" in txt, txt[-300:])
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf mkdir -p /tmp/dynbox")
        time.sleep(0.6)
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf touch /tmp/dynbox/f1")
        time.sleep(0.6)
        t.cmd("exec ldso64 /boot/apps/wls64dyn.elf /tmp/dynbox")
        txt = wait_log(b"f1", 10, 1)
        check("dinamik coreutils: wbox64dyn+wls64dyn (dosya/dizin)",
              b"f1" in txt, txt[-400:])
        t.cmd("exec ldso64 /boot/apps/wbox64dyn.elf rm -r /tmp/dynbox")
        time.sleep(0.5)
        t.cmd("exec ldso64 /boot/apps/wdyn64.elf arg1")
        txt = wait_log(b"[DYN] ALL PASS", 15, 1)
        check("ldso64 basladi", b"[LD] ldso64 dynamic linker start" in txt, txt[-500:])
        check("ET_DYN uygulama yuklendi", b"target=/boot/apps/wdyn64.elf" in txt, txt[-500:])
        check("DT_NEEDED zinciri cozuldu",
              b"module" in txt and b"libc.so" in txt and b"libdl.so" in txt,
              txt[-700:])
        check("RELA/PLT relokasyonlari + giris",
              b"[LD] ready entry=" in txt, txt[-500:])
        check("ldso64 argv aktarimi", b"[DYN] app start argc=arg1" in txt, txt[-500:])
        check("paylasimli libc + PLT cagrisi",
              b"[DYN] libc hello arg1" in txt, txt[-500:])
        check("init_array (ctor) calisti", b"ctor FAIL" not in txt and b"ALL PASS" in txt)
        check("runtime dlopen libextra.so", b"dlopen yukleniyor: /boot/apps/libextra.so" in txt, txt[-700:])
        check("dlsym extra_mul/extra_magic", b"[DYN] ALL PASS" in txt, txt[-500:])
        # ikinci calistirma: loader sureci yeniden baslatilip ayni akis
        t.cmd("exec ldso64 --library-path /boot/apps /boot/apps/wdyn64.elf second")
        txt = wait_log(b"[DYN] ALL PASS", 15, 2)
        check("ikinci yukleme + --library-path",
              txt.count(b"[DYN] ALL PASS") >= 2 and
              b"[DYN] app start argc=second" in txt, txt[-600:])
        txt = read_ser()
        check("hata/TRAP yok (beklenen ET_EXEC reddi disinda)",
              b"TRAP" not in txt and
              txt.count(b"[LD] FAIL load target") == 1 and
              b"[DYN] ctor FAIL" not in txt)
        print(f"toplam kontrol: {checks}, hata: {fails}")
        if fails: raise SystemExit(1)
        print("SONUC: DYN64 QMP TEST PASS")
    finally:
        if q: q.close()
        try: proc.terminate(); proc.wait(timeout=3)
        except Exception:
            try: proc.kill()
            except Exception: pass


if __name__ == "__main__":
    main()
