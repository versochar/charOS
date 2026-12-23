# charOS Hardware Compatibility Matrix

**Version:** 0.1.1  
**Target Platform:** Intel 11th Gen Tiger Lake (i5-1135G7)  
**Last Updated:** 2026-12-10

---

## 1. Target Hardware Specification

### 1.1 Reference Platform
| Component | Specification |
|-----------|---------------|
| CPU | Intel Core i5-1135G7 (Tiger Lake-UP3) |
| Cores/Threads | 4C/8T |
| Base/Max Freq | 2.4 GHz / 4.2 GHz |
| Cache | 8MB Smart Cache |
| iGPU | Intel Iris Xe (96 EU) |
| Memory Controller | DDR4-3200 / LPDDR4x-4267 |
| Max Memory | 64 GB |
| TDP | 12-28W (configurable) |

### 1.2 Storage
| Component | Specification |
|-----------|---------------|
| Primary | Micron 2210 NVMe 512GB (PCIe 3.0 x4) |
| Interface | M.2 2280, NVMe 1.4 |
| Controller | Micron proprietary |

### 1.3 Firmware
| Component | Specification |
|-----------|---------------|
| BIOS/UEFI | Intel Reference UEFI (Insyde-based) |
| Version | TBD |
| Secure Boot | Supported (Microsoft keys) |
| TPM | fTPM 2.0 (in PCH) |

### 1.4 Peripherals (Integrated)
| Device | Interface | Driver Status |
|--------|-----------|---------------|
| Keyboard | USB-HID (xHCI) | ✅ Working |
| Touchpad | USB-HID / I2C-HID | 🟡 USB only |
| Display | eDP 1.4 (internal) | 🟡 GOP only |
| Audio | HD Audio (HDA) | 🟡 Controller only |
| WiFi | Intel Wi-Fi 6 AX201 (CNVi) | ❌ Not supported |
| Bluetooth | Integrated in AX201 | ❌ Not supported |
| Camera | USB (UVC) | ❌ Not supported |
| Fingerprint | USB (proprietary) | ❌ Not supported |

---

## 2. QEMU Emulation Compatibility

### 2.1 BIOS Boot (SeaBIOS)
| Component | QEMU Device | Status | Notes |
|-----------|-------------|--------|-------|
| CPU | qemu32 / max | ✅ | `-cpu max` enables x2APIC |
| RAM | Up to 4GB | ✅ | Limited by 32-bit PMM |
| Serial | isa-serial | ✅ | COM1 115200 8N1 |
| Display | VGA + qxl | ✅ | Text + framebuffer |
| Keyboard | ps2-kbd | ✅ | IRQ1 |
| Mouse | ps2-mouse | ✅ | IRQ12 (i8042 AUX) |
| Timer | PIT + HPET | ✅ | 100Hz PIT + HPET |
| RTC | mc146818rtc | ✅ | CMOS time |
| Block | virtio-blk-pci | ✅ | diskfs backend |
| Network | e1000 | ✅ | slirp/user-mode |
| USB | qemu-xhci | ✅ | USB3 + HID |
| ACPI | piix4 | ✅ | Basic tables |

### 2.2 UEFI Boot (OVMF)
| Component | QEMU Device | Status | Notes |
|-----------|-------------|--------|-------|
| Firmware | edk2/OVMF.4m.fd | ✅ | 4MB flash |
| CPU | max | ✅ | x2APIC + long mode |
| GOP | qemu-vga | ✅ | 1024x768x32 |
| Block | nvme | ✅ | NVMe 1.3, GPT |
| Network | e1000 | ✅ | slirp |
| USB | qemu-xhci | ✅ | xHCI + HID |
| SMBIOS | Standard | ✅ | Type 0,1,2,3,4,17 |

### 2.3 Tested Configurations
```bash
# BIOS boot (32-bit kernel)
qemu-system-i386 -cdrom build/charos.iso -smp 2 -m 128M \
  -device e1000 -drive file=hd.img,format=raw,if=none,id=hd0 \
  -device virtio-blk-pci,drive=hd0 -serial file:serial.log

# UEFI boot (32-bit kernel via UEFI loader)
qemu-system-x86_64 -bios /usr/share/edk2/x64/OVMF.4m.fd \
  -cdrom build/charos-uefi.iso -smp 2 -m 512M \
  -device qemu-xhci -device usb-kbd -device usb-mouse \
  -device e1000 -drive file=nvme.img,format=raw,if=none,id=nvm \
  -device nvme,serial=deadbeef,drive=nvm -serial file:uefi.log

# 64-bit smoke test (kernel64 only)
qemu-system-x86_64 -kernel build/kernel64.elf -serial stdio -display none
```

