#!/usr/bin/env python3
r"""charOS i3 masaustu QEMU/QMP entegrasyon testi (fare + klavye + piksel).

VirtualBox'ta headless fare enjeksiyonu olmadigi icin gercek PS/2 fare
olaylari (tasma, tiklama, floating pencere surukleme/boyutlandirma) QEMU/QMP
uzerinden dogrulanir; VirtualBox testi ayri scripttedir (vbox_i3_test.py).

Kullanim: python3 scripts/i3_qmp_test.py
Cikti: build/i3_qmp_*.ppm, build/i3_qmp_serial.log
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
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = os.path.join(REPO, "build/i3_qmp_serial.log")
QMP = "/tmp/opencode/i3-qmp.sock"
VARS = "/tmp/opencode/i3-qmp-vars.fd"
PPM = os.path.join(REPO, "build/i3_qmp_shot.ppm")

BG = 0x001D1F21
FOCUS = 0x00285577
UNFOCUS = 0x00333333
BAR_BG = 0x00222222
BAR_ACT = 0x00333333
TERM_BG = 0x00101010
TERM_FG = 0x00E0E0E0
LAUNCH_BRD = 0x004C7899
BLUE = 0x00114488
ORANGE = 0x00884411


class T:
    def __init__(self, qmp):
        self.qmp = qmp
        self.w = 0
        self.h = 0
        self.pix = b""
        self.checks = 0
        self.fails = 0

    def shot(self, settle=0.2):
        time.sleep(settle)
        if os.path.exists(PPM):
            os.unlink(PPM)
        self.qmp.cmd("screendump", {"filename": PPM})
        for _ in range(100):
            if os.path.exists(PPM) and os.path.getsize(PPM) > 1000:
                break
            time.sleep(0.05)
        self.w, self.h, self.pix = read_ppm(PPM)

    def key_down(self, key):
        self.qmp.cmd("input-send-event", {"events": [
            {"type": "key", "data": {
                "down": True, "key": {"type": "qcode", "data": key}}}]})

    def key_up(self, key):
        self.qmp.cmd("input-send-event", {"events": [
            {"type": "key", "data": {
                "down": False, "key": {"type": "qcode", "data": key}}}]})

    def key(self, key, mods=()):
        events = []
        for m in mods:
            events.append({"type": "key", "data": {
                "down": True, "key": {"type": "qcode", "data": m}}})
        events.append({"type": "key", "data": {
            "down": True, "key": {"type": "qcode", "data": key}}})
        events.append({"type": "key", "data": {
            "down": False, "key": {"type": "qcode", "data": key}}})
        for m in reversed(mods):
            events.append({"type": "key", "data": {
                "down": False, "key": {"type": "qcode", "data": m}}})
        self.qmp.cmd("input-send-event", {"events": events})

    def type_text(self, text):
        for ch in text:
            q = "spc" if ch == " " else ch
            self.key(q)
            time.sleep(0.03)

    def mouse_move(self, dx, dy):
        rx, ry = dx, dy
        while rx or ry:
            sx = max(-50, min(50, rx))
            sy = max(-50, min(50, ry))
            rx -= sx
            ry -= sy
            ev = []
            if sx:
                ev.append({"type": "rel", "data": {"axis": "x", "value": sx}})
            if sy:
                ev.append({"type": "rel", "data": {"axis": "y", "value": sy}})
            if ev:
                self.qmp.cmd("input-send-event", {"events": ev})
                time.sleep(0.01)

    def mouse_down(self, btn="left"):
        self.qmp.cmd("input-send-event", {"events": [
            {"type": "btn", "data": {"down": True, "button": btn}}]})
        time.sleep(0.12)

    def mouse_up(self, btn="left"):
        self.qmp.cmd("input-send-event", {"events": [
            {"type": "btn", "data": {"down": False, "button": btn}}]})
        time.sleep(0.12)

    def click(self):
        self.mouse_down()
        self.mouse_up()

    def count_color(self, x0, y0, x1, y1, color):
        want = rgb(color)
        n = 0
        for y in range(max(0, y0), min(self.h, y1)):
            row = y * self.w * 3
            for x in range(max(0, x0), min(self.w, x1)):
                o = row + x * 3
                if (self.pix[o], self.pix[o + 1], self.pix[o + 2]) == want:
                    n += 1
        return n

    def check(self, name, checks, timeout=5.0):
        deadline = time.time() + timeout
        while True:
            self.shot(0.05)
            bad = []
            for label, x, y, want in checks:
                got = px(self.pix, self.w, x, y)
                if got != rgb(want):
                    bad.append((label, x, y, want, got))
            if not bad:
                self.checks += len(checks)
                print(f"PASS {name}")
                return True
            if time.time() >= deadline:
                for label, x, y, want, got in bad:
                    print(f"FAIL {name}/{label} ({x},{y}) got={got} want={rgb(want)}")
                self.checks += len(checks)
                self.fails += len(bad)
                return False
            time.sleep(0.1)

    def check_true(self, name, cond):
        self.checks += 1
        if cond:
            print(f"PASS {name}")
        else:
            print(f"FAIL {name}")
            self.fails += 1


def main():
    if not os.path.exists(ISO):
        raise SystemExit("GUI ISO yok: make build/charos64-gui.iso")
    os.makedirs("/tmp/opencode", exist_ok=True)
    if os.path.exists(QMP):
        os.unlink(QMP)
    shutil.copyfile(OVMF_VARS, VARS)
    with open(SER, "w") as f:
        f.write("")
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
    qmp = None
    try:
        for _ in range(200):
            if os.path.exists(QMP):
                try:
                    qmp = QMPClient(QMP)
                    break
                except OSError:
                    pass
            time.sleep(0.05)
        if not qmp:
            raise SystemExit("QMP soketine baglanilamadi")
        deadline = time.time() + 60
        ready = False
        while time.time() < deadline:
            if proc.poll() is not None:
                break
            txt = open(SER, "rb").read()
            if b"[I3] compositor ready" in txt and b"[I3] window mapped" in txt:
                ready = True
                break
            if b"FAIL" in txt or b"TRAP" in txt:
                break
            time.sleep(0.1)
        if not ready:
            raise SystemExit("i3 compositor hazir olmadi; seri: " + SER)

        t = T(qmp)
        t.shot(1.0)
        w, h = t.w, t.h
        bar_y = h - 24
        ws1x = 4 + 14
        ws2x = 4 + 30 + 14
        ws1c = 4 + 4
        ws2c = 34 + 4
        bar_cy = bar_y + 12
        print(f"ekran: {w}x{h}")

        t.check("i3 baslangic", [
            ("tile odak cerceve", 0, 0, FOCUS),
            ("terminal bg", 300, 300, TERM_BG),
            ("bar bg", 700, bar_y + 4, BAR_BG),
            ("ws1 aktif", ws1c, bar_cy, FOCUS),
            ("ws2 bos", ws2c, bar_cy, BAR_BG),
        ])

        # fare: ws2'ye tikla -> bos alan, ws1'e tikla -> geri
        t.mouse_move(ws2x - w // 2, bar_cy - h // 2)
        time.sleep(0.15)
        t.click()
        t.check("fare ws2", [
            ("ws2 aktif", ws2c, bar_cy, FOCUS),
            ("ws1 pasif", ws1c, bar_cy, BAR_ACT),
            ("bos masaustu", 300, 300, BG),
        ])
        t.mouse_move(ws1x - ws2x, 0)
        time.sleep(0.15)
        t.click()
        t.check("fare ws1", [
            ("ws1 aktif", ws1c, bar_cy, FOCUS),
            ("terminal bg", 300, 300, TERM_BG),
        ])

        # terminal: help yaz + Enter, metin pikselleri artmali
        n0 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.type_text("help")
        t.key("ret")
        time.sleep(0.5)
        t.shot(0.1)
        n1 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("terminal help yazimi", n1 > n0 + 100)

        # Super+d launcher, fare ile DEMO sec
        t.key("d", ("meta_l",))
        t.check("launcher acik", [
            ("launcher cerceve", (w - 360) // 2, 40, LAUNCH_BRD),
            ("launcher bg", (w - 360) // 2 + 300, 50, BAR_BG),
        ])
        lx = w // 2
        ly = 40 + 28 + 22 + 8
        t.mouse_move(lx - ws1x, ly - bar_cy)
        time.sleep(0.2)
        t.click()
        # demo penceresi eslesene kadar bekle
        deadline = time.time() + 10
        while time.time() < deadline:
            txt = open(SER, "rb").read()
            if txt.count(b"[I3] window mapped") >= 2:
                break
            time.sleep(0.1)
        t.shot(0.8)
        t.check("demo tile (2 pencere)", [
            ("sol terminal bg", 300, 300, TERM_BG),
            ("sag demo odak cerceve", w // 2, 0, FOCUS),
        ])
        demo_px = px(t.pix, t.w, w * 3 // 4, 300)
        t.check_true("demo istemci rengi", demo_px in (rgb(BLUE), rgb(ORANGE)))

        # Super + sol fare surukleme: tiling pencere takasi (demo sag -> sol)
        cx, cy = lx, ly
        tx, ty = w * 3 // 4, 400
        t.mouse_move(tx - cx, ty - cy)
        time.sleep(0.15)
        cx, cy = tx, ty
        t.key_down("meta_l")
        time.sleep(0.1)
        t.mouse_down()
        t.mouse_move(w // 4 - tx, 0)
        time.sleep(0.15)
        t.mouse_up()
        cx, cy = w // 4, ty
        t.shot(0.5)
        left_px = px(t.pix, t.w, w // 4, 300)
        right_px = px(t.pix, t.w, w * 3 // 4, 300)
        t.check_true("Super+fare tiling swap (demo sola)",
                     left_px in (rgb(BLUE), rgb(ORANGE)) and right_px == rgb(TERM_BG))
        t.check("swap sonrasi odak/kenarlik", [
            ("sol odakli", 0, 0, FOCUS),
            ("sag odaksiz", w // 2, 0, UNFOCUS),
        ])
        # Geri takas: demo (sol) -> sag; odak demo'da kalir
        t.mouse_down()
        t.mouse_move(w * 3 // 4 - w // 4, 0)
        time.sleep(0.15)
        t.mouse_up()
        t.key_up("meta_l")
        cx, cy = w * 3 // 4, ty
        t.shot(0.5)
        left_px = px(t.pix, t.w, w // 4, 300)
        right_px = px(t.pix, t.w, w * 3 // 4, 300)
        t.check_true("Super+fare tiling swap geri",
                     left_px == rgb(TERM_BG) and right_px in (rgb(BLUE), rgb(ORANGE)))
        t.check("swap geri odak/kenarlik", [
            ("sol odaksiz", 0, 0, UNFOCUS),
            ("sag odakli", w // 2, 0, FOCUS),
        ])
        # imleci floating testinin bekledigi konuma (launcher tiklamasi) dondur
        t.mouse_move(lx - cx, ly - cy)
        time.sleep(0.15)

        # Super + sag fare surukleme: tiling pencere boyutlandirma (demo sagda)
        tx2, ty2 = w * 3 // 4, 400
        t.mouse_move(tx2 - lx, ty2 - ly)
        time.sleep(0.15)
        t.key_down("meta_l")
        time.sleep(0.1)
        t.mouse_down("right")
        t.mouse_move(150, 0)
        time.sleep(0.15)
        t.mouse_up("right")
        t.key_up("meta_l")
        t.shot(0.6)
        boundary_px = px(t.pix, t.w, w * 3 // 4 - 80, 300)
        t.check_true("Super+sag fare tiling resize",
                     boundary_px in (rgb(BLUE), rgb(ORANGE)))
        t.check("resize sonrasi sag pencere odakli", [
            ("sag odakli", w // 2, 0, FOCUS),
        ])
        # imleci tekrar launcher konumuna dondur
        t.mouse_move(lx - (tx2 + 150), ly - ty2)
        time.sleep(0.15)

        # Super+Shift+space -> floating
        t.key("spc", ("meta_l", "shift"))
        t.shot(0.5)
        fw, fh = w * 60 // 100, (h - 24) * 60 // 100
        fx, fy = (w - fw) // 2, ((h - 24) - fh) // 2
        t.check("floating ac", [
            ("floating cerceve", fx, fy, FOCUS),
            ("floating baslik", fx + 60, fy + 10, FOCUS),
            ("arkada terminal", 40, 40, TERM_BG),
        ])

        # fare ile floating basliktan surukle (+100,+50)
        # imlec launcher tiklamasindan sonra (lx, ly) konumunda
        tx, ty = fx + 140, fy + 10
        t.mouse_move(tx - lx, ty - ly)
        time.sleep(0.15)
        t.mouse_down()
        t.mouse_move(100, 50)
        t.mouse_up()
        t.shot(0.5)
        nx, ny = fx + 100, fy + 50
        t.check("fare ile floating tasi", [
            ("yeni cerceve", nx, ny, FOCUS),
            ("eski yer terminal", fx + 5, fy + 5, TERM_BG),
            ("yeni baslik", nx + 60, ny + 10, FOCUS),
        ])

        # sag kenardan +40 genislet
        # imlec su an (tx+100, ty+50) = (nx+140, ny+10)
        ex, ey = nx + fw - 1, ny + fh // 2
        cur_x, cur_y = tx + 100, ty + 50
        t.mouse_move(ex - cur_x, ey - cur_y)
        time.sleep(0.15)
        t.mouse_down()
        t.mouse_move(40, 0)
        t.mouse_up()
        t.shot(0.8)
        px_after = px(t.pix, t.w, nx + fw + 25, ny + fh // 2)
        t.check_true("fare ile floating resize",
                     px_after in (rgb(BLUE), rgb(ORANGE)))
        cur_x, cur_y = ex + 40, ey

        # floating kapatma dugmesi (sag ust X)
        cbx = nx + (fw + 40) - 2 - 8
        cby = ny + 2 + 9
        t.mouse_move(cbx - cur_x, cby - cur_y)
        time.sleep(0.2)
        t.click()
        deadline = time.time() + 8
        while time.time() < deadline:
            txt = open(SER, "rb").read()
            if b"[I3] window closed" in txt:
                break
            time.sleep(0.1)
        t.shot(0.8)
        t.check("fare ile floating kapat", [
            ("demo yok (terminal bg)", nx + fw + 25, ny + fh // 2, TERM_BG),
            ("terminal tam genislik", 1000, 300, TERM_BG),
        ])
        # bar'da demo basligi kalmadi, TERM odakli
        txt = open(SER, "rb").read()
        t.check_true("kapanma sonrasi ghost yok", b"[I3] window closed" in txt)

        print(f"toplam kontrol: {t.checks}, hata: {t.fails}")
        if t.fails:
            raise SystemExit(1)
        print("SONUC: I3 QMP TEST PASS")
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
