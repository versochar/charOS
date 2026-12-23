#!/usr/bin/env python3
r"""charOS i3 masaustu VirtualBox testi + ekran goruntuleri.

VirtualBox UEFI VM'inde build/charos64-gui.iso'yu baslatir, klavye ile i3
kisayollarini ve terminal komutlarini surer, her adimda VBoxManage
screenshotpng ile PNG alir ve pikselleri dogrular. Ekran goruntuleri
build/vbox_i3/ altina kaydedilir.

Kullanim: python3 scripts/vbox_i3_test.py
"""
import os
import shutil
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
ISO = os.path.join(REPO, "build/charos64-gui.iso")
OUT = os.path.join(REPO, "build/vbox_i3")
SER = "/tmp/opencode/vbox/i3-serial.log"
VM = "charOS-i3"
VBM = "VBoxManage"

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


def run(*args, check=True):
    r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       text=True)
    if check and r.returncode != 0:
        raise RuntimeError(f"{' '.join(args)} -> {r.returncode}: {r.stderr.strip()}")
    return r


def read_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise RuntimeError("gecersiz PNG")
    w = int.from_bytes(data[16:20], "big")
    h = int.from_bytes(data[20:24], "big")
    raw = subprocess.check_output([
        "ffmpeg", "-v", "error", "-i", path,
        "-f", "rawvideo", "-pix_fmt", "rgb24", "-"
    ])
    if len(raw) < w * h * 3:
        raise RuntimeError("ffmpeg RGB cikti kisa")
    return w, h, raw


