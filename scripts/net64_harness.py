#!/usr/bin/env python3
"""31AU: charOS-64 gercek ag TCP testi (QEMU slirp hostfwd).
Host 127.0.0.1:18081 sunucusu PING->PONG; hostfwd 18082 istemcisi HELLO->WORLD.
"""
import os, shutil, socket, subprocess, sys, threading, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
QROOT = os.environ.get("QROOT", "/home/mitsune/lfs-distro/build/iso-tools/root")
LOG = "/tmp/opencode/net64.log"
os.makedirs("/tmp/opencode", exist_ok=True)
got = []
stop = False

def server():
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", 18081)); s.listen(5); s.settimeout(0.3)
    while not stop:
        try:
            c, _ = s.accept()
        except socket.timeout:
            continue
        except OSError:
            break
        c.settimeout(10)
        try:
            d = c.recv(16); got.append(("SRV", d))
            if d == b"PING":
                c.sendall(b"PONG")
        except Exception as e:
            got.append(("SRVERR", str(e)))
        c.close()
    s.close()

def client():
    c = None
    for _ in range(150):
        if stop:
            return
        try:
            c = socket.create_connection(("127.0.0.1", 18082), timeout=0.3)
            break
        except Exception:
            time.sleep(0.1)
    if not c:
        got.append(("CLI", b"CONNECT_FAIL")); return
    c.settimeout(15)
    try:
        c.sendall(b"HELLO"); got.append(("CLI", c.recv(16)))
    except Exception as e:
        got.append(("CLIERR", str(e)))
    c.close()

with open("build/vm64-hd.img", "wb") as f:
    f.write(b"BLK\n"); f.truncate(32 * 1024 * 1024)
open(LOG, "w").close()
env = os.environ.copy()
env["PATH"] = QROOT + "/usr/bin:" + env["PATH"]
env["LD_LIBRARY_PATH"] = QROOT + "/usr/lib/x86_64-linux-gnu:" + QROOT + "/lib/x86_64-linux-gnu"
varsf = "/tmp/opencode/vm-net-vars.fd"
shutil.copy(QROOT + "/usr/share/OVMF/OVMF_VARS_4M.fd", varsf)
threading.Thread(target=server, daemon=True).start()
p = subprocess.Popen([
    "qemu-system-x86_64", "-L", QROOT + "/usr/share/qemu", "-enable-kvm", "-cpu", "host",
    "-m", "512M", "-smp", "2", "-machine", "pc",
    "-drive", "if=pflash,format=raw,readonly=on,file=" + QROOT + "/usr/share/OVMF/OVMF_CODE_4M.fd",
    "-drive", "if=pflash,format=raw,file=" + varsf,
    "-drive", "file=build/vm64-hd.img,format=raw,if=ide,index=0",
    "-netdev", "user,id=n0,hostfwd=tcp:127.0.0.1:18082-:18082",
    "-device", "e1000,netdev=n0",
    "-cdrom", "build/charos64-uefi.iso",
    "-serial", "file:" + LOG, "-display", "none", "-no-reboot"], env=env)
threading.Thread(target=client, daemon=True).start()
txt = ""
for _ in range(350):
    time.sleep(0.1)
    txt = open(LOG, errors="ignore").read()
    if "ALL TESTS PASS" in txt or "SOME TESTS FAILED" in txt:
        break
time.sleep(0.5)
p.kill(); stop = True; p.wait()
txt = open(LOG, errors="ignore").read()
for line in txt.splitlines():
    if any(k in line for k in ("net TCP", "net e1000", "TRAP", "ALL TESTS", "SOME TEST", "[FAIL]")):
        print(line)
ok = (("SRV", b"PING") in got and ("CLI", b"WORLD") in got and
      "net TCP 3-way+data [PASS]" in txt and
      "net TCP listen/accept+cwnd [PASS]" in txt and
      "ALL TESTS PASS" in txt)
print("NET64:", "PASS" if ok else "FAIL", got)
sys.exit(0 if ok else 1)
