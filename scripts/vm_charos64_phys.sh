#!/usr/bin/env bash
# 31AR: charOS-64 fiziksel dogrulama VM'i
#
# Hedef donanimi (Dell Inspiron 15 3511 / Tiger Lake-LP) taklit eder:
#   - OVMF (UEFI) + Secure Boot kapali
#   - xHCI denetleyici (qemu-xhci) + USB bellek (TransMemory benzeri)
#   - 8 vCPU (SMP), 4GB RAM, GOP framebuffer konsolu
#
# Modlar:
#   --usb   : fiziksel dogrulama imaji (build/charos64-usb-phys.img) — USB'den boot
#   --iso   : normal ISO (build/charos64-uefi.iso) — CD'den boot
#   --full  : normal ISO + ATA test diski + USB bellek (tam regresyon)
#   --nvme  : normal ISO + yalniz NVMe test diski (NVMe surucusu + FS fallback)
#
# Seri cikti build/vm64-serial.log'a yazilir; son satirlar ekrana basilir.
set -u

QROOT="${QROOT:-/home/mitsune/lfs-distro/build/iso-tools/root}"
export PATH="$QROOT/usr/bin:$PATH"
export LD_LIBRARY_PATH="$QROOT/usr/lib/x86_64-linux-gnu:$QROOT/lib/x86_64-linux-gnu"

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO"

MODE="${1:---usb}"
LOG="build/vm64-serial.log"
VARS="build/ovmf-vars-64m.fd"
TIMEOUT="${VM_TIMEOUT:-120}"

mkdir -p build
cp -f "$QROOT/usr/share/OVMF/OVMF_VARS_4M.fd" "$VARS"

# VGA BIOS yolu
if [ ! -e "$QROOT/usr/share/qemu/vgabios-stdvga.bin" ]; then
  mkdir -p "$QROOT/usr/share/qemu/seabios" 2>/dev/null || true
  if [ -e "$QROOT/usr/share/seabios/vgabios-stdvga.bin" ]; then
    ln -sf ../seabios/vgabios-stdvga.bin "$QROOT/usr/share/qemu/vgabios-stdvga.bin"
  fi
fi

# ATA test diski (64-bit blok/FS testleri "BLK\n" imzasi ister)
if [ ! -f build/vm64-hd.img ]; then
  printf 'BLK\n' > build/vm64-hd.img
  truncate -s 32M build/vm64-hd.img
fi

# --usb modunda OVMF'nin USB uzerinden boot etmesi q35 ile saglam calisiyor;
# ATA (legacy IDE) gerektiren regresyon modlarinda i440fx (pc) kullanilir
# (OVMF i440fx + 8 vCPU/4GB kombinasyonunda cokerek hatasi veriyor).
# --nvme: ATA yok, NVMe diski tek blok aygiti (NVMe surucusu + FS fallback).
case "$MODE" in
  --usb)  MACHINE=q35; VCPUS=8; MEM=4096 ;;
  --nvme) MACHINE=q35; VCPUS=4; MEM=2048 ;;
  *)      MACHINE=pc;  VCPUS=2; MEM=512 ;;
esac

QEMU_ARGS=(
  -L "$QROOT/usr/share/qemu"
  -cpu host
  -smp "$VCPUS"
  -m "$MEM"
  -machine "$MACHINE"
  -drive if=pflash,format=raw,readonly=on,file="$QROOT/usr/share/OVMF/OVMF_CODE_4M.fd"
  -drive if=pflash,format=raw,file="$VARS"
  -device qemu-xhci,id=xhci
  -serial "file:$LOG"
  -display none
  -no-reboot
)
if [ -w /dev/kvm ]; then QEMU_ARGS+=( -enable-kvm ); fi

case "$MODE" in
  --usb)
    IMG="build/charos64-usb-phys.img"
    [ -f "$IMG" ] || { echo "HATA: $IMG yok (once build edin)"; exit 1; }
    # kopyadan boot et: depolama testi diskin sonuna yazdigindan orijinal
    # imaj (boot imaji) bozulmasin
    cp -f "$IMG" /tmp/opencode/vm-usb-boot.img
    QEMU_ARGS+=( -drive if=none,id=usb,file=/tmp/opencode/vm-usb-boot.img,format=raw
                 -device usb-storage,drive=usb,bus=xhci.0 )
    ;;
  --iso)
    IMG="build/charos64-uefi.iso"
    [ -f "$IMG" ] || { echo "HATA: $IMG yok (once build edin)"; exit 1; }
    QEMU_ARGS+=( -cdrom "$IMG" )
    ;;
  --nvme)
    IMG="build/charos64-uefi.iso"
    [ -f "$IMG" ] || { echo "HATA: $IMG yok (once build edin)"; exit 1; }
    if [ ! -f build/vm64-nvme.img ]; then
      printf 'BLK\n' > build/vm64-nvme.img
      truncate -s 32M build/vm64-nvme.img
    fi
    QEMU_ARGS+=( -cdrom "$IMG"
                 -drive file=build/vm64-nvme.img,format=raw,if=none,id=nvm
                 -device nvme,serial=charOS64,drive=nvm )
    ;;
  --full)
    IMG="build/charos64-uefi.iso"
    [ -f "$IMG" ] || { echo "HATA: $IMG yok (once build edin)"; exit 1; }
    mkdir -p /tmp/opencode
    cp -f build/charos64-usb.img /tmp/opencode/vm-usb-full.img 2>/dev/null || true
    QEMU_ARGS+=( -cdrom "$IMG"
                 -drive file=build/vm64-hd.img,format=raw,if=ide,index=0 )
    if [ -f /tmp/opencode/vm-usb-full.img ]; then
      QEMU_ARGS+=( -drive if=none,id=usb,file=/tmp/opencode/vm-usb-full.img,format=raw
                   -device usb-storage,drive=usb,bus=xhci.0 )
    fi
    ;;
  *)
    echo "Kullanim: $0 [--usb|--iso|--full|--nvme]"; exit 2 ;;
esac

echo "VM baslatiliyor: $MODE (${VCPUS} vCPU, ${MEM}MB, OVMF, machine=$MACHINE) -> $LOG"
: > "$LOG"
qemu-system-x86_64 "${QEMU_ARGS[@]}" >/dev/null 2>&1 &
QPID=$!
STEPS=$((TIMEOUT * 10))
for _ in $(seq 1 "$STEPS"); do
  sleep 0.1
  if grep -aqE "ALL TESTS PASS|SOME TESTS FAILED|PHYSICAL VALIDATION PASS|PHYSICAL VALIDATION FAIL|ALL TESTS PASS \(halt\)|TRAP vec=" "$LOG" 2>/dev/null; then
    sleep 0.2
    break
  fi
  kill -0 "$QPID" 2>/dev/null || break
done
kill "$QPID" 2>/dev/null || true
wait "$QPID" 2>/dev/null || true

echo "--- sonuc ---"
grep -aE "31AR|xHCI mock|\[HW\]|PHYSICAL VALIDATION|\[FAIL\]" "$LOG" | tail -40
if grep -aq "PHYSICAL VALIDATION PASS" "$LOG"; then
  echo "SONUC: PASS"
elif grep -aq "ALL TESTS PASS" "$LOG"; then
  echo "SONUC: PASS (tam regresyon)"
else
  echo "SONUC: FAIL (tam log: $LOG)"
  tail -20 "$LOG"
  exit 1
fi
