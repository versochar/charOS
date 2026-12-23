#!/usr/bin/env python3
r"""charOS i3 config kapsami QEMU/QMP testi.

Varsayilan olmayan bir /boot/i3.conf + /boot/i3.d/extra.conf ile gecici ISO
uretir; 64KB config yolu, include, client/bar renkleri, font olcegi,
baslangic exec ve workspace gecisinde client.background davranisini
piksel + seri log ile dogrular.

Kullanim: python3 scripts/i3_config_qmp_test.py
"""
import json
import os
import shutil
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
EFI_IMG = os.path.join(REPO, "build/uefi64/efiboot-gui.img")
TMP = "/tmp/opencode/i3cfg_test"
SER = os.path.join(TMP, "serial.log")
QMP = os.path.join(TMP, "qmp.sock")
VARS = os.path.join(TMP, "vars.fd")
PPM = os.path.join(REPO, "build/i3cfg_custom.ppm")
PPM2 = os.path.join(REPO, "build/i3cfg_custom_ws2.ppm")
ISO = os.path.join(TMP, "custom.iso")

FOCUS_BORDER = 0x112233
UNFOCUS_BORDER = 0x778899
BAR_BG = 0x010203
WS_FOCUS = 0x102030
WS_ACTIVE = 0x303030
WS_INACTIVE = 0x202020
CLIENT_BG = 0x0a0b0c


def run(*args, check=True):
    r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       text=True)
    if check and r.returncode != 0:
        raise RuntimeError(f"{' '.join(args)} -> {r.returncode}: {r.stderr.strip()}")
    return r


class T:
    def __init__(self, qmp):
        self.qmp = qmp
        self.w = self.h = 0
        self.pix = b""
        self.checks = 0
        self.fails = 0

    def shot(self, path, settle=0.3):
        time.sleep(settle)
        if os.path.exists(path):
            os.unlink(path)
        self.qmp.cmd("screendump", {"filename": path})
        for _ in range(100):
            if os.path.exists(path) and os.path.getsize(path) > 1000:
                break
            time.sleep(0.05)
        self.w, self.h, self.pix = read_ppm(path)

    def key(self, key, mods=()):
        ev = []
        for m in mods:
            ev.append({"type": "key", "data": {
                "down": True, "key": {"type": "qcode", "data": m}}})
        ev.append({"type": "key", "data": {
            "down": True, "key": {"type": "qcode", "data": key}}})
        ev.append({"type": "key", "data": {
            "down": False, "key": {"type": "qcode", "data": key}}})
        for m in reversed(mods):
            ev.append({"type": "key", "data": {
                "down": False, "key": {"type": "qcode", "data": m}}})
        self.qmp.cmd("input-send-event", {"events": ev})

    def check(self, name, checks):
        bad = []
        for label, x, y, want in checks:
            got = px(self.pix, self.w, x, y)
            if got != rgb(want):
                bad.append((label, x, y, want, got))
        self.checks += len(checks)
        if bad:
            for label, x, y, want, got in bad:
                print(f"FAIL {name}/{label} ({x},{y}) got={got} want={rgb(want)}")
            self.fails += len(bad)
        else:
            print(f"PASS {name}")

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

    def check_true(self, name, cond, detail=""):
        self.checks += 1
        if cond:
            print(f"PASS {name}")
        else:
            print(f"FAIL {name} {detail}")
            self.fails += 1


def build_custom_iso():
    if not os.path.exists(EFI_IMG):
        raise SystemExit("build/uefi64/efiboot-gui.img yok; once make build/charos64-gui.iso")
    shutil.rmtree(TMP, ignore_errors=True)
    os.makedirs(TMP, exist_ok=True)
    img = os.path.join(TMP, "efiboot-gui.img")
    shutil.copyfile(EFI_IMG, img)
    base = open(os.path.join(REPO, "user/gui/i3.conf")).read()
    pad = ("# " + ("x" * 70) + "\n") * 90  # > 6KB yorum: 4096 siniri asilir
    custom = pad + base + (
        "\n# --- test override ---\n"
        "font pango:monospace 14\n"
        "client.focused #112233 #445566 #ffffff #2e9ef4\n"
        "client.unfocused #778899 #aabbcc #dddddd #292d2e\n"
        "client.background #0a0b0c\n"
        "bar {\n"
        "  position bottom\n"
        "  font pango:monospace 14\n"
        "  status_command echo \"<span foreground='#ff0000'>charOS</span>\"\n"
        "  colors {\n"
        "    background #010203\n"
        "    statusline #ffffff\n"
        "    separator #666666\n"
        "    focused_workspace #102030 #ffffff\n"
        "    active_workspace #303030 #ffffff\n"
        "    inactive_workspace #202020 #aaaaaa\n"
        "    urgent_workspace #900000 #ffffff\n"
        "    binding_mode #900000 #ffffff\n"
        "  }\n"
        "}\n"
        "exec i3msg64\n"
        "exec wlpad64 --title DiskApp\n"
        "include /etc/i3/conf.d/extra.conf\n"
    )
    conf = os.path.join(TMP, "i3.conf")
    open(conf, "w").write(custom)
    extra = os.path.join(TMP, "extra.conf")
    open(extra, "w").write("bindsym $mod+p exec i3msg64\n")
    run("mcopy", "-o", "-i", img, conf, "::/boot/i3.conf")
    # FAT 8.3 kisa adi I3.D; loader64 UEFI tarafinda \boot\i3.d okur.
    run("mmd", "-i", img, "::/boot/I3.D", check=False)
    run("mcopy", "-o", "-i", img, extra, "::/boot/I3.D/extra.conf")
    run("xorriso", "-as", "mkisofs", "-o", ISO, "-e", "efiboot-gui.img",
        "-no-emul-boot", "-V", "CHAROS64_GUI", TMP)
    return len(custom)


