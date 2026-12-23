#!/usr/bin/env python3
"""Faz 4.3: Flatpak/OSTree/bubblewrap/D-Bus/portal + sandbox QMP testi.
Iki boot (ayni disk): kurulum, sandbox calistirma, X11 penceresi, portal,
reboot sonrasi kalicilik ve kaldirma dogrulanir."""
import os, shutil, socket, ssl, subprocess, sys, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient, read_ppm, px, rgb

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = "/tmp/opencode/flatpak.log"
QMP = "/tmp/opencode/flatpak-qmp.sock"
VARS = "/tmp/opencode/flatpak-vars.fd"
DISK = "/tmp/opencode/flatpak-disk.img"
PPM = "/tmp/opencode/flatpak.ppm"
X11_COLOR = 0x00CC44AA
CERTS = os.path.join(REPO, "tests/certs")
REMOTE_BUNDLE = os.path.join(REPO, "build/flatpak/remote.flatpak")
def _keys():
    cur = {}; out = {}
    for raw in open(os.path.join(REPO, "etc/flatpak/trusted-keys")):
        ln = raw.strip()
        if not ln:
            if cur: out[cur.get("alg", "legacy")] = cur; cur = {}
            continue
        if ln.startswith("charosflatkey"): continue
        if "=" in ln:
            k, v = ln.split("=", 1); cur[k] = v
    if cur: out[cur.get("alg", "legacy")] = cur
    return out
_KEYS = _keys()
KEYID = _KEYS["rsa-sha256"]["keyid"]
EDKEYID = _KEYS["ed25519"]["keyid"]
EDPUB = _KEYS["ed25519"]["pub"]

def serve_bundle(port, cert, key, blob):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", port)); s.listen(4); s.settimeout(0.3)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers("AES128-GCM-SHA256:@SECLEVEL=0")
    ctx.load_cert_chain(cert, key)
    def run():
        while True:
            try: c, _ = s.accept()
            except socket.timeout: continue
            except OSError: break
            try:
                tls = ctx.wrap_socket(c, server_side=True)
                tls.settimeout(5)
                req = tls.recv(2048)
                if req.startswith(b"GET /remote.flatpak "):
                    tls.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: " +
                                str(len(blob)).encode() +
                                b"\r\nConnection: close\r\n\r\n" + blob)
                elif req.startswith(b"GET /bad.flatpak "):
                    bad = blob[:-1] + bytes([blob[-1] ^ 0x01])
                    tls.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: " +
                                str(len(bad)).encode() +
                                b"\r\nConnection: close\r\n\r\n" + bad)
                else:
                    tls.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                tls.close()
            except Exception:
                try: c.close()
                except Exception: pass
    threading.Thread(target=run, daemon=True).start()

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
            elif ch == ":": self.key("semicolon", ("shift",))
            elif ch == "_": self.key("minus", ("shift",))
            elif ch == "=": self.key("equal")
            elif "A" <= ch <= "Z": self.key(ch.lower(), ("shift",))
            else: self.key(ch)
            time.sleep(0.025)
    def cmd(self, s):
        self.typ(s); self.key("ret"); time.sleep(0.45)

def read_ser():
    return open(SER, "rb").read() if os.path.exists(SER) else b""

def wait_log(pat, timeout=20.0, count=1):
    end = time.time() + timeout
    while time.time() < end:
        txt = read_ser()
        if txt.count(pat) >= count:
            idx = txt.rfind(pat)
            if txt.find(b"\n", idx) >= 0:
                return txt
        if b"TRAP" in txt: break
        time.sleep(0.08)
    return read_ser()

def boot(fresh):
    if os.path.exists(QMP): os.unlink(QMP)
    shutil.copyfile(OVMF_VARS, VARS)
    if fresh:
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
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-drive", f"file={DISK},format=raw,if=ide,index=0,media=disk",
            "-serial", f"file:{SER}", "-display", "none", "-no-reboot",
            "-qmp", f"unix:{QMP},server=on,wait=off"]
    if os.access("/dev/kvm", os.W_OK): args += ["-enable-kvm"]
    proc = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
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

