#!/usr/bin/env python3
"""32AQ/32AR: EHCI multi-qTD + hotplug (QMP remove/add) + 64-bit scheduler signal/fork/exec testi."""
import json, os, socket, subprocess, time, shutil, sys
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__))); os.chdir(ROOT)
QROOT=os.environ.get('QROOT','/home/mitsune/lfs-distro/build/iso-tools/root')
env=os.environ.copy(); env['PATH']=QROOT+'/usr/bin:'+env['PATH']
env['LD_LIBRARY_PATH']=QROOT+'/usr/lib/x86_64-linux-gnu:'+QROOT+'/lib/x86_64-linux-gnu'
log='/tmp/opencode/ehci64.log'; open(log,'w').close()
with open('build/vm64-hd.img','wb') as f: f.write(b'BLK\n'); f.truncate(32*1024*1024)
with open('/tmp/opencode/ehci-usb.img','wb') as f: f.write(b'USBDISK'); f.truncate(16*1024*1024)
shutil.copy(QROOT+'/usr/share/OVMF/OVMF_VARS_4M.fd','/tmp/opencode/evars.fd')
qmp='/tmp/opencode/ehci-qmp.sock'
if os.path.exists(qmp): os.unlink(qmp)
cmd=['qemu-system-x86_64','-L',QROOT+'/usr/share/qemu','-enable-kvm','-cpu','host','-m','512M','-smp','2','-machine','pc',
 '-drive','if=pflash,format=raw,readonly=on,file='+QROOT+'/usr/share/OVMF/OVMF_CODE_4M.fd',
 '-drive','if=pflash,format=raw,file=/tmp/opencode/evars.fd',
 '-drive','file=build/vm64-hd.img,format=raw,if=ide,index=0',
 '-device','usb-ehci,id=ehci',
 '-blockdev','driver=file,node-name=ufile,filename=/tmp/opencode/ehci-usb.img',
 '-blockdev','driver=raw,node-name=ustickdrv,file=ufile',
 '-device','usb-storage,id=ustick,drive=ustickdrv,bus=ehci.0,port=1',
 '-qmp','unix:'+qmp+',server=on,wait=off',
 '-cdrom','build/charos64-uefi.iso','-serial','file:'+log,'-display','none','-no-reboot']
p=subprocess.Popen(cmd,env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
def qmp_conn():
    for _ in range(100):
        try:
            s=socket.socket(socket.AF_UNIX); s.connect(qmp); return s
        except Exception: time.sleep(0.05)
    return None
s=qmp_conn()
if not s:
    p.kill(); print('EHCI64: FAIL (QMP yok)'); sys.exit(1)
f=s.makefile('rwb',buffering=0)
def readobj():
    while True:
        line=f.readline()
        if not line: return None
        if line.strip().startswith(b'{'): return json.loads(line)
def qcmd(c,args=None):
    d={'execute':c}
    if args: d['arguments']=args
    f.write((json.dumps(d)+'\n').encode())
    while True:
        o=readobj()
        if o is None or 'return' in o or 'error' in o: return o
readobj(); qcmd('qmp_capabilities'); acted=False; txt=''
for _ in range(1500):
    time.sleep(0.03); txt=open(log,errors='ignore').read()
    if not acted and 'USB EHCI hotplug watch' in txt:
        acted=True
        qcmd('device_del',{'id':'ustick'}); time.sleep(0.35)
        qcmd('device_add',{'driver':'usb-storage','id':'ustick2','drive':'ustickdrv','bus':'ehci.0','port':'1'})
    if 'SOME TESTS FAILED' in txt or 'ALL TESTS PASS' in txt: break
time.sleep(0.4); p.kill(); p.wait(); time.sleep(0.2)
txt=open(log,errors='ignore').read()
for line in txt.splitlines():
    if any(k in line for k in ['USB EHCI','SMP task table','SOME TEST','ALL TESTS','[FAIL]','TRAP','syscall table']): print(line)
ok=('USB EHCI hotplug remove+add [PASS]' in txt and
    'USB EHCI bulk qTD BOT/SCSI INQUIRY/READ-CAP/READ10/WRITE10 [PASS]' in txt and
    'USB EHCI isochronous iTD descriptor + 8 uframe [PASS]' in txt and
    'USB EHCI hub/TT split QH encoding [PASS]' in txt and
    'SMP task table + AP preemptive ring3 scheduler [PASS]' in txt and
    'ALL TESTS PASS' in txt)
print('EHCI64:', 'PASS' if ok else 'FAIL')
sys.exit(0 if ok else 1)