def main():
    conf_len = build_custom_iso()
    shutil.copyfile(OVMF_VARS, VARS)
    open(SER, "w").close()
    if os.path.exists(QMP):
        os.unlink(QMP)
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
        deadline = time.time() + 70
        txt = b""
        while time.time() < deadline:
            if proc.poll() is not None:
                break
            txt = open(SER, "rb").read() if os.path.exists(SER) else b""
            if (b"[I3] compositor ready" in txt and
                    txt.count(b"[I3] window mapped") >= 2 and
                    b"[I3MSG] done" in txt and
                    b"[WLPAD] disk ELF app up" in txt and
                    b"[I3] config file" in txt):
                break
            if b"FAIL" in txt or b"TRAP" in txt:
                break
            time.sleep(0.1)
        txt = open(SER, "rb").read() if os.path.exists(SER) else b""
        if b"[I3] compositor ready" not in txt or b"[I3MSG] done" not in txt:
            raise SystemExit("ozel config ortami hazir olmadi; seri: " + SER)

        t = T(qmp)
        t.shot(PPM, 1.0)
        w, h = t.w, t.h
        bar_y = h - 24
        ws1c, ws2c = 8, 38
        bar_cy = bar_y + 12
        print(f"ekran: {w}x{h} config={conf_len}B")

        log = txt
        bundle_entries_ok = False
        for l in log.split(b"\n"):
            if b"i3.conf bundle entries=" in l:
                try:
                    n = int(l.split(b"entries=")[1].split()[0])
                    bundle_entries_ok = n >= 4
                except Exception:
                    pass
        t.check_true("buyuk config (>4KB) + include yuklendi",
                     bundle_entries_ok and
                     b"includes=2" in log and
                     b"rules=1 assigns=1" in log and
                     b"errors=0" in log,
                     str([l for l in log.split(b"\n") if b"config file" in l or b"bundle" in l]))
        # satir sayisi > 150 (90 yorum + default 76 + override)
        lines_ok = False
        for l in log.split(b"\n"):
            if b"[I3] config file" in l and b"lines=" in l:
                try:
                    n = int(l.split(b"lines=")[1].split()[0])
                    lines_ok = n > 90 and conf_len > 4096
                    print(f"config lines={n} bytes={conf_len}")
                except Exception:
                    pass
        t.check_true("buyuk config (>4KB) satirlari islendi", lines_ok)
        t.check_true("baslangic exec i3msg64 calisti",
                     b"[I3] startup exec: i3msg64" in log and
                     b"[I3MSG] done" in log)
        t.check_true("disk ELF exec (/boot/apps/wlpad64)",
                     b"exec app from /boot/apps: wlpad64" in log and
                     b"[WLPAD] disk ELF app up" in log)
        pad_bg = t.count_color(0, 0, w, h, 0x1A2B3C)
        pad_bar = t.count_color(0, 0, w, h, 0x3366CC)
        t.check_true("disk ELF uygulamasi cizildi", pad_bg > 500 and pad_bar > 200,
                     f"bg={pad_bg} bar={pad_bar}")
        # get_tree JSON gecerliligi
        tree_ok = False
        for l in log.split(b"\n"):
            if l.startswith(b"[I3MSG] get_tree: "):
                try:
                    obj = json.loads(l[len(b"[I3MSG] get_tree: "):].decode())
                    tree_ok = obj.get("type") == "root" and "nodes" in obj
                except Exception:
                    tree_ok = False
        t.check_true("get_tree gecerli JSON", tree_ok)

        t.check("client.focused/unfocused + bar renkleri", [
            ("sol odaksiz cerceve", 0, 0, UNFOCUS_BORDER),
            ("sag odakli cerceve", w // 2, 0, FOCUS_BORDER),
            ("bar bg", 700, bar_y + 4, BAR_BG),
            ("ws1 aktif bg", ws1c, bar_cy, WS_FOCUS),
            ("ws2 pasif bg", ws2c, bar_cy, WS_INACTIVE),
        ])
        fg_pixels = t.count_color(4, bar_y + 3, 32, bar_y + 21, 0xFFFFFF)
        t.check_true("font 14 -> 2x bar yazimi", fg_pixels > 30,
                     f"fg_pixels={fg_pixels}")
        red_pixels = t.count_color(w - 130, bar_y + 2, w, bar_y + 22, 0xFF0000)
        t.check_true("status_command + renkli markup", red_pixels > 20,
                     f"red_pixels={red_pixels}")
        t.check_true("status_command harici surec (wsh64 PTY)",
                     b"[I3] status proc pid=" in log and
                     b"cmd=echo" in log and
                     b"syscall table 136/136 [PASS]" in log,
                     str([l for l in log.split(b"\n") if b"status proc" in l or b"syscall table" in l]))

        # Super+2: bos ws2'de client.background gorunur
        t.key("2", ("meta_l",))
        t.shot(PPM2, 0.7)
        t.check("client.background + ws gecis renkleri", [
            ("bos masaustu bg", w // 2, 300, CLIENT_BG),
            ("ws2 aktif bg", ws2c, bar_cy, WS_FOCUS),
            ("ws1 kullanilan pasif bg", ws1c, bar_cy, WS_ACTIVE),
        ])

        print(f"toplam kontrol: {t.checks}, hata: {t.fails}")
        if t.fails:
            raise SystemExit(1)
        print("SONUC: I3 CONFIG QMP TEST PASS")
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
