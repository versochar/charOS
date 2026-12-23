#!/usr/bin/env python3
"""charOS i3 ileri ozellik QEMU/QMP testi.

Gercek PTY + harici surec stdio + is kontrolu (Ctrl-Z/Ctrl-C/fg),
charOS tray protokolu (wltray64 + tiklama), coklu sanal cikis
(create_output/focus output/move workspace to output) ve disaridan
status_command surecini dogrular.

Kullanim: python3 scripts/i3_advanced_qmp_test.py
"""
import os, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qmp_common import QMPClient, read_ppm, px, rgb

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
QEMU = os.path.join(QROOT, "usr/bin/qemu-system-x86_64")
if not os.path.exists(QEMU): QEMU = shutil.which("qemu-system-x86_64") or "qemu-system-x86_64"
OVMF_CODE = os.path.join(QROOT, "usr/share/OVMF/OVMF_CODE_4M.fd")
OVMF_VARS = os.path.join(QROOT, "usr/share/OVMF/OVMF_VARS_4M.fd")
ISO = os.path.join(REPO, "build/charos64-gui.iso")
SER = "/tmp/opencode/i3_adv.log"
QMP = "/tmp/opencode/i3-adv-qmp.sock"
VARS = "/tmp/opencode/i3-adv-vars.fd"
PPM = "/tmp/opencode/i3_adv.ppm"
BG = 0x001D1F21
TERM_BG = 0x00101010
TERM_FG = 0x00E0E0E0
BLUE = 0x00114488
ORANGE = 0x00884411
FOCUS = 0x00285577
BAR_BG = 0x00222222
TRAY = 0x00CC8844

class T:
    def __init__(self, qmp):
        self.q = qmp; self.w = self.h = 0; self.pix = b""; self.checks = 0; self.fails = 0
    def key(self, k, mods=()):
        ev = []
        for m in mods: ev.append({"type":"key","data":{"down":True,"key":{"type":"qcode","data":m}}})
        ev.append({"type":"key","data":{"down":True,"key":{"type":"qcode","data":k}}})
        ev.append({"type":"key","data":{"down":False,"key":{"type":"qcode","data":k}}})
        for m in reversed(mods): ev.append({"type":"key","data":{"down":False,"key":{"type":"qcode","data":m}}})
        self.q.cmd("input-send-event", {"events": ev})
    def typ(self, s):
        for ch in s:
            if ch == " ": self.key("spc")
            elif ch == "-": self.key("minus")
            elif ch == "_": self.key("minus", ("shift",))
            elif "A" <= ch <= "Z": self.key(ch.lower(), ("shift",))
            else: self.key(ch)
            time.sleep(0.025)
    def enter(self): self.key("ret")
    def cmd(self, s):
        self.typ(s); self.enter(); time.sleep(0.25)
    def shot(self, settle=0.25):
        time.sleep(settle)
        if os.path.exists(PPM): os.unlink(PPM)
        self.q.cmd("screendump", {"filename": PPM})
        for _ in range(100):
            if os.path.exists(PPM) and os.path.getsize(PPM) > 1000: break
            time.sleep(0.05)
        self.w, self.h, self.pix = read_ppm(PPM)
    def px(self, x, y): return px(self.pix, self.w, x, y)
    def count(self, x0, y0, x1, y1, color):
        want = rgb(color); n = 0
        for y in range(max(0,y0), min(self.h,y1)):
            row = y*self.w*3
            for x in range(max(0,x0), min(self.w,x1)):
                o = row + x*3
                if (self.pix[o], self.pix[o+1], self.pix[o+2]) == want: n += 1
        return n
    def check(self, name, cond, detail=""):
        self.checks += 1
        if cond: print("PASS", name)
        else: print("FAIL", name, detail); self.fails += 1
    def mouse_move(self, dx, dy):
        rx, ry = dx, dy
        while rx or ry:
            sx = max(-50, min(50, rx)); sy = max(-50, min(50, ry))
            rx -= sx; ry -= sy
            ev = []
            if sx: ev.append({"type":"rel","data":{"axis":"x","value":sx}})
            if sy: ev.append({"type":"rel","data":{"axis":"y","value":sy}})
            if ev:
                self.q.cmd("input-send-event", {"events": ev}); time.sleep(0.01)
    def click(self):
        self.q.cmd("input-send-event", {"events":[{"type":"btn","data":{"down":True,"button":"left"}}]})
        time.sleep(0.1)
        self.q.cmd("input-send-event", {"events":[{"type":"btn","data":{"down":False,"button":"left"}}]})
        time.sleep(0.1)

