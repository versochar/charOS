#!/usr/bin/env bash
# 31AR / M3 takip: charOS-64 USB imajini derler ve VM'de calistirir.
# Kullanim: scripts/build_and_vm64.sh [--usb|--iso|--gui]
#   --usb : fiziksel dogrulama imaji (hwtest) + QEMU USB boot
#   --iso : normal ISO testi
#   --gui : etkilesimli GUI imaji (gui.mode) + QEMU USB boot QMP dogrulamasi
set -euo pipefail
QROOT="${QROOT:-/home/mitsune/lfs-distro/build/iso-tools/root}"
export PATH="$QROOT/usr/bin:$PATH"
export LD_LIBRARY_PATH="$QROOT/usr/lib/x86_64-linux-gnu:$QROOT/lib/x86_64-linux-gnu"
cd "$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

MODE="${1:---usb}"
make build/kernel64.elf >/dev/null
if [ "$MODE" = "--gui" ]; then
  # UEFI GUI hedefi tum GUI uygulamalari + DYN64_ASSETS + flatpak fiksturlerini derler.
  make gui64-usb-assets >/dev/null
  IMG="build/charos64-usb-gui.img"
else
  rm -f build/uefi64/efiboot.img build/charos64-uefi.iso
  make build/charos64-uefi.iso >/dev/null
  IMG="build/charos64-usb-phys.img"
fi

rm -f "$IMG"
truncate -s 64M "$IMG"
parted -s "$IMG" mklabel gpt mkpart ESP fat32 1MiB 63MiB set 1 esp on >/dev/null
mkfs.vfat -F 32 -n CHAROS64 --offset=2048 "$IMG" >/dev/null
mmd -i "$IMG"@@1048576 ::/EFI ::/EFI/BOOT ::/boot
mcopy -i "$IMG"@@1048576 build/uefi64/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
mcopy -i "$IMG"@@1048576 build/kernel64.elf ::/boot/kernel64.elf
mkdir -p /tmp/opencode
if [ "$MODE" = "--gui" ]; then
  printf 'interactive\n' >/tmp/opencode/gui.mode
  mcopy -i "$IMG"@@1048576 /tmp/opencode/gui.mode ::/boot/gui.mode
  mcopy -i "$IMG"@@1048576 user/gui/i3.conf ::/boot/i3.conf
  mmd -i "$IMG"@@1048576 ::/boot/I3.D
  mcopy -i "$IMG"@@1048576 user/gui/i3.d/10-charos.conf ::/boot/I3.D/10-charos.conf
  mmd -i "$IMG"@@1048576 ::/boot/apps
  for a in wlpad64 wsh64 wecho64 wcat64 wls64 wsleep64 wps64 wkill64 wgrep64 wwc64 wbox64 x11test64 wbench64 ldso64 wabi64; do
    mcopy -i "$IMG"@@1048576 "build/gui64/$a.elf" "::/boot/apps/$a"
  done
  for f in build/dyn64/*.so build/dyn64/*.elf build/dyn64/ld.so.cache; do
    mcopy -o -i "$IMG"@@1048576 "$f" "::/boot/apps/$(basename "$f")"
  done
  mcopy -i "$IMG"@@1048576 etc/ssl/certs/ca.pem "::/boot/apps/ca.pem"
  mcopy -i "$IMG"@@1048576 tests/certs/p384-ca.crt "::/boot/apps/p384-ca.pem"
  mcopy -i "$IMG"@@1048576 tests/certs/crl-server.pem "::/boot/apps/test-crl.pem"
  mcopy -i "$IMG"@@1048576 tests/certs/crl-delta.pem "::/boot/apps/test-crl-delta.pem"
  mcopy -i "$IMG"@@1048576 tests/certs/crl-delta-bundle.pem "::/boot/apps/test-crl-delta-bundle.pem"
  mcopy -i "$IMG"@@1048576 tests/certs/p521-ca.crt "::/boot/apps/p521-ca.pem"
  mcopy -i "$IMG"@@1048576 tests/certs/ed448-ca.crt "::/boot/apps/ed448-ca.pem"
  mcopy -i "$IMG"@@1048576 etc/flatpak/trusted-keys "::/boot/apps/trusted-keys"
  if [ -d build/flatpak ]; then
    for f in build/flatpak/*; do
      [ -f "$f" ] || continue
      mcopy -o -i "$IMG"@@1048576 "$f" "::/boot/apps/$(basename "$f")"
    done
  fi
  if [ -d build/sdk-root/boot/apps ]; then
    for f in build/sdk-root/boot/apps/*; do
      [ -f "$f" ] || continue
      mcopy -o -i "$IMG"@@1048576 "$f" "::/boot/apps/$(basename "$f")"
    done
  fi
else
  printf 'hw\n' >/tmp/opencode/hwtest
  mcopy -i "$IMG"@@1048576 /tmp/opencode/hwtest ::/boot/hwtest
fi
sha256sum "$IMG"

if [ "$MODE" = "--gui" ]; then
  exec python3 scripts/gui64_usb_boot.py
fi
exec ./scripts/vm_charos64_phys.sh "$MODE"
