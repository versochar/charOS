# charOS Test Stratejisi ve Sonuçları

**Son güncelleme:** 2026-12-12

## 1. Tek Giriş Noktası

```bash
make check        # çekirdek derleme + check64 + TÜM host testleri
make check-all    # yalnız host testleri
make check64      # 64-bit çekirdek kaynaklarının derleme kontrolü
```

`make check` başarılıysa:

```
check64: OK (229 C + boot64.s + aptramp64.s + elf64.c + elf64load.c + cleanup64.c)
check-all: TUM host testleri gecti
```

## 2. Katmanlar

### 2.1 Host birim/entegrasyon testleri (`tests/host/`)
Gerçek çekirdek kaynağı host GCC ile derlenir; donanım bağımlılıkları
(donanım, task katmanı) test içinde sahte (stub) olarak verilir.

**32-bit çekirdek (20 paket):**

| Hedef | Kapsam |
|-------|--------|
| `test-chfs` | chFS: uzun yollar, izinler, fd sınırı, unlink-while-open |
| `test-diskfs` | diskfs + RAM disk: kalıcılık, fsck, bozulma tespiti |
| `test-pipe` | pipe: halka sarma, FIFO, EPIPE, EOF |
| `test-string` | `strlcpy`/`strlcat` + temel string fonksiyonları |
| `test-vfscore` | VFS çekirdeği: mount, normalizasyon, izin, open/read/write |
| `test-cap22` … `test-auth37` | cap, sandbox, verify, trace, prof, version, selftest, doc, abi, paging, sched, auth |

Her test `SONUC: TUMU PASS` basar; `SONUC: FAIL` veya derleme hatası `make`
durdurur.

**64-bit çekirdek (26 paket):** mem, smp, uefi, swap, heap, sec, auth, vfs, fs,
pkg, init, net, wifi, usb, audio, gpu, power, sensor, fsadv, libc, elf, link,
user, wserver, de.

**Kural:** bir test başarısızsa o modül COMPLETE sayılmaz
(bkz. `docs/PROJECT_AUDIT.md` "Definition of Done").

### 2.2 QEMU entegrasyon testleri (emülatör gerektirir)
| Hedef | Ortam |
|-------|-------|
| `make test-full` | BIOS/GRUB ISO + virtio-blk + e1000, seri log PASS/FAIL sayımı |
| `make run-uefi` | OVMF UEFI CD + e1000 |
| `make run-uefi-nvme` | OVMF + xHCI/USB-HID + NVMe + GPT + diskfs |
| `make run-iso-headless` | 6 sn başsız BIOS önyükleme |
| `make run-kernel` | GRUB'suz doğrudan `-kernel` |

Bu komutlar `qemu-system-*` ve (UEFI için) OVMF gerektirir.

### 2.3 Gerçek donanım testleri
Hedef: Intel i5-1135G7 (Tiger Lake) + Micron 2210 NVMe.
Durum: **belgelenmiş gerçek-donanım sonucu henüz yok**; matris
`docs/HARDWARE_COMPATIBILITY.md`.

## 3. Kapsam Boşlukları (dürüst liste)

- Bellek baskısı / OOM testleri
- Dosya sistemi bozulma enjeksiyonu (diskfs'de kısmi: bitmap bozulması test ediliyor)
- SMP yarış testleri (yalnız 2 CPU açılış testi var)
- Ağ paket fuzzing
- Syscall fuzz (geçersiz argümanlar)
- Uzun süreli (24 saat+) kararlılık
- Gerçek donanım önyükleme/yanmak

## 4. CI (önerilen)

```yaml
- run: make check
- run: make test-full   # QEMU runner'da
```