def rgb(v):
    return (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF


class VB:
    def __init__(self):
        self.w = 0
        self.h = 0
        self.pix = b""
        self.checks = 0
        self.fails = 0
        self.n = 0

    def key(self, seq):
        run(VBM, "controlvm", VM, "keyboardputscancode", *seq)

    def putstr(self, s):
        run(VBM, "controlvm", VM, "keyboardputstring", s)

    def super_key(self, make, shift=False, extra=()):
        seq = ["e0", "5b"]
        if shift:
            seq += ["2a"]
        seq += extra
        seq += [make, "%02x" % (int(make, 16) | 0x80)]
        if shift:
            seq += ["aa"]
        seq += ["e0", "db"]
        self.key(seq)

    def enter(self):
        self.key(["1c", "9c"])

    def wait_log(self, needle, timeout=8.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            data = open(SER, "rb").read() if os.path.exists(SER) else b""
            if needle in data:
                return data
            time.sleep(0.1)
        return open(SER, "rb").read() if os.path.exists(SER) else b""

    def shot(self, name, settle=0.35):
        time.sleep(settle)
        self.n += 1
        path = os.path.join(OUT, name)
        run(VBM, "controlvm", VM, "screenshotpng", path)
        for _ in range(50):
            if os.path.exists(path) and os.path.getsize(path) > 1000:
                break
            time.sleep(0.05)
        self.w, self.h, self.pix = read_png(path)
        return path

    def px(self, x, y):
        o = (y * self.w + x) * 3
        return self.pix[o], self.pix[o + 1], self.pix[o + 2]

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
            bad = []
            for label, x, y, want in checks:
                got = self.px(x, y)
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
            time.sleep(0.2)
            self.shot("_tmp.png", 0.05)

    def check_true(self, name, cond):
        self.checks += 1
        if cond:
            print(f"PASS {name}")
        else:
            print(f"FAIL {name}")
            self.fails += 1


def wait_serial(needles, timeout=60):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if os.path.exists(SER):
            txt = open(SER, "rb").read()
            if all(n in txt for n in needles):
                return txt
            if b"FAIL" in txt or b"TRAP" in txt:
                break
        time.sleep(0.15)
    return open(SER, "rb").read() if os.path.exists(SER) else b""


def setup_vm():
    os.makedirs(OUT, exist_ok=True)
    os.makedirs("/tmp/opencode/vbox", exist_ok=True)
    if not os.path.exists(ISO):
        raise SystemExit("GUI ISO yok: make build/charos64-gui.iso")
    vms = run(VBM, "list", "vms", check=False).stdout
    if f'"{VM}"' not in vms:
        run(VBM, "createvm", "--name", VM, "--ostype", "Other_64", "--register")
    run(VBM, "controlvm", VM, "poweroff", check=False)
    time.sleep(1.5)
    run(VBM, "modifyvm", VM,
        "--memory", "1024", "--cpus", "2", "--vram", "64",
        "--graphicscontroller", "vmsvga", "--accelerate3d", "off",
        "--firmware", "efi64", "--boot1", "dvd", "--boot2", "none",
        "--boot3", "none", "--boot4", "none",
        "--nic1", "none", "--audio-enabled", "off", "--usb", "off",
        "--mouse", "ps2", "--keyboard", "ps2",
        "--uart1", "0x3F8", "4", "--uartmode1", "file", SER)
    ctl = run(VBM, "showvminfo", VM, "--machinereadable", check=False).stdout
    if 'storagecontrollername0="SATA"' not in ctl:
        run(VBM, "storagectl", VM, "--name", "SATA", "--add", "sata",
            "--controller", "IntelAhci")
    run(VBM, "storageattach", VM, "--storagectl", "SATA", "--port", "0",
        "--device", "0", "--type", "dvddrive", "--medium", ISO)
    if os.path.exists(SER):
        os.unlink(SER)
    run(VBM, "startvm", VM, "--type", "headless")


def main():
    setup_vm()
    try:
        txt = wait_serial([b"[I3] compositor ready", b"[I3] window mapped"], 60)
        if b"[I3] compositor ready" not in txt or b"[I3] window mapped" not in txt:
            raise SystemExit("i3 masaustu hazir olmadi; seri: " + SER)
        t = VB()
        t.shot("01_boot.png", 1.5)
        w, h = t.w, t.h
        bar_y = h - 24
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

        # i3-msg IPC: terminalden get_version / workspace / reload
        t.putstr("i3-msg get_version")
        time.sleep(0.2)
        t.enter()
        deadline = time.time() + 8
        while time.time() < deadline:
            if b"[I3] ipc: get_version" in open(SER, "rb").read():
                break
            time.sleep(0.1)
        t.shot("15_i3msg_version.png", 0.8)
        log = open(SER, "rb").read()
        t.check_true("i3-msg get_version IPC", b"[I3] ipc: get_version" in log)

        t.putstr("i3-msg workspace 2")
        time.sleep(0.2)
        t.enter()
        deadline = time.time() + 8
        while time.time() < deadline:
            if b"[I3] ipc: workspace 2" in open(SER, "rb").read():
                break
            time.sleep(0.1)
        t.shot("16_i3msg_ws2.png", 0.7)
        t.check("i3-msg workspace 2", [
            ("ws2 aktif", ws2c, bar_cy, FOCUS),
            ("ws1 pasif", ws1c, bar_cy, BAR_ACT),
            ("bos masaustu", 512, 300, BG),
        ])
        # ws2 bos; terminal ws1'de. Super+1 ile geri don, sonra IPC ile
        # workspace 1 (no-op basari) ve reload komutlarini terminalden dene.
        t.super_key("02")
        time.sleep(0.3)
        t.putstr("i3-msg workspace 1")
        time.sleep(0.2)
        t.enter()
        deadline = time.time() + 8
        while time.time() < deadline:
            if b"[I3] ipc: workspace 1" in open(SER, "rb").read():
                break
            time.sleep(0.1)
        t.shot("17_i3msg_back.png", 0.7)
        t.check("i3-msg workspace 1", [
            ("ws1 aktif", ws1c, bar_cy, FOCUS),
            ("terminal bg", 300, 300, TERM_BG),
        ])
        t.putstr("i3-msg reload")
        time.sleep(0.2)
        t.enter()
        deadline = time.time() + 8
        while time.time() < deadline:
            if b"[I3] config reloaded" in open(SER, "rb").read():
                break
            time.sleep(0.1)
        t.shot("18_i3msg_reload.png", 0.7)
        log = open(SER, "rb").read()
        t.check_true("i3-msg reload", b"[I3] config reloaded" in log)

        # ayri surec i3msg64 istemcisi: Super+m
        t.super_key("32")
        deadline = time.time() + 8
        while time.time() < deadline:
            if b"[I3MSG] done" in open(SER, "rb").read():
                break
            time.sleep(0.1)
        log = open(SER, "rb").read()
        t.check_true("Super+m i3msg64 istemcisi",
                     b"[I3MSG] get_version" in log and b"[I3MSG] done" in log)
        bundle_entries_ok = False
        for l in log.split(b"\n"):
            if b"i3.conf bundle entries=" in l:
                try:
                    bundle_entries_ok = int(l.split(b"entries=")[1].split()[0]) >= 3
                except Exception:
                    pass
        t.check_true("config include + for_window/assign + renk/font parse",
                     bundle_entries_ok and
                     b"rules=1 assigns=1 includes=1" in log and
                     b"errors=0" in log)
        t.check_true("tam i3 JSON (get_version/get_tree)",
                     b'"loaded_config_file_name":"/etc/i3/config"' in log and
                     b'"type":"root"' in log and
                     b'"floating_nodes":[' in log and
                     b'"type":"workspace"' in log)

        # 31+ karakter i3-msg (parcali IPC) + keyfi exec argv + for_window criteria
        n_before = log.count(b"[I3] window mapped")
        t.putstr("i3-msg exec wldemo64 --title ChunkedDemo")
        time.sleep(0.2)
        t.enter()
        deadline = time.time() + 10
        while time.time() < deadline:
            log = open(SER, "rb").read()
            if b"[I3] for_window match" in log and \
                    log.count(b"[I3] window mapped") > n_before:
                break
            time.sleep(0.1)
        t.shot("19_for_window_floating.png", 0.9)
        t.check("31+ karakter IPC + exec argv + for_window floating", [
            ("floating cerceve", 205, 149, FOCUS),
            ("floating baslik", 250, 160, FOCUS),
            ("arkada terminal", 20, 20, TERM_BG),
        ])
        log = open(SER, "rb").read()
        t.check_true("chunked komut + for_window logu",
                     b'[I3] exec: wldemo64 --title ChunkedDemo' in log and
                     b"[I3] for_window match" in log)
        t.super_key("10", shift=True)
        t.wait_log(b"[I3] window closed", 6)
        t.shot("19b_floating_closed.png", 0.6)
        t.check("floating kapatma sonrasi terminal", [
            ("odak cerceve", 0, 0, FOCUS),
            ("terminal bg", 300, 300, TERM_BG),
        ])

        # keyfi shell komutu exec: wlterm64 -c "echo ..." (bilinmeyen program)
        n_before = open(SER, "rb").read().count(b"[I3] window mapped")
        t.putstr("i3-msg exec echo chunked-ok-very-long-command")
        time.sleep(0.2)
        t.enter()
        deadline = time.time() + 10
        while time.time() < deadline:
            log = open(SER, "rb").read()
            if log.count(b"[I3] window mapped") > n_before:
                break
            time.sleep(0.1)
        t.shot("20_exec_shell_terminal.png", 0.9)
        t.check("exec shell komutu yeni terminal acti", [
            ("sol terminal odaksiz", 0, 0, UNFOCUS),
            ("sag terminal odakli", 512, 0, FOCUS),
            ("sag terminal bg", 800, 300, TERM_BG),
        ])
        log = open(SER, "rb").read()
        t.check_true("exec shell logu",
                     b"[I3] exec: echo chunked-ok-very-long-command" in log)
        t.super_key("10", shift=True)
        t.wait_log(b"[I3] window closed", 6)
        t.shot("20b_exec_terminal_closed.png", 0.6)
        t.check("exec terminal kapatma", [
            ("odak cerceve", 0, 0, FOCUS),
            ("terminal bg", 300, 300, TERM_BG),
        ])

        # assign criteria: AssignedDemo -> workspace 2 (odak ws1'de kalir)
        n_before = open(SER, "rb").read().count(b"[I3] window mapped")
        t.putstr("i3-msg exec wldemo64 --title AssignedDemo")
        time.sleep(0.2)
        t.enter()
        deadline = time.time() + 10
        while time.time() < deadline:
            log = open(SER, "rb").read()
            if b"[I3] assign win=" in log and \
                    log.count(b"[I3] window mapped") > n_before:
                break
            time.sleep(0.1)
        t.shot("21_assigned_ws2.png", 0.7)
        t.check("assign criteria ws2'ye gonderdi", [
            ("ws1 hala aktif", ws1c, bar_cy, FOCUS),
            ("ws2 kullaniliyor", ws2c, bar_cy, BAR_ACT),
            ("terminal bg", 300, 300, TERM_BG),
        ])
        t.super_key("03")
        t.shot("22_assigned_view.png", 0.7)
        assigned_px = t.px(512, 300)
        t.check_true("assign edilen pencere ws2'de",
                     assigned_px in (rgb(BLUE), rgb(ORANGE)))
        t.super_key("10", shift=True)
        t.wait_log(b"[I3] window closed", 6)
        t.super_key("02")
        time.sleep(0.3)
        t.shot("22b_back_ws1.png", 0.6)
        t.check("assign sonrasi ws1 terminal", [
            ("ws1 aktif", ws1c, bar_cy, FOCUS),
            ("terminal bg", 300, 300, TERM_BG),
        ])

        # mark + get_marks
        t.putstr("i3-msg mark termmark")
        time.sleep(0.2)
        t.enter()
        t.wait_log(b"[I3] ipc: mark termmark", 6)
        t.putstr("i3-msg get_marks")
        time.sleep(0.2)
        t.enter()
        t.wait_log(b"[I3] ipc: get_marks", 6)
        t.shot("23_marks.png", 0.7)
        t.super_key("32")  # Super+m: i3msg64 get_marks seri loga yazar
        log = t.wait_log(b"[I3MSG] get_marks: [\"termmark\"]", 8)
        t.check_true("mark + get_marks JSON", b'["termmark"]' in log)

        # scratchpad: ScratchDemo'yu tasi/gizle, goster, tekrar gizle, kapat
        n_before = open(SER, "rb").read().count(b"[I3] window mapped")
        t.putstr("i3-msg exec wldemo64 --title ScratchDemo")
        time.sleep(0.2)
        t.enter()
        deadline = time.time() + 10
        while time.time() < deadline:
            log = open(SER, "rb").read()
            if log.count(b"[I3] window mapped") > n_before:
                break
            time.sleep(0.1)
        t.shot("23b_scratch_before.png", 0.7)
        # demo odakli; Super+Shift+minus -> move scratchpad
        t.super_key("0c", shift=True)
        t.shot("24_scratchpad_hidden.png", 0.8)
        t.check("Super+Shift+minus scratchpad'e tasi", [
            ("odak terminal", 0, 0, FOCUS),
            ("terminal bg", 300, 300, TERM_BG),
        ])
        # Super+minus -> scratchpad show (floating)
        t.super_key("0c")
        t.shot("25_scratchpad_shown.png", 0.8)
        t.check("Super+minus scratchpad show", [
            ("floating cerceve", 205, 149, FOCUS),
            ("floating baslik", 250, 160, FOCUS),
        ])
        # odakli scratchpad'te Super+minus -> gizle
        t.super_key("0c")
        t.shot("25b_scratchpad_hidden2.png", 0.7)
        t.check("Super+minus scratchpad gizle", [
            ("odak terminal", 0, 0, FOCUS),
            ("terminal bg", 300, 300, TERM_BG),
        ])
        # tekrar goster ve kapat
        t.super_key("0c")
        time.sleep(0.5)
        t.super_key("10", shift=True)
        t.wait_log(b"[I3] window closed", 6)
        t.shot("25c_scratch_closed.png", 0.7)
        t.check("scratchpad pencere kapatma", [
            ("odak terminal", 0, 0, FOCUS),
            ("terminal bg", 300, 300, TERM_BG),
        ])

        # event subscribe: i3event64 (Super+Shift+m) + workspace gecisleri
        t.super_key("32", shift=True)
        t.wait_log(b"[I3EVENT] subscribed mask=", 8)
        t.super_key("03")
        time.sleep(0.3)
        t.super_key("02")
        log = t.wait_log(b"[I3EVENT] done", 10)
        t.shot("26_events.png", 0.6)
        t.check_true("i3 IPC event subscribe (workspace/binding)",
                     b"[I3EVENT] workspace: {\"change\":\"focus\"" in log and
                     b"[I3EVENT] done events=" in log)

        n0 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.putstr("help")
        time.sleep(0.2)
        t.enter()
        t.shot("02_terminal_help.png", 0.8)
        n1 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("terminal help yazimi", n1 > n0 + 100)

        t.putstr("echo i3-ok")
        time.sleep(0.2)
        t.enter()
        t.shot("03_echo.png", 0.6)
        n2 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("terminal echo komutu", n2 > n1)

        # Super+v (dikey split) + Super+Return (yeni terminal)
        t.super_key("2f")
        time.sleep(0.2)
        t.super_key("1c")
        deadline = time.time() + 10
        while time.time() < deadline:
            if open(SER, "rb").read().count(b"[I3] window mapped") >= 2:
                break
            time.sleep(0.1)
        t.shot("04_split_vertical.png", 1.0)
        t.check("Super+v + Super+Return dikey split", [
            ("ust pencere odaksiz", 0, 0, UNFOCUS),
            ("alt pencere odakli", 0, 373, FOCUS),
            ("ust terminal bg", 300, 100, TERM_BG),
            ("alt terminal bg", 300, 600, TERM_BG),
        ])

        # Super+d launcher
        t.super_key("20")
        t.shot("05_launcher.png", 0.5)
        t.check("Super+d launcher", [
            ("launcher cerceve", (w - 360) // 2, 40, LAUNCH_BRD),
            ("launcher bg", (w - 360) // 2 + 300, 50, BAR_BG),
        ])
        t.putstr("2")
        deadline = time.time() + 10
        while time.time() < deadline:
            if open(SER, "rb").read().count(b"[I3] window mapped") >= 3:
                break
            time.sleep(0.1)
        t.shot("06_three_tiled.png", 1.2)
        demo_px = t.px(512, 650)
        t.check_true("demo alt bantta", demo_px in (rgb(BLUE), rgb(ORANGE)))
        t.check("uc pencere dikey yigin", [
            ("ust odaksiz", 0, 0, UNFOCUS),
            ("alt bant odakli", 0, 498, FOCUS),
            ("ust terminal bg", 300, 100, TERM_BG),
            ("orta terminal bg", 300, 350, TERM_BG),
        ])

        # calisma alani: Super+2, Super+1
        t.super_key("03")
        t.shot("07_ws2.png", 0.6)
        t.check("Super+2 bos calisma alani", [
            ("ws2 aktif", ws2c, bar_cy, FOCUS),
            ("ws1 pasif", ws1c, bar_cy, BAR_ACT),
            ("bos masaustu", 512, 300, BG),
        ])
        t.super_key("02")
        t.shot("08_ws1_back.png", 0.6)
        demo_px = t.px(512, 650)
        t.check("Super+1 geri donus", [
            ("ws1 aktif", ws1c, bar_cy, FOCUS),
        ])
        t.check_true("ws1 pencereler geri", demo_px in (rgb(BLUE), rgb(ORANGE)))

        # floating + fullscreen + geri
        t.super_key("39", shift=True)
        t.shot("09_floating.png", 0.6)
        t.check("Super+Shift+space floating", [
            ("floating cerceve", 205, 149, FOCUS),
            ("floating baslik", 250, 160, FOCUS),
            ("arkada terminal", 20, 20, TERM_BG),
        ])
        t.super_key("21")
        t.shot("10_fullscreen.png", 0.6)
        fs_px = t.px(10, 750)
        t.check_true("Super+f fullscreen (bar gizli)", fs_px in (rgb(BLUE), rgb(ORANGE)))
        t.super_key("21")
        time.sleep(0.3)
        t.super_key("39", shift=True)
        t.shot("11_tile_back.png", 0.6)
        t.check("floating kapat / eski konteyner (3 dikey)", [
            ("ws1 bar", ws1c, bar_cy, FOCUS),
            ("ust odaksiz", 0, 0, UNFOCUS),
            ("alt bant odakli", 0, 498, FOCUS),
            ("ust terminal bg", 300, 100, TERM_BG),
            ("orta terminal bg", 300, 350, TERM_BG),
        ])
        tile_px = t.px(512, 650)
        t.check_true("demo eski alt konumda", tile_px in (rgb(BLUE), rgb(ORANGE)))

        # resize modu: Super+r, Up x3 (dikey demo buyur), Enter
        t.super_key("13")
        time.sleep(0.3)
        t.shot("12_resize_mode.png", 0.3)
        for _ in range(3):
            t.key(["e0", "48", "e0", "c8"])
            time.sleep(0.1)
        t.enter()
        t.shot("13_resized.png", 0.6)
        res_px = t.px(512, 430)
        t.check_true("Super+r resize (demo buyudu)", res_px in (rgb(BLUE), rgb(ORANGE)))
        t.check("resize sonrasi ust terminal", [
            ("ust terminal bg", 300, 100, TERM_BG),
        ])

        # Super+Shift+q demo kapat; ghost kalmamali
        t.super_key("10", shift=True)
        deadline = time.time() + 8
        while time.time() < deadline:
            if b"[I3] window closed" in open(SER, "rb").read():
                break
            time.sleep(0.1)
        t.shot("14_closed.png", 0.8)
        t.check("Super+Shift+q kapat (ghost yok)", [
            ("demo bolgesi terminal bg", 512, 650, TERM_BG),
            ("sag bolge terminal bg", 900, 300, TERM_BG),
            ("ws1 aktif", ws1c, bar_cy, FOCUS),
        ])

        # terminal: sanal VFS koku, pipe, gecmis, Tab tamamlama, exec/jobs
        time.sleep(0.5)
        t.super_key("26")  # Super+l: dikey yiginda ust terminale odaklan
        time.sleep(0.3)
        t.shot("26b_terminal_before.png", 0.2)
        n0 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.putstr("ls /")
        t.enter()
        t.shot("27_ls_root.png", 0.6)
        n1 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("terminal ls / sanal kok", n1 > n0 + 20)
        t.putstr("cat /etc/motd")
        t.enter()
        t.shot("27b_cat_motd.png", 0.5)
        n2 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("terminal cat /etc/motd", n2 > n1)
        t.putstr("echo pipe-ok | cat")
        t.enter()
        t.shot("28_pipe.png", 0.5)
        n3 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("terminal pipe echo|cat", n3 > n2)
        t.putstr("hist")
        t.key(["0f", "8f"])
        t.enter()
        t.shot("28b_tab_history.png", 0.5)
        n4 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("Tab tamamlama (hist->history)", n4 > n3)
        t.putstr("echo histline")
        t.enter()
        time.sleep(0.2)
        t.key(["e0", "48", "e0", "c8"])
        t.enter()
        t.shot("28c_history_up.png", 0.5)
        n5 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("gecmis Up/Down", n5 > n4)
        n_before = open(SER, "rb").read().count(b"[I3] window mapped")
        t.putstr("exec wldemo64 --title JobDemo")
        t.enter()
        deadline = time.time() + 10
        while time.time() < deadline:
            log = open(SER, "rb").read()
            if log.count(b"[I3] window mapped") > n_before:
                break
            time.sleep(0.1)
        t.shot("28d_exec_job.png", 0.7)
        closed_before = open(SER, "rb").read().count(b"[I3] window closed")
        t.super_key("10", shift=True)
        deadline = time.time() + 8
        while time.time() < deadline:
            if open(SER, "rb").read().count(b"[I3] window closed") > closed_before:
                break
            time.sleep(0.1)
        time.sleep(0.5)
        t.super_key("26")  # ust terminale odaklan
        time.sleep(0.3)
        t.shot("28d2_after_job.png", 0.2)
        n5b = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.putstr("jobs")
        t.enter()
        t.shot("28e_jobs.png", 0.5)
        n6 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("exec + jobs listesi", n6 > n5b)

        # Turkce Q + AltGr: i3-msg keyboard_layout tr, ü/ş/e ve AltGr+Q=@
        t.putstr("i3-msg keyboard_layout tr")
        t.enter()
        t.wait_log(b"[I3] keyboard layout tr", 6)
        t.shot("29_turkish_before.png", 0.4)
        n7 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.putstr("echo ")
        time.sleep(0.2)
        t.key(["1b", "9b", "27", "a7", "12", "92"])
        t.enter()
        t.shot("29b_turkish_text.png", 0.6)
        n8 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("Turkce Q glifleri (üşe)", n8 > n7 + 20)
        t.putstr("echo ")
        time.sleep(0.2)
        t.key(["e0", "38", "10", "90", "e0", "b8"])
        t.enter()
        t.shot("29c_altgr_at.png", 0.5)
        n9 = t.count_color(0, 0, w, bar_y, TERM_FG)
        t.check_true("AltGr+Q = @", n9 > n8)

        txt = open(SER, "rb").read()
        t.check_true("seri log temiz", b"FAIL" not in txt and b"TRAP" not in txt)
        print(f"toplam kontrol: {t.checks}, hata: {t.fails}")
        print(f"ekran goruntuleri: {OUT}")
        if t.fails:
            raise SystemExit(1)
        print("SONUC: VBOX I3 TEST PASS")
    finally:
        run(VBM, "controlvm", VM, "poweroff", check=False)


if __name__ == "__main__":
    main()
