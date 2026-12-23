#!/usr/bin/env python3
"""charOS 1080p + GPU 2D/3D kompozit QMP testi.

Dogrular:
- UEFI GOP 1920x1080 modu + gfx64 2025 sayfa arka tampon
- gpucomp64 2D/3D rasterizer'in baslamasi ve 1920x1080 hedef
- wbench64 [PERF] 1080p akicilik + GPU 2D dolgu/dortgen telemetrisi
- launcher 3D kupunun gpu_tri sayacini tetiklemesi (3D raster yolu)
- QMP screendump 1920x1080 ve launcher 3D piksel dogrulamasi
"""
import os, re, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient, read_ppm, px, rgb

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
if not os.path.exists(QEMU):
    QEMU = shutil.which("qemu-system-x86_64") or "qemu-system-x86_64"
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = "/tmp/opencode/gpu_1080p.log"
QMP = "/tmp/opencode/gpu-1080p-qmp.sock"
VARS = "/tmp/opencode/gpu-1080p-vars.fd"
PPM = "/tmp/opencode/gpu_1080p.ppm"
PERF_RE = re.compile(
    rb"\[PERF\] frames=(\d+) fps=(\d+) p95_ms=(\d+) max_ms=(\d+) slow=(\d+) "
    rb"flushes=(\d+).*?gpu_fill=(\d+) gpu_blit=(\d+) gpu_quad=(\d+) "
    rb"gpu_tri=(\d+) gpu_fast=(\d+) gpu_lin=(\d+) gpu_blend=(\d+) gpu_px=(\d+)")


class T:
    def __init__(self, q):
        self.q = q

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
            if ch == " ":
                self.key("spc")
            elif "A" <= ch <= "Z":
                self.key(ch.lower(), ("shift",))
            else:
                self.key(ch)
            time.sleep(0.025)

    def cmd(self, s):
        self.typ(s)
        self.key("ret")
        time.sleep(0.25)

    def shot(self, settle=0.25):
        time.sleep(settle)
        if os.path.exists(PPM):
            os.unlink(PPM)
        self.q.cmd("screendump", {"filename": PPM})
        for _ in range(100):
            if os.path.exists(PPM) and os.path.getsize(PPM) > 1000:
                break
            time.sleep(0.05)
        return read_ppm(PPM)


def read_ser():
    return open(SER, "rb").read() if os.path.exists(SER) else b""