---

## 3. Driver Support Matrix

### 3.1 Storage Controllers
| Controller | PCI ID | Driver | Status | Notes |
|------------|--------|--------|--------|-------|
| VirtIO Block | 0x1AF4:0x1001 | virtio_blk.c | ✅ | QEMU only |
| NVMe Generic | 0x*NVM* | nvme.c | ✅ | Tiger Lake tested |
| AHCI/SATA | 0x8086:0x* | - | ❌ | Not implemented |
| USB Mass Storage | Class 08/06/50 | - | ❌ | Needs xHCI bulk |

### 3.2 Network Controllers
| Controller | PCI ID | Driver | Status | Notes |
|------------|--------|--------|--------|-------|
| Intel e1000 | 0x8086:0x100E | e1000.c | ✅ | QEMU only |
| Intel e1000e | 0x8086:0x15* | - | ❌ | Real hardware |
| Intel i225/i226 | 0x8086:0x15F* | - | ❌ | 2.5GbE |
| Realtek RTL8168 | 0x10EC:0x8168 | - | ❌ | Common |

### 3.3 USB Controllers
| Controller | PCI ID | Driver | Status | Notes |
|------------|--------|--------|--------|-------|
| xHCI Generic | 0x*C10C* | xhci.c | 🟡 | Basic + HID only |
| Intel Tiger Lake xHCI | 0x8086:0xA0* | xhci.c | 🟡 | Integrated |
| EHCI (USB2) | 0x8086:0x* | - | ❌ | Not needed (xHCI) |

### 3.4 Audio Controllers
| Controller | PCI ID | Driver | Status | Notes |
|------------|--------|--------|--------|-------|
| Intel HDA (Tiger Lake) | 0x8086:0xA0* | hda.c | 🟡 | Detection only |
| Realtek ALC287 | Codec | - | ❌ | Codec driver missing |

### 3.5 Graphics
| GPU | Interface | Driver | Status | Notes |
|-----|-----------|--------|--------|-------|
| Intel Iris Xe | PCIe/PCI | - | ❌ | GOP framebuffer only |
| VirtIO GPU | VirtIO | - | ❌ | QEMU virgl |
| QXL | PCI | - | ❌ | SPICE |

### 3.6 Input
| Device | Interface | Driver | Status |
|--------|-----------|--------|--------|
| PS/2 Keyboard | i8042 | keyboard.c | ✅ |
| PS/2 Mouse | i8042 AUX | mouse.c | ✅ |
| USB HID Keyboard | xHCI | usbhid.c | ✅ |
| USB HID Mouse | xHCI | usbhid.c | ✅ |
| Touchpad (I2C) | I2C-HID | - | ❌ |
| Touchscreen | USB-HID | - | ❌ |

---

## 4. CPU Feature Support

| Feature | 32-bit Kernel | 64-bit Kernel | Notes |
|---------|---------------|---------------|-------|
| x86_64 (Long Mode) | ❌ | ✅ | Prototype only |
| SSE/SSE2 | ✅ | ✅ | Detected |
| SSE3/SSSE3 | ✅ | ✅ | Detected |
| SSE4.1/4.2 | ✅ | ✅ | Detected (cpu_selftest) |
| AVX | ✅ | ✅ | Detected |
| AVX2 | ✅ | ✅ | Detected (Tiger Lake) |
| AVX-512 | ❌ | ❌ | Not on Tiger Lake |
| FMA | ✅ | ✅ | Detected |
| AES-NI | ✅ | ✅ | Detected |
| RDRAND/RDSEED | ❌ | ❌ | Not used |
| TSC Invariant | ✅ | ✅ | Calibrated via PIT |
| x2APIC | 🟡 | ✅ | Detected, basic use |
| SMEP/SMAP | ❌ | ❌ | CR4 bits not set |
| NX/XD Bit | ❌ | ❌ | EFER.NXE not set |
| PCID/INVPCID | ❌ | ❌ | Not used |
| MPX | ❌ | ❌ | Deprecated |
| SGX | ❌ | ❌ | Not used |

---

## 5. Firmware Interface Support

### 5.1 BIOS (Legacy)
| Interface | Support | Notes |
|-----------|---------|-------|
| Multiboot 1 | ✅ | GRUB 2.x |
| Multiboot 2 | ✅ | GRUB 2.x (tag 4,6,8) |
| VBE/VESA | ✅ | 1024x768x32 |
| INT 13h (disk) | ❌ | Not used |
| INT 10h (video) | ❌ | Not used |
| APM | ❌ | Obsolete |