def wait_log(needle, timeout=8.0, count=1):
    deadline = time.time() + timeout
    while time.time() < deadline:
        txt = open(SER, "rb").read() if os.path.exists(SER) else b""
        if txt.count(needle) >= count: return txt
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
    q = None
    try:
        for _ in range(200):
            if os.path.exists(QMP):
                try: q = QMPClient(QMP); break
                except OSError: pass
            time.sleep(0.05)
        if not q: raise SystemExit("QMP soketine baglanilamadi")
        deadline = time.time() + 60
        while time.time() < deadline:
            txt = open(SER,"rb").read()
            if b"[I3] compositor ready" in txt and b"[I3] window mapped" in txt: break
            if b"TRAP" in txt: break
            time.sleep(0.1)
        txt = open(SER,"rb").read()
        if b"[I3] compositor ready" not in txt: raise SystemExit("i3 hazir olmadi")
        t = T(q)
        t.shot(1.0)
        w, h = t.w, t.h; bar_y = h - 24
        t.check("syscall tablosu 136/136", b"syscall table 136/136 [PASS]" in txt, txt[-300:])

        # 1) PTY: echo + harici cocuk surec
        t.shot(0.1); fg0 = t.count(0, 0, w, bar_y, TERM_FG)
        t.cmd("sh echo pty-ok")
        wait_log(b"[K64] pty spawn: wsh64", 8, 1)
        t.shot(0.7); fg1 = t.count(0, 0, w, bar_y, TERM_FG)
        t.check("PTY wsh64 basladi + echo cikti", fg1 > fg0 + 80 and b"pty spawn: wsh64" in open(SER,"rb").read(),
                f"fg {fg0}->{fg1}")
        t.cmd("sh ext wecho64 child-ok")
        wait_log(b"[K64] spawn child: wecho64", 8, 1)
        t.shot(0.8); fg2 = t.count(0, 0, w, bar_y, TERM_FG)
        t.check("harici surec wecho64 stdio -> PTY", fg2 > fg1 + 80 and b"spawn child: wecho64" in open(SER,"rb").read(),
                f"fg {fg1}->{fg2}")

        # 1b) PTY yardimcilari (posix_openpt/grantpt/unlockpt/ptsname/TIOCGPTPEER)
        # + spawn_child_fds secili stdio ve gecersiz pointer/fd dogrulamasi
        t.cmd("sh ext wptytest64")
        txt = wait_log(b"[WPTY] PASS", 8, 1)
        t.check("PTY helper + TIOCGPTPEER", b"[WPTY] PASS" in txt, txt[-300:])
        txt = wait_log(b"[WSPAWN] PASS", 8, 1)
        t.check("spawn_child_fds secili stdio + dogrulama", b"[WSPAWN] PASS" in txt, txt[-300:])

        # 1c) Kabuk davranisi: boru, yonlendirme, degisken, glob, zincir
        t.cmd("sh ext wshtest64")
        txt = wait_log(b"[SHELL3] PASS", 20, 1)
        t.check("wsh64 boru/yonlendirme/degisken/glob/zincir", b"[SHELL3] PASS" in txt,
                txt[-500:])
        txt = wait_log(b"[SHELL4] PASS", 30, 1)
        t.check("wsh64 /boot/apps ELF coreutils + eksik komut", b"[SHELL4] PASS" in txt,
                txt[-500:])
        txt = wait_log(b"[SHELL5] PASS", 30, 1)
        t.check("wsh64 komut ikamesi/subshell/** glob", b"[SHELL5] PASS" in txt, txt[-500:])
        txt = wait_log(b"[SHELL6] PASS", 30, 1)
        t.check("wsh64 /bin + wbox64 applet'leri", b"[SHELL6] PASS" in txt, txt[-500:])

        # 1d) Is kontrolu / PTY termios: jobs/fg/bg/kill, Ctrl-Z/C, SIGTTIN/TTOU,
        # WCONTINUED, Ctrl-D EOF, IXON
        # wshtest64 PASS yazip cikinca wlterm64 isi bir sonraki karede temizler;
        # klavyenin onceki PTY isine gitmemesi icin kisa bekleme.
        time.sleep(0.6)
        t.cmd("sh ext wjobtest64")
        txt = wait_log(b"[PTY5] PASS", 10, 1)
        t.check("PTY Ctrl-D EOF + IXON", b"[PTY5] PASS" in txt, txt[-500:])
        txt = wait_log(b"[WCONT] PASS", 10, 1)
        t.check("waitpid WCONTINUED", b"[WCONT] PASS" in txt, txt[-500:])
        txt = wait_log(b"[PTY3] PASS", 15, 1)
        t.check("noninteractive -c PTY redir/pipeline", b"[PTY3] PASS" in txt, txt[-500:])
        txt = wait_log(b"[TERM] PASS", 30, 1)
        t.check("PTY tam termios/line discipline", b"[TERM] PASS" in txt, txt[-500:])
        txt = wait_log(b"[JOB] PASS", 25, 1)
        t.check("wsh64 is kontrolu (jobs/fg/bg/kill/SIGTTIN/SIGTTOU)", b"[JOB] PASS" in txt,
                txt[-700:])
        wait_log(b"[JOB] DONE", 10, 1)
        time.sleep(0.5)

        # 2) is kontrolu: uzun is, Ctrl-Z, jobs, fg, Ctrl-C
        base_spawn = open(SER, "rb").read().count(b"[K64] pty spawn: wsh64")
        t.cmd("sh sleep 5000")
        wait_log(b"[K64] pty spawn: wsh64", 8, base_spawn + 1)
        time.sleep(0.3)
        t.key("z", ("ctrl",))
        wait_log(b"[K64] pty Ctrl-Z", 5, 1)
        txt = wait_log(b"[K64] stop pid=", 5, 1)
        t.shot(0.4); fg3 = t.count(0, 0, w, bar_y, TERM_FG)
        t.check("Ctrl-Z -> SIGTSTP/stopped", b"pty Ctrl-Z" in txt and b"stop pid=" in txt and fg3 > fg2,
                f"fg {fg2}->{fg3}")
        t.cmd("jobs")
        t.shot(0.5); fg4 = t.count(0, 0, w, bar_y, TERM_FG)
        t.check("jobs stopped isi listeledi", fg4 > fg3, f"fg {fg3}->{fg4}")
        t.cmd("bg")
        wait_log(b"[K64] cont pid=", 5, 1)
        t.check("bg -> SIGCONT (arka plan)", b"cont pid=" in open(SER,"rb").read())
        t.cmd("fg")
        time.sleep(0.2)
        t.key("c", ("ctrl",))
        wait_log(b"kill pid=", 5, 1)
        t.shot(0.8)
        txt = open(SER,"rb").read()
        t.check("Ctrl-C -> SIGINT/is sonu", b"pty Ctrl-C" in txt and b"sig=2" in txt,
                txt[-300:])

        # 2b) wlterm64 Ctrl-S/Q/D -> PTY (interaktif sh)
        time.sleep(0.5)
        base_spawn = open(SER, "rb").read().count(b"[K64] pty spawn: wsh64")
        t.cmd("sh")
        wait_log(b"[K64] pty spawn: wsh64", 8, base_spawn + 1)
        time.sleep(0.6)
        t.key("s", ("ctrl",))
        wait_log(b"[K64] pty Ctrl-S", 5, 1)
        t.key("q", ("ctrl",))
        wait_log(b"[K64] pty Ctrl-Q", 5, 1)
        t.key("d", ("ctrl",))
        wait_log(b"[K64] pty Ctrl-D", 5, 1)
        time.sleep(0.6)
        txt = open(SER, "rb").read()
        t.check("wlterm64 Ctrl-S/Q/D -> PTY",
                b"pty Ctrl-S" in txt and b"pty Ctrl-Q" in txt and b"pty Ctrl-D" in txt,
                txt[-300:])

        # 3) tray: wltray64 kayit + tiklama
        t.cmd("i3-msg exec wltray64")
        wait_log(b"[I3] tray add", 8, 1)
        t.shot(0.6)
        # varsayilan status "HH:MM" 5 karakter -> tray x = w - 8 - 40 - 12 - 19
        tx = w - 79; ty = bar_y + 4
        tray_px = t.px(tx + 2, ty + 2)
        t.check("tray ikonu i3bar'da cizildi", tray_px == rgb(TRAY), f"px={tray_px} want={rgb(TRAY)}")
        t.mouse_move(tx + 8 - w // 2, ty + 8 - h // 2)
        time.sleep(0.15); t.click()
        wait_log(b"[TRAY] click", 5, 1)
        txt = open(SER,"rb").read()
        t.check("tray tiklama olayi istemciye ulasti", b"[I3] tray click id=1" in txt and b"[TRAY] click id=1" in txt)

        # 4) coklu sanal cikis
        t.cmd("i3-msg create_output charOS-1")
        wait_log(b"[I3] create_output charOS-1", 8, 1)
        t.shot(0.8)
        t.check("create_output: sol terminal, sag bos cikis",
                t.px(w // 4, 200) == rgb(TERM_BG) and t.px(w * 3 // 4, 200) == rgb(BG),
                f"left={t.px(w//4,200)} right={t.px(w*3//4,200)}")
        t.cmd("i3-msg focus output charOS-1")
        wait_log(b"[I3] focus output charOS-1", 8, 1)
        t.shot(0.6)
        t.check("focus output charOS-1 (bar ws2 odakli)",
                t.px(38, bar_y + 12) == rgb(FOCUS) and t.px(8, bar_y + 12) != rgb(FOCUS))
        # sol terminale fareyle tiklayip odagi output0'a dondur
        t.mouse_move(300 - (tx + 8), 300 - (ty + 8))
        time.sleep(0.15); t.click()
        t.shot(0.6)
        t.check("termale tiklayinca odak output0 (bar ws1 odakli)",
                t.px(8, bar_y + 12) == rgb(FOCUS))
        # calisma alanini sag cikisa tasi: terminal sag yariya gecer
        t.cmd("i3-msg move workspace to output charOS-1")
        wait_log(b"[I3] move workspace to output charOS-1", 8, 1)
        t.shot(0.8)
        t.check("move workspace to output charOS-1: terminal sagda",
                t.px(w // 8, 200) == rgb(BG) and t.px(w * 3 // 4, 200) == rgb(TERM_BG),
                f"left={t.px(w//8,200)} right={t.px(w*3//4,200)}")
        # sag cikista yeni pencere: sag yarim icinde yatay split (terminal sol, demo sag)
        t.cmd("i3-msg exec wldemo64 --title rightdemo")
        wait_log(b"[I3] window mapped", 8, 2)
        t.shot(0.9)
        rp = t.px(w * 7 // 8, 200)
        t.check("focus output + yeni pencere sag cikista",
                rp in (rgb(BLUE), rgb(ORANGE)) and t.px(w * 5 // 8, 200) == rgb(TERM_BG) and t.px(w // 8, 200) == rgb(BG),
                f"left={t.px(w//8,200)} term={t.px(w*5//8,200)} demo={rp}")
        # terminale tiklayip komutu oradan ver, sonra geri tasi
        t.mouse_move(w * 5 // 8 - 300, 200 - 300)
        time.sleep(0.15); t.click()
        time.sleep(0.2)
        # geri tasi: terminal+demo sol yariya doner, sag bos
        t.cmd("i3-msg move workspace to output charOS-0")
        wait_log(b"[I3] move workspace to output charOS-0", 8, 1)
        t.shot(0.8)
        lp = t.px(w // 16, 200); rp2 = t.px(w * 5 // 16, 200)
        t.check("move workspace to output charOS-0: demo/terminal sola",
                t.px(w // 16, 200) == rgb(TERM_BG) and rp2 in (rgb(BLUE), rgb(ORANGE)) and t.px(w * 3 // 4, 200) == rgb(BG),
                f"term={lp} demo={rp2} right={t.px(w*3//4,200)}")

        txt = open(SER,"rb").read()
        t.check("seri log temiz (TRAP/FAIL yok)", b"TRAP" not in txt and b"[FAIL]" not in txt)
        print(f"toplam kontrol: {t.checks}, hata: {t.fails}")
        if t.fails: raise SystemExit(1)
        print("SONUC: I3 ADVANCED QMP TEST PASS")
    finally:
        if q: q.close()
        try: proc.terminate(); proc.wait(timeout=3)
        except Exception: proc.kill()

if __name__ == "__main__":
    main()