def wait_for(pred, timeout=20.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        txt = read_ser()
        if b"TRAP" in txt:
            return txt, False
        if pred(txt):
            return txt, True
        time.sleep(0.1)
    return read_ser(), pred(read_ser())


def main():
    if not os.path.exists(ISO):
        raise SystemExit("GUI ISO yok")
    os.makedirs("/tmp/opencode", exist_ok=True)
    if os.path.exists(QMP):
        os.unlink(QMP)
    shutil.copyfile(OVMF_VARS, VARS)
    open(SER, "w").close()
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = (os.path.join(QROOT, "usr/lib/x86_64-linux-gnu") + ":" +
                              os.path.join(QROOT, "lib/x86_64-linux-gnu") + ":" +
                              env.get("LD_LIBRARY_PATH", ""))
    args = [
        QEMU, "-L", os.path.join(QROOT, "usr/share/qemu"),
        "-cpu", "host", "-smp", "2", "-m", "512", "-machine", "pc",
        "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
        "-drive", f"if=pflash,format=raw,file={VARS}",
        "-cdrom", ISO, "-serial", f"file:{SER}", "-display", "none",
        "-no-reboot", "-qmp", f"unix:{QMP},server=on,wait=off",
    ]
    if os.access("/dev/kvm", os.W_OK):
        args += ["-enable-kvm"]
    proc = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    q = None
    fails = 0
    checks = 0

    def check(name, cond, detail=""):
        nonlocal fails, checks
        checks += 1
        if cond:
            print(f"PASS {name}")
        else:
            print(f"FAIL {name} {detail}")
            fails += 1

    try:
        for _ in range(200):
            if os.path.exists(QMP):
                try:
                    q = QMPClient(QMP)
                    break
                except OSError:
                    pass
            time.sleep(0.05)
        if not q:
            raise SystemExit("QMP soketine baglanilamadi")
        txt, ok = wait_for(lambda b: b"[I3] compositor ready" in b, 70)
        if not ok:
            raise SystemExit("i3 compositor hazir olmadi")
        check("GOP 1920x1080 modu secildi", b"GOP 1920x1080 modu secildi" in txt)
        check("gfx64 1080p arka tampon (2025 sayfa)",
              b"gfx64 backbuffer 1920x1080 pages=2025 [PASS]" in txt)
        check("gpucomp64 1920x1080 2D/3D rasterizer hazir",
              b"gpucomp64 2d/3d rasterizer ready 1920x1080" in txt)

        t = T(q)
        w, h, pix = t.shot(0.5)
        check("QMP ekran 1920x1080", w == 1920 and h == 1080,
              f"ekran={w}x{h}")

        # --- wbench64: 1080p akicilik + GPU 2D telemetrisi ---
        base = len(txt)
        t.cmd("sh wbench64")
        txt, ok = wait_for(lambda b: b"[WBENCH] start" in b[base:], 10)
        check("wbench64 basladi", ok)
        txt, ok = wait_for(lambda b: b"[WBENCH] done" in b[base:], 25)
        check("wbench64 tamamlandi", ok)
        perf = PERF_RE.findall(txt[base:])
        good = [p for p in perf
                if int(p[0]) >= 10 and int(p[1]) >= 50 and int(p[2]) <= 20
                and int(p[4]) == 0 and int(p[8]) > 0 and int(p[13]) >= 1000000]
        check("1080p GPU akicilik (>=50 FPS, p95<=20ms, 0 slow)",
              len(good) >= 1,
              f"ornek={len(perf)} iyi={len(good)} son={perf[-1] if perf else None}")
        if good:
            p = good[-1]
            print(f"  PERF frames={p[0].decode()} fps={p[1].decode()} "
                  f"p95={p[2].decode()}ms slow={p[4].decode()} "
                  f"gpu_quad={p[8].decode()} gpu_px={p[13].decode()}")

        # --- launcher 3D kup: gpu_tri > 0 ---
        base = len(txt)
        t.key("d", ("meta_l",))
        tri_ok = False
        detail = ""
        deadline = time.time() + 6.0
        while time.time() < deadline:
            cur = read_ser()
            lines = PERF_RE.findall(cur[base:])
            if lines:
                p = lines[-1]
                detail = p
                if int(p[9]) > 0:
                    tri_ok = True
                    break
            time.sleep(0.1)
        check("launcher 3D kup gpu_tri>0", tri_ok, f"perf={detail}")
        w2, h2, pix2 = t.shot(0.3)
        check("launcher sonrasi ekran 1920x1080", w2 == 1920 and h2 == 1080,
              f"ekran={w2}x{h2}")
        # 3D kupun kapladigi bolgede ust/sol/sag yuz renklerini ara
        lx = (w2 - 360) // 2
        ly = 40
        cube = 0
        for y in range(ly + 40, ly + 90):
            for x in range(lx + 300, lx + 348):
                c = px(pix2, w2, x, y)
                if c in (rgb(0x4C7899), rgb(0x285577), rgb(0x1C3A54)):
                    cube += 1
        check("launcher 3D kup pikselleri ekranda", cube > 100,
              f"piksel={cube}")

        txt = read_ser()
        check("seri log temiz (TRAP/FAIL yok)",
              b"TRAP" not in txt and b"[FAIL]" not in txt)
        print(f"toplam kontrol: {checks}, hata: {fails}")
        if fails:
            raise SystemExit(1)
        print("SONUC: 1080P GPU 2D/3D KOMPOZIT QMP TEST PASS")
    finally:
        if q:
            q.close()
        try:
            proc.terminate()
            proc.wait(timeout=3)
        except Exception:
            try:
                proc.kill()
            except Exception:
                pass


if __name__ == "__main__":
    main()