### 5.2 UEFI
| Interface | Support | Notes |
|-----------|---------|-------|
| UEFI 2.7+ | ✅ | OVMF, Tiger Lake |
| GOP (Graphics) | ✅ | 1024x768x32 pref |
| Block I/O | ✅ | NVMe, USB mass |
| Simple FS | ✅ | ESP (FAT32) |
| Load Image | ✅ | kernel.bin (ELF32) |
| ExitBootServices | ✅ | Retry loop for map key |
| Runtime Services | 🟡 | GetTime, SetTime, ResetSystem |
| ACPI 6.x | ✅ | RSDP v2, XSDT |
| SMBIOS 3.x | ✅ | Via config tables |
| Secure Boot | ❌ | Not verified |

---

## 6. Known Hardware Issues

### 6.1 Tiger Lake Specific
| Issue | Impact | Workaround |
|-------|--------|------------|
| No PS/2 controller | Keyboard/mouse must use USB | Use USB-HID (works) |
| No legacy PCI | AHCI/e1000 not available | Use NVMe + xHCI |
| fTPM in PCH | TPM 2.0 via SPI | Driver not implemented |
| CNVi WiFi | Proprietary interface | Not supported |
| Iris Xe GPU | No open docs for 3D | Framebuffer only |

### 6.2 QEMU vs Real Hardware Differences
| Aspect | QEMU | Real Hardware | Risk |
|--------|------|---------------|------|
| Memory map | Clean, contiguous | Fragmented, reserved regions | PMM must handle holes |
| ACPI tables | Minimal (DSDT only) | Complex (SSDTs, OEM) | ACPI parser must be robust |
| APIC IDs | Sequential 0,1,2... | Non-sequential, clustered | cpu_id_get() must handle |
| NVMe | Single namespace | May have multiple | NS enumeration needed |
| xHCI | Compliant | May have quirks | Quirk table needed |
| GOP | Always available | May need mode set | Fallback to text mode |

---

## 7. Minimum Hardware Requirements

| Resource | Minimum | Recommended |
|----------|---------|-------------|
| CPU | x86_64 (64-bit capable) | Intel Haswell+ / AMD Zen+ |
| RAM | 64 MB | 512 MB+ |
| Storage | 32 MB (disk image) | 2 GB+ (NVMe/SSD) |
| Boot | BIOS (GRUB) or UEFI 2.3+ | UEFI 2.7+ |
| Display | VGA text 80x25 | GOP 1024x768+ |
| Input | PS/2 or USB-HID | USB-HID |
| Network | e1000 (QEMU) | Any PCIe NIC |

---

## 8. Compatibility Testing Checklist

### 8.1 Per-Release Testing
- [ ] QEMU BIOS boot (i386, 128MB, virtio-blk, e1000)
- [ ] QEMU UEFI boot (x86_64, 512MB, NVMe, xHCI, e1000)
- [ ] QEMU 64-bit kernel smoke test
- [ ] QEMU SMP test (2-4 CPUs)
- [ ] Real hardware: Tiger Lake UEFI boot
- [ ] Real hardware: NVMe detection + diskfs mount
- [ ] Real hardware: xHCI + USB keyboard/mouse
- [ ] Real hardware: GOP framebuffer (1920x1080)
- [ ] Real hardware: HDA controller detection
- [ ] Real hardware: ACPI tables (FADT, MADT, HPET)
- [ ] Real hardware: Thermal zones + fan control

### 8.2 Regression Testing
- [ ] Memory map parsing (various configurations)
- [ ] Page fault handling (CoW, demand, stack growth)
- [ ] Fork/exec with various memory layouts
- [ ] Filesystem read/write (chFS, diskfs)
- [ ] Network packet processing (slirp)
- [ ] Signal delivery (fork, exec, threads)
- [ ] USB device enumeration (HID, hub)

---

## 9. Future Hardware Targets

| Platform | Priority | Status |
|----------|----------|--------|
| AMD Zen 3/4 (Ryzen 5000/7000) | High | Untested |
| Intel 12th/13th Gen (Alder/Raptor Lake) | High | Untested |
| ARM64 (AArch64) | Low | Research only |
| RISC-V 64 | Low | Research only |
| Raspberry Pi 4/5 | Medium | UEFI available |

---

*Update this matrix as hardware support expands.*