def shot(q):
    if os.path.exists(PPM): os.unlink(PPM)
    q.cmd("screendump", {"filename": PPM})
    for _ in range(100):
        if os.path.exists(PPM) and os.path.getsize(PPM) > 1000: break
        time.sleep(0.05)
    w, h, pix = read_ppm(PPM)
    return w, h, pix

def count_color(w, h, pix, color):
    want = rgb(color); n = 0
    for y in range(h):
        row = y * w * 3
        for x in range(w):
            o = row + x * 3
            if (pix[o], pix[o+1], pix[o+2]) == want: n += 1
    return n

def main():
    if not os.path.exists(ISO): raise SystemExit("GUI ISO yok")
    if not os.path.exists(REMOTE_BUNDLE): raise SystemExit("remote.flatpak yok")
    blob = open(REMOTE_BUNDLE, "rb").read()
    serve_bundle(18445, os.path.join(CERTS, "server.crt"),
                 os.path.join(CERTS, "server.key"), blob)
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
        check("faz 4.3 boot + syscall 136/136",
              b"GUI interactive ATA FS mounted" in txt and
              b"syscall table 136/136 [PASS]" in txt, txt[-800:])
        t = T(q)
        # --- OSTree icerik deposu (tmpfs uzerinde) ---
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf init /tmp/ostree")
        txt = wait_log(b"[OSTREE] init ok", 15)
        check("OSTree repo init", b"[OSTREE] init ok" in txt, txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf commit /tmp/ostree ref1 /boot/apps/ca.pem")
        txt = wait_log(b"[OSTREE] commit ok", 15)
        check("OSTree commit (SHA-256 nesne)", b"[OSTREE] commit ok ref=ref1" in txt, txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf verify /tmp/ostree ref1")
        txt = wait_log(b"[OSTREE] verify ok", 15)
        check("OSTree verify", b"[OSTREE] verify ok ref=ref1" in txt, txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf checkout /tmp/ostree ref1 /tmp/ostree/out.pem")
        txt = wait_log(b"[OSTREE] checkout ok", 15)
        check("OSTree checkout", b"[OSTREE] checkout ok ref=ref1" in txt, txt[-500:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf refs /tmp/ostree")
        txt = wait_log(b"[OSTREE] refs count=1", 15)
        check("OSTree refs listesi",
              b"[OSTREE] ref=ref1" in txt and b"[OSTREE] refs count=1" in txt, txt[-700:])
        t.cmd(f"exec ldso64 /boot/apps/wostree64dyn.elf commit-signed /tmp/ostree signedref /boot/apps/ostree-demo.txt /boot/apps/ostree-demo.sig {KEYID}")
        txt = wait_log(b"[OSTREE] commit-signed ok ref=signedref", 20)
        check("OSTree RSA-2048 imzali commit-signed",
              b"[OSTREE] commit-signed ok ref=signedref" in txt and
              KEYID.encode() in txt, txt[-1000:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf verify-signed /tmp/ostree signedref")
        txt = wait_log(b"[OSTREE] verify-signed ok ref=signedref", 20)
        check("OSTree trusted-keys ile verify-signed",
              b"[OSTREE] verify-signed ok ref=signedref size=33" in txt, txt[-1000:])
        t.cmd(f"exec ldso64 /boot/apps/wostree64dyn.elf commit-signed /tmp/ostree badref /boot/apps/ostree-demo.txt /boot/apps/ostree-demo-bad.sig {KEYID}")
        wait_log(b"[OSTREE] commit-signed ok ref=badref", 20)
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf verify-signed /tmp/ostree badref")
        txt = wait_log(b"[OSTREE] verify-signed FAIL ref=badref", 20)
        check("OSTree bozuk commit imzasi reddi",
              b"[OSTREE] verify-signed FAIL ref=badref" in txt, txt[-1000:])
        t.cmd(f"exec ldso64 /boot/apps/wostree64dyn.elf commit-signed /tmp/ostree signededref /boot/apps/ostree-demo.txt /boot/apps/ostree-ed-demo.sig {EDKEYID}")
        txt = wait_log(b"[OSTREE] commit-signed ok ref=signededref", 20)
        check("OSTree Ed25519 imzali commit-signed",
              b"[OSTREE] commit-signed ok ref=signededref" in txt and
              EDKEYID.encode() in txt and b"siglen=64" in txt, txt[-1000:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf verify-signed /tmp/ostree signededref")
        txt = wait_log(b"[OSTREE] verify-signed ok ref=signededref", 20)
        check("OSTree trusted-key ile Ed25519 verify-signed",
              b"[OSTREE] verify-signed ok ref=signededref size=33" in txt, txt[-1000:])
        t.cmd(f"exec ldso64 /boot/apps/wostree64dyn.elf commit-signed /tmp/ostree badedref /boot/apps/ostree-demo.txt /boot/apps/ostree-ed-demo-bad.sig {EDKEYID}")
        wait_log(b"[OSTREE] commit-signed ok ref=badedref", 20)
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf verify-signed /tmp/ostree badedref")
        txt = wait_log(b"[OSTREE] verify-signed FAIL ref=badedref", 20)
        check("OSTree bozuk Ed25519 commit imzasi reddi",
              b"[OSTREE] verify-signed FAIL ref=badedref" in txt, txt[-1000:])
        # --- gercek OSTree GVariant commit + detached commitmeta ---
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf commit-gvariant /tmp/ostree flatreal /boot/apps/ostree-real.commit /boot/apps/ostree-real.commitmeta")
        txt = wait_log(b"[OSTREE] commit-gvariant ok ref=flatreal", 20)
        check("OSTree gercek GVariant commit + commitmeta store",
              b"[OSTREE] commit-gvariant ok ref=flatreal" in txt and
              b"meta=95" in txt and b"size=166" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf show-gvariant /tmp/ostree flatreal")
        txt = wait_log(b"[OSTREE] show-gvariant ok ref=flatreal", 20)
        check("OSTree GVariant commit alanlari (ref/subject/body/timestamp)",
              b"subject=charOS real OSTree commit" in txt and
              b"body=gvariant fixture" in txt and
              b"timestamp=1700000000" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf verify-gvariant /tmp/ostree flatreal")
        txt = wait_log(b"[OSTREE] verify-gvariant ok ref=flatreal", 20)
        check("OSTree commitmeta ostree.sign.ed25519 Ed25519 dogrulama",
              b"[OSTREE] verify-gvariant ok ref=flatreal size=166" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf sign-gvariant /tmp/ostree flatreal /boot/apps/ostree-real.sig")
        txt = wait_log(b"[OSTREE] sign-gvariant ok ref=flatreal", 20)
        check("OSTree commitmeta GVariant a{sv}/aay yazimi",
              b"[OSTREE] sign-gvariant ok ref=flatreal meta=95 siglen=64" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf verify-gvariant /tmp/ostree flatreal")
        txt = wait_log(b"[OSTREE] verify-gvariant ok ref=flatreal", 20, 2)
        check("OSTree hedefte yazilan commitmeta dogrulamasi",
              txt.count(b"[OSTREE] verify-gvariant ok ref=flatreal size=166") >= 2, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf commit-gvariant /tmp/ostree flatreal /boot/apps/ostree-real.commit /boot/apps/ostree-real-bad.commitmeta")
        wait_log(b"[OSTREE] commit-gvariant ok ref=flatreal", 20, 2)
        t.cmd("exec ldso64 /boot/apps/wostree64dyn.elf verify-gvariant /tmp/ostree flatreal")
        txt = wait_log(b"[OSTREE] verify-gvariant FAIL ref=flatreal", 20)
        check("OSTree bozuk commitmeta Ed25519 imzasi reddi",
              b"[OSTREE] verify-gvariant FAIL ref=flatreal" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wcat64dyn.elf /etc/flatpak/trusted-keys")
        txt = wait_log(b"charosflatkey1", 15)
        check("trusted-keys sanal VFS (/etc/flatpak/trusted-keys)",
              b"charosflatkey1" in txt and KEYID.encode() in txt and
              b"alg=ed25519" in txt and EDPUB.encode() in txt, txt[-1000:])
        # --- namespace + capability izolasyonu (bagimsiz selftest) ---
        t.cmd("exec ldso64 /boot/apps/wflathello64dyn.elf capse")
        txt = wait_log(b"[CAPNS] PASS", 20)
        check("namespace + capability (userns/mnt/pid/net/ipc/uts/cgroup/capset)",
              b"[CAPNS] PASS" in txt and b"vpid=1" in txt and
              b"host=ns-charos" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wflathello64dyn.elf nsmap")
        txt = wait_log(b"[NSMAP] PASS", 20)
        check("user namespace uid_map/gid_map/setgroups + nested mapping",
              b"[NSMAP] PASS" in txt and b"pre=65534" in txt and
              b"uid=1000 gid=2000" in txt and b"nested=0/0" in txt, txt[-1400:])
        # --- D-Bus + portal ---
        t.cmd("exec ldso64 /boot/apps/wdbus64dyn.elf --session")
        txt = wait_log(b"[DBUS] session bus listening", 15)
        check("D-Bus oturum veri yolu", b"[DBUS] session bus listening 10.0.2.15:5555" in txt, txt[-800:])
        t.cmd("exec ldso64 /boot/apps/wportal64dyn.elf open-uri https://example.test/")
        txt = wait_log(b"[PORTAL] OK reply=", 15)
        txt2 = wait_log(b"[PORTAL] OpenURI uri=https://example.test/", 15, 1)
        check("portal OpenURI", b"[PORTAL] OK reply=OK OpenURI" in txt and
              b"[PORTAL] OpenURI uri=https://example.test/" in txt2, txt[-700:])
        t.cmd("exec ldso64 /boot/apps/wportal64dyn.elf notification charOS-hazir")
        txt = wait_log(b"[PORTAL] Notification summary=charOS-hazir", 15)
        check("portal Notification", b"[PORTAL] OK reply=OK Notification" in txt, txt[-700:])
        # --- Flatpak yerel bundle kurulum + sandbox calistirma ---
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf install /boot/apps/hello.flatpak")
        txt = wait_log(b"[FLATPAK] install ok id=charos.hello", 20)
        check("Flatpak imzali yerel bundle install (hello)",
              b"[FLATPAK] install ok id=charos.hello" in txt and
              b"runtime=org.freedesktop.Platform/x86_64/23.08" in txt and
              b"sig=rsa-sha256" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf list")
        txt = wait_log(b"[FLATPAK] list count=1", 15)
        check("Flatpak list", b"[FLATPAK] app id=charos.hello version=1.0 entry=hello" in txt, txt[-900:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf info charos.hello")
        txt = wait_log(b"[FLATPAK] info id=charos.hello", 15)
        check("Flatpak info",
              b"version=1.0 entry=hello runtime=org.freedesktop.Platform/x86_64/23.08" in txt,
              txt[-900:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf install /boot/apps/hello-ed.flatpak")
        txt = wait_log(b"[FLATPAK] install ok id=charos.edhello", 20)
        check("Flatpak Ed25519 imzali yerel bundle install",
              b"[FLATPAK] install ok id=charos.edhello" in txt and
              b"sig=ed25519" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf run charos.edhello edhello")
        txt = wait_log(b"[SANDBOX] PASS tag=edhello", 20)
        check("Flatpak Ed25519 imzali uygulama sandbox calisti",
              b"[SANDBOX] PASS tag=edhello" in txt and b"seccomp=1" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf uninstall charos.edhello")
        txt = wait_log(b"[FLATPAK] uninstall ok id=charos.edhello", 15)
        check("Flatpak Ed25519 uygulama uninstall",
              b"[FLATPAK] uninstall ok id=charos.edhello" in txt, txt[-900:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf remote-add local /boot/apps")
        txt = wait_log(b"[FLATPAK] remote-add ok name=local url=/boot/apps", 15)
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf remotes")
        txt = wait_log(b"[FLATPAK] remotes count=1", 15)
        check("Flatpak remote-add + remotes",
              b"[FLATPAK] remote name=local url=/boot/apps" in txt and
              b"[FLATPAK] remotes count=1" in txt, txt[-900:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf update /boot/apps/hello.flatpak")
        txt = wait_log(b"[FLATPAK] update ok id=charos.hello", 20)
        check("Flatpak update (yerel bundle)", b"[FLATPAK] update ok id=charos.hello" in txt, txt[-900:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf build charos.built 1.0 hello /tmp/b.flatpak /boot/apps/wflathello64dyn.elf")
        txt = wait_log(b"[FLATPAK] build ok id=charos.built", 20)
        check("Flatpak build (hedef-ici bundle uretimi)",
              b"[FLATPAK] build ok id=charos.built version=1.0 entry=hello" in txt, txt[-1000:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf install /tmp/b.flatpak")
        txt = wait_log(b"[FLATPAK] FAIL imzasiz bundle reddedildi", 20)
        check("Flatpak imzasiz bundle reddi",
              b"imzasiz bundle reddedildi /tmp/b.flatpak" in txt, txt[-1000:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf install --allow-unsigned /tmp/b.flatpak")
        txt = wait_log(b"[FLATPAK] install ok id=charos.built", 20)
        check("Flatpak --allow-unsigned gelistirme kurulumu",
              b"[FLATPAK] install ok id=charos.built" in txt and
              b"sig=unsigned" in txt, txt[-1000:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf run charos.built built")
        txt = wait_log(b"[SANDBOX] PASS tag=built", 20)
        check("Flatpak build edilen uygulama sandbox calisti",
              b"[SANDBOX] PASS tag=built" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf uninstall charos.built")
        txt = wait_log(b"[FLATPAK] uninstall ok id=charos.built", 15)
        check("Flatpak build edilen uygulama uninstall",
              b"[FLATPAK] uninstall ok id=charos.built" in txt, txt[-900:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf install https://10.0.2.2:18445/remote.flatpak")
        txt = wait_log(b"[FLATPAK] install ok id=charos.remote", 30)
        check("Flatpak HTTPS uzak depodan imzali kurulum",
              b"[FLATPAK] remote-fetch ok url=https://10.0.2.2:18445/remote.flatpak" in txt and
              b"[FLATPAK] install ok id=charos.remote" in txt and
              b"sig=rsa-sha256" in txt, txt[-1800:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf run charos.remote remote")
        txt = wait_log(b"[SANDBOX] PASS tag=remote", 20)
        check("Uzak kurulan Flatpak uygulamasi seccomp+sandbox ile calisti",
              b"[SANDBOX] PASS tag=remote" in txt and b"seccomp=1" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf uninstall charos.remote")
        txt = wait_log(b"[FLATPAK] uninstall ok id=charos.remote", 15)
        check("Uzak kurulan Flatpak uygulamasi uninstall",
              b"[FLATPAK] uninstall ok id=charos.remote" in txt, txt[-900:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf install https://10.0.2.2:18445/bad.flatpak")
        txt = wait_log(b"[FLATPAK] FAIL imza dogrulanamadi", 25)
        check("Bozuk RSA imzali uzak bundle reddi",
              b"imza dogrulanamadi https://10.0.2.2:18445/bad.flatpak" in txt, txt[-1400:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf run charos.hello hello")
        txt = wait_log(b"[SANDBOX] PASS tag=hello", 20)
        check("Flatpak sandbox run (fs/net/pid/yetki + yazma)",
              b"[FLATPAK] run id=charos.hello" in txt and
              b"[SANDBOX] PASS tag=hello" in txt and
              b"fsdeny=1 netdeny=1 write=1" in txt and b"seccomp=1" in txt and
              b"mnt=1" in txt,
              txt[-1500:])
        # --- X11 uygulamasi: i3 altinda pencere ---
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf install /boot/apps/x11.flatpak")
        txt = wait_log(b"[FLATPAK] install ok id=charos.x11", 20)
        check("Flatpak yerel bundle install (X11)",
              b"[FLATPAK] install ok id=charos.x11" in txt, txt[-1000:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf run charos.x11")
        txt = wait_log(b"[FLATPAKX11] mapped", 20)
        txt2 = wait_log(b"[FLATPAKX11] sandbox=on", 10)
        check("Flatpak X11 app sandbox icinde basladi",
              b"[FLATPAKX11] sandbox=on" in txt2 and
              b"[FLATPAK] run id=charos.x11" in txt, txt[-1200:])
        txt = wait_log(b"[I3] x11 window mapped", 15)
        check("i3 X11 penceresini Flatpak uygulamasi icin yonetti",
              b"[I3] x11 window mapped" in txt, txt[-800:])
        time.sleep(0.5)
        w, h, pix = shot(q)
        cnt = count_color(w, h, pix, X11_COLOR)
        check("Flatpak X11 PutImage framebuffer'a yansidi", cnt > 100,
              f"piksel={cnt} boyut={w}x{h}")
        txt = wait_log(b"[FLATPAKX11] done", 15)
        txt2 = wait_log(b"[I3] x11 window closed", 15, 1)
        check("Flatpak X11 penceresi kapandi",
              b"[FLATPAKX11] done" in txt and b"[I3] x11 window closed" in txt2,
              txt[-900:])
        # --- bubblewrap: sandbox izolasyonu (rw ve ro bind) ---
        t.cmd("exec ldso64 /boot/apps/wbwrap64dyn.elf --unshare-all --bind /var/lib/flatpak /app -- /boot/apps/wflathello64dyn.elf bwrap")
        txt = wait_log(b"[SANDBOX] PASS tag=bwrap", 20)
        check("bubblewrap --unshare-all + bind sandbox",
              b"[BWRAP] exec root=/var/lib/flatpak" in txt and
              b"seccomp=on" in txt and
              b"[SANDBOX] PASS tag=bwrap" in txt and b"pid=1" in txt and
              b"seccomp=1" in txt and b"mnt=1" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wbwrap64dyn.elf --unshare-all --ro-bind /var/lib/flatpak /app -- /boot/apps/wflathello64dyn.elf bwrap-ro")
        txt = wait_log(b"[SANDBOX] PASS tag=bwrap-ro", 20)
        check("bubblewrap --ro-bind yazma reddi",
              b"[SANDBOX] PASS tag=bwrap-ro" in txt and b"ro=1" in txt, txt[-1200:])
        check("TRAP / kernel panic yok", b"TRAP" not in read_ser())
    finally:
        stop(proc, q)

    # --- ikinci boot: kalicilik + uninstall ---
    proc, q = boot(False)
    try:
        txt = read_ser()
        check("ikinci boot disk VFS",
              b"GUI interactive ATA FS mounted" in txt, txt[-600:])
        t = T(q)
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf list")
        txt = wait_log(b"[FLATPAK] list count=2", 20)
        check("reboot sonrasi kurulu 2 Flatpak uygulamasi",
              b"[FLATPAK] app id=charos.hello" in txt and
              b"[FLATPAK] app id=charos.x11" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf run charos.hello hello")
        txt = wait_log(b"[SANDBOX] PASS tag=hello", 20)
        check("reboot sonrasi Flatpak app sandbox calisti",
              b"[SANDBOX] PASS tag=hello" in txt, txt[-1200:])
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf uninstall charos.hello")
        txt = wait_log(b"[FLATPAK] uninstall ok id=charos.hello", 15)
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf uninstall charos.x11")
        txt = wait_log(b"[FLATPAK] uninstall ok id=charos.x11", 15)
        t.cmd("exec ldso64 /boot/apps/wflatpak64dyn.elf list")
        txt = wait_log(b"[FLATPAK] list count=0", 15, 1)
        check("Flatpak uninstall + list count=0",
              b"[FLATPAK] uninstall ok id=charos.hello" in txt and
              b"[FLATPAK] uninstall ok id=charos.x11" in txt and
              b"[FLATPAK] list count=0" in txt, txt[-1200:])
        check("ikinci boot TRAP yok", b"TRAP" not in read_ser())
    finally:
        stop(proc, q)
    print(f"toplam kontrol: {checks}, hata: {fails}")
    if fails: raise SystemExit(1)
    print("SONUC: FLATPAK/SANDBOX QMP TEST PASS")

if __name__ == "__main__":
    main()
