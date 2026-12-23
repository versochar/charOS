# 64-bit Kullanıcı Alanı Wayland Benzeri Compositor — Tasarım

**Tarih:** 2026-12-20  
**Durum:** Onay bekliyor  
**Kapsam:** charOS 64-bit çekirdek (`kernel64.elf`) + ring-3 kullanıcı alanı

## 1. Amaç

charOS'un 64-bit hattında, 32-bit taraftaki çekirdek-içi pencere yöneticisinden farklı olarak, **kullanıcı alanında çalışan Wayland benzeri bir compositor** ve onunla paylaşımlı yüzeyler üzerinden konuşan istemci uygulamaları kurmak.

Başarı ölçütü:

- 64-bit çekirdek, kullanıcı alanındaki compositor'a ekran tamponu ve paylaşımlı yüzeyler eşleyebilmeli; fare/klavye olaylarını iletebilmeli.
- Ring-3 compositor bir masaüstü çizip pencereleri yönetebilmeli: oluşturma, haritalama, çizim, odak, z-sırası, sürükleme, kapatma.
- Ring-3 istemci ayrı bir süreçte kendi paylaşımlı yüzeyine çizim yapıp compositor'a commit edebilmeli.
- Boot/QEMU testi pencere içeriğini, odak/sürükleme/kapatma davranışını ve klavye yönlendirmesini piksel ve durum doğrulamasıyla kanıtlamalı.
- Mevcut 64-bit ve 32-bit regresyon testleri bozulmamalı.

## 2. Neden Bu Yaklaşım

Önceki tartışmada üç seçenek vardı: çekirdek-içi 64-bit WM, mevcut `wmde64/panel64` durum modüllerini bağlamak ve kullanıcı alanı Wayland benzeri compositor. Kullanıcı üçüncüyü seçti.

Gerekçe:

- Wayland modeli doğal olarak **compositor + istemci + paylaşımlı tampon** ayrımına dayanır; pencere yönetimi ve çizim kullanıcı alanında kalır.
- Çekirdek yalnızca mekanizma sağlar: ekran, paylaşımlı bellek, girdi, IPC. Politika ve pencere düzeni compositor sürecindedir.
- 32-bit'teki `wm.c`/`comp.c` çekirdek-içi modeli 64-bit'e taşınmak yerine 64-bit'in kendi izolasyon (per-task CR3) ve ring-3 altyapısıyla uyumlu bir yol açılır.
- Mevcut `wmde64/panel64/taskbar64/launcher64` host-testli durum modülleri korunur; bunlar çizim yapmadığı ve 1920x1080'e sabit olduğu için compositor'ın çekirdeği olarak kullanılmaz. `glcomp64` gerçek compositor değil (yalnızca hash tabanlı sunum taklidi), `comp64.c` ise uyumluluk sertifikası modülüdür.

## 3. Mevcut 64-bit Sınırlar (Tasarımı Belirleyen Gerçekler)

- `kernel64.c` tek dosyada ~7.3k satır; GOP framebuffer konsolu 32bpp VRAM'e doğrudan yazıyor, arka tampon/damage yok.
- 64-bit'te fare sürücüsü yok; PS/2 mouse IRQ12 kurulu değil. USB'de yalnız HID boot klavye var (xHCI/EHCI). PIC'te yalnız IRQ0 açık.
- Kullanıcı adres alanı `0x40000000–0x401FFFFF` (2MB) ile sınırlı; `paging64_create_cr3` tek PT ayırıyor. `brk`/`mmap` global durum kullanıyor, görev başına değil.
- Görev başına yalnız 1 kod + 1 veri + 1 yığın sayfası eşleniyor; `k64_task_ptr_ok` yalnız bu üç aralığı kabul ediyor. `fork` bu üç sayfayı kopyalıyor.
- 64-bit syscall tablosu 84 giriş; fb/girdi/pencere/IPC syscall'ı yok.
- Boot akışı testleri çalıştırıp `ALL TESTS PASS` sonrası `hlt` döngüsüne giriyor; kalıcı init/desktop süreci yok.
- Kullanıcı ikilileri `user/lib64` flat blob olarak çekirdeğe gömülüp `0x40004000`'e yükleniyor.

## 4. Hedefler / Hedef Olmayanlar

### Hedefler (bu proje)

1. Çekirdekte ekran tamponu, paylaşımlı yüzey, girdi kuyruğu ve basit IPC mekanizmaları.
2. Çok sayfalı kullanıcı görevi yükleme ve görev başına adres alanı desteği.
3. PS/2 fare + PS/2 klavye ve mevcut USB HID klavye yolundan girdi toplama.
4. Ring-3 `wlcomp64` compositor: masaüstü zemini, pencere çerçevesi/başlığı/kapatma düğmesi, odak/z-sırası, sürükleme, maximize/restore, istemci yüzeyi kompozisyonu, yazılım imleci. **Hyprland benzeri hedef (M3):** dinamik döşeme (master-stack/dwindle), klavyeyle odak/taşıma, çalışma alanları, boşluk/kenarlık, yumuşak animasyonlar; serbest sürükleme de korunur.
5. Ring-3 `wldemo64` istemci: paylaşımlı yüzey oluşturma, çizim, commit, pointer/klavye/close olaylarını işleme.
6. En az iki istemci penceresiyle çalışan otomatik boot testi: piksel doğrulaması + sentetik fare/klavye olayları + kapatma.
7. Host testi (`make test-wlcomp64`) ve mevcut testlerin korunması.
8. Türkçe dokümantasyon güncellemeleri (`CHANGELOG.md`, `docs/KNOWN_ISSUES.md`, `docs/ROADMAP.md`, `docs/BUILD_AND_TEST.md`, 64-bit syscall notları).

### Hedef Olmayanlar (ilk teslim)

- Gerçek Wayland wire protokolü / `libwayland` uyumluluğu, `wl_drm`/DMA-BUF, GPU hızlandırma, DRM/KMS.
- X11 uyumluluğu, çoklu monitör, HiDPI, VRR, katmanlı pencere efektleri.
- Ses, pano, sürükle-bırak, bildirimler, sanal terminal, uygulama başlatıcı.
- İstemci başına tam sandbox/izin modeli; ilk aşamada aynı uid/root güveni.
- USB HID fare (PS/2 fare ilk aşamada yeterli; USB HID fare sonraki iş).
- Kalıcı init süreci, servis yöneticisi, oturum kaydetme/geri yükleme.
- Tam POSIX fork/exec/sinyal genişletmesi (mevcut sınırlar korunur; compositor/istemci fork kullanmaz).

### Anti-hedefler

- Çekirdek içine pencere yöneticisi politikası gömmek (32-bit `wm.c`'yi 64-bit'e kopyalamak).
- Compositor'ı tek dosyada kernel testinin içine gömmek veya çekirdek thread'i olarak çalıştırmak.
- Framebuffer VRAM'ini doğrudan her istemciye açmak.
- İlk aşamada tam Wayland protokol kütüphanesi yazmaya çalışıp görünür sonucu geciktirmek.

## 5. Mimari

```
+--------------------------------------------------------------+
| Ring-3: wldemo64 (istemci)      wldemo64 (istemci)           |
|   libwl64 + lib64                libwl64 + lib64              |
|   SYS_SHM_* / SYS_IPC_*          SYS_SHM_* / SYS_IPC_*        |
+---------------------+--------------------+-------------------+
                      | 64B mesajlar (IPC)|  paylaşımlı yüzeyler
+---------------------v--------------------v-------------------+
| Ring-3: wlcomp64 compositor                                   |
|   - protokol sunucusu (surface/toplevel/seat)                |
|   - pencere listesi, odak/z-sırası, hit-test, sürükleme       |
|   - yazılım render: arka plan, çerçeve, başlık, imleç        |
|   - SYS_DISPLAY_MAP / SYS_DISPLAY_FLUSH                      |
|   - SYS_INPUT_READ                                            |
+--------------------------------------------------------------+
| Çekirdek (kernel64.elf)                                       |
|   gfx64: ekran arka tamponu + VRAM flush                      |
|   shm64: paylaşımlı yüzey nesneleri + görev eşlemeleri        |
|   input64: PS/2 fare/klavye IRQ + USB HID klavye + kuyruk     |
|   ipc64: dinleme/bağlantı + 64B mesaj kuyrukları              |
|   task64: çok sayfalı kullanıcı VM + yükleyici + CR3          |
+--------------------------------------------------------------+
| Donanım: GOP framebuffer, i8042 (PS/2), xHCI/EHCI (USB HID)   |
+--------------------------------------------------------------+
```

### 5.1 Çekirdek: Kullanıcı Adres Alanı ve Görev Yükleme

Mevcut 2MB pencere ve tek PT sınırı genişletilir:

- Kullanıcı sanal penceresi `0x40000000–0x50000000` (256MB) olur; PD girişleri ihtiyaç oldukça PT ayırır.
- `paging64_create_cr3` yalnız PML4/PDPT/PD ayırır; `paging64_map_user_page_cr3` gerekli PT'yi `pmm64_alloc_frame()` ile temin eder. `paging64_free_cr3` tüm present PT'leri serbest bırakır.
- BSP'nin global sayfa tablosu için de aynı çoklu-PT desteği sağlanır (eski `paging64_map_user_page` çağrıları korunur).
- `k64_task64` alanları: `brk_cur`, `mmap_next`, `map_count`, `struct k64_task_map maps[8]` (shm/display eşlemeleri), `sig_tramp_va`, `tramp_phys`, `code/data/stack_npages` ve sayfa fiziksel adres dizileri.
- `k64_user_range_ok(va, len)` mevcut görevin CR3'ünde her sayfanın present olduğunu doğrular; `k64_task_ptr_ok` bunu kullanır. Kernel adresleri ve eşlenmemiş kullanıcı adresleri reddedilir.
- `k64_task_user_phys` sayfa tablosu yürüyüşüyle herhangi bir eşli kullanıcı sayfasını fiziksel adrese çevirir (waitpid status, sinyal trampolini, fork kopyası için).
- `brk`/`mmap` görev başına çalışır (görevin CR3'üne eşler). BSP test yolu eski davranışını korur.
- Yeni GUI görevleri için düzen:
  - kod: `0x40004000` (RO+X, blob boyu kadar, en fazla 128KB)
  - yığın: `0x40028000–0x4002C000` (16KB, RW+NX)
  - sinyal trampolini: `0x4002F000` (4KB, RO+X, ayrı sayfa)
  - veri/BSS: `0x40030000–0x40050000` (128KB, RW+NX; BSS sıfırlanır)
  - heap/brk: `0x40100000–0x41000000`
  - mmap: `0x41000000–0x42000000`
  - display arka tamponu: `0x42000000` (en fazla 16MB)
  - paylaşımlı shm eşlemeleri: `0x44000000–0x50000000` (görev başına bump VA)
- Yeni yükleyici `k64_spawn_gui_task(blob, blob_size, cpu_slot, pid, out_pid)` (M1A'da uygulandı):
  - Blob biçimi: 32B `struct k64_gui_blob_hdr { u32 magic("K64G"); u32 version; u32 code_size; u32 data_size; u32 bss_size; u32 reserved; u64 entry; }` + `code_size` bayt kod + `data_size` bayt başlatılmış veri. BSS `bss_size` kadar sıfırlanır; ayrı segment/ELF/relocation tablosu yoktur.
  - Kodu `K64_GUI_CODE_VA` RO+X, veri/BSS'i `K64_GUI_DATA_VA` RW+NX, 4 sayfa yığını ve trampolin sayfasını görevin CR3'üne eşler.
  - görev tablosuna `READY` olarak ekler; `k64_sched_pick` ile AP zamanlayıcısında çalışır.
  - Eski `k64_sched_run_test` ve `ulibtest` yükleme yolları değişmeden kalır.
- `SYS_YIELD` gerçekten yeniden zamanlamaya yol açar (`resched_flag`), böylece compositor/istemci döngüleri `sleep_ms` yanında `yield` de kullanabilir.
- Exception yolu (`k64_common`) C handler öncesi tüm GPR'leri korur; `#BP` sonrası devam eden boot testi canlı register'ları bozmaz.

### 5.2 Ekran (Display) Aygıtı

- Çekirdek, GOP framebuffer boyutunda (`k64_fb_w × k64_fb_h`, 32bpp XRGB) bir **RAM arka tamponu** ayırır (PMM sayfaları; pitch = genişlik × 4).
- VRAM'e doğrudan kullanıcı erişimi verilmez; compositor arka tampona çizer, `SYS_DISPLAY_FLUSH` ile dikdörtgen VRAM'e kopyalanır.
- Syscall'lar:
  - `SYS_DISPLAY_INFO = 84`: `(uout{width,height,pitch,bpp}, _, _)` → 1 aktif / 0 yok / -1 hata.
  - `SYS_DISPLAY_MAP = 85`: `(_, _, _)` → arka tamponun kullanıcı VA'sı (sabit `0x42000000`) / -1. Yalnız root/ilk compositor; tekrar çağrı aynı VA'yı döner.
  - `SYS_DISPLAY_FLUSH = 86`: `(x, y, (w<<32)|h)` → 0 / -1. 64-bit syscall yolu 3 argüman taşıdığı için w/h üst/alt 32 bitte paketlenir. Arka tampondan VRAM'e kırpılmış kopya; `k64_display_flushes` sayacı artar.
- Framebuffer yoksa (`k64_fb_ready == 0`) syscall'lar -1 döner; GUI testi atlanır ve mevcut testler etkilenmez.
- **Konsol sahipliği (builder-check kararı):** Compositor ilk kez `SYS_DISPLAY_MAP` çağırana kadar çekirdek framebuffer konsolu (`k64_ser_putc` üzerinden GOP'a yazma) eskisi gibi çalışır. Bu çağrıdan sonra çekirdek framebuffer konsol çizimi kapatılır (`k64_fb_console_off = 1`), çekirdek logları yalnız seri porta gider; böylece test/geç log satırları compositor piksellerini ezmez. Compositor ekranın tek sahibidir; son `ALL TESTS PASS` mesajı seri logda kalır, ekranda son masaüstü karesi korunur. Fiziksel doğrulama modunda compositor çalışmıyorsa konsol davranışı değişmez.

### 5.3 Paylaşımlı Yüzeyler (`shm64`)

Wayland `wl_shm`'in minimal karşılığı; dosya tanımlayıcı geçişi yoktur, yüzeyler çekirdek nesne kimliğiyle adreslenir.

- Sabit sınırlar: en fazla 8 yüzey, yüzey başına en fazla `1024×768×4` (3MB, 768 sayfa), 32bpp XRGB, pitch = `w*4`; toplam 32bpp XRGB.
- Nesne: `{used, id, owner_pid, uid, w, h, stride, size, pages[768], map_count, destroyed}`.
- Syscall'lar:
  - `SYS_SHM_CREATE = 87`: `(w, h, flags)` → yüzey id / -1. Sayfalar PMM'den sıfırlanarak ayrılır; `flags` yalnız 0.
  - `SYS_SHM_MAP = 88`: `(id, _, _)` → çağıranın adres alanına eşlenmiş VA / -1. Görev başına `maps[8]` tablosuna `{used, obj_id, va, pages}` olarak kaydedilir; VA `0x44000000`'den bump ile ayrılır; aynı görev aynı yüzeyi tekrar eşlerse aynı VA döner ve map_count artmaz.
  - `SYS_SHM_UNMAP = 89`: `(id, _, _)` → 0 / -1. Yalnız çağıranın eşlemesini kaldırır.
  - `SYS_SHM_INFO = 90`: `(id, uout{w,h,stride,size}, _)` → 0 / -1.
  - `SYS_SHM_DESTROY = 91`: `(id, _, _)` → 0 / -1. Sahibi işaretler; tüm eşlemeler kalkınca sayfalar serbest bırakılır.
- Erişim kuralı (ilk aşama): aynı uid veya root. Compositor, istemcinin yüzeyini `SYS_SHM_MAP` ile kendi adres alanına eşleyip okur; istemci kendi yüzeyine yazar. Çekirdek kopyalama yapmaz.

### 5.4 Girdi Alt Sistemi (`input64`)

- Tek çekirdek kuyruğu: 128 olay, her biri 16 bayt:
  `struct k64_input_event { u32 type; u32 code; i32 x; i32 y; }`
  - `type=1 KEY_PRESS`, `2 KEY_RELEASE`: `code` = ASCII (veya normalize edilmiş tuş kodu).
  - `type=3 POINTER_MOVE`: `x,y` = göreli hareket.
  - `type=4 POINTER_BUTTON`: `code` = tuş bitmaskesi (bit0 sol).
  - `type=5 WHEEL`: `code` = tekerlek adımı.
- Kaynaklar:
  - **PS/2 fare:** 32-bit `kernel/drivers/mouse.c` mantığı 64-bit'e uyarlanır: i8042 AUX init, IRQ12 (vektör 44) + cascade IRQ2, 3 baytlık paket çözücü, `dy` işareti ekran yönüne çevrilir.
  - **PS/2 klavye:** IRQ1 (vektör 33), set-1 scancode → ASCII; Shift/Ctrl durumu. QEMU varsayılan PS/2 klavyesi ve PS/2 klavyeli donanım için yedek yol.
  - **USB HID klavye:** Mevcut xHCI/EHCI boot protokolü sürücüsü korunur; `k64_input_poll()` xHCI interrupt event ringini kontrol edip HID usage → ASCII eşler ve TRB'yi yeniden silahlandırır. Çekirdek testlerindeki `sendkey` yolu bozulmaz.
- Syscall:
  - `SYS_INPUT_READ = 92`: `(ubuf, max_events, flags)` → okunan olay sayısı (0 = boş) / -1. Nonblocking; `flags` şimdilik 0.
  - Test/çekirdek içi enjeksiyon: `k64_input_push_event()` (fare/klavye/buton).
- IRQ yönlendirmesi: BSP'de kesmeler açıkken IRQ1/IRQ12 kuyruğa yazar; AP'de çalışan compositor `SYS_INPUT_READ` ile kuyruğu boşaltır. Kuyruk tek üretici/çok tüketici için kısa süreli `cli/sti` veya atomik başlık/kuyruk ile korunur.

### 5.5 IPC (`ipcchan64`)

Wayland'in Unix soketi yerine minimal çekirdek mesaj kanalı (mevcut host-testli durum modeli `ipc64.c` ile isim çakışmaması için çekirdek API'si `ipcchan_*` adını kullanır):

- Mesaj boyutu sabit **64 bayt**: `struct wl64_msg` (aşağıda).
- Tek sunucu (compositor) uç noktası ve en fazla 8 istemci bağlantısı.
- Syscall'lar:
  - `SYS_IPC_LISTEN = 93`: `(_, _, _)` → sunucu id (1) / -1. İlk çağıran görev sunucu sahibi olur.
  - `SYS_IPC_CONNECT = 94`: `(server_id, _, _)` → bağlantı id (>0) / -1.
  - `SYS_IPC_SEND = 95`: `(id, const struct wl64_msg*, _, _)` → 0 / -1. Sunucu `id=conn_id` ile istemciye; istemci `id=server_id` ile sunucuya gönderir. Sunucu kuyruğunda kaynak `conn_id` korunur.
  - `SYS_IPC_RECV = 96`: `(id, struct wl64_msg*, _, _)` → 1 mesaj var / 0 boş / -1 hata. Sunucu `id=server_id` ile tüm istemci mesajlarını (kaynak kimliği mesaj zarfında) alır; istemci `id=conn_id` ile kendi kuyruğunu alır.
  - `SYS_IPC_CLOSE = 97`: `(id, _, _)` → 0 / -1. Bağlantı kuyruklarını temizler.
- Kuyruklar halka tampon (bağlantı başına 32 mesaj); nonblocking. Compositor/istemci boşsa `sleep_ms(5..10)` ile bekler.

### 5.6 Syscall Tablosu Özeti

`K64_NSYS` aşamalı büyür: M1B'de 87 (84–86 display), M1C'de 92 (87–91 shm), M1D'de 93 (92 input), M1E'de 98 (93–97 ipc), M3'te 99 (98 gui_spawn: 0=demo, 1=terminal). Mevcut 0..83 numaraları değişmez.

| Nr | Ad | Argümanlar | Dönüş |
|----|----|------------|-------|
| 84 | DISPLAY_INFO | `uout{width,height,pitch,bpp}` | 1/0/-1 |
| 85 | DISPLAY_MAP | - | VA / -1 |
| 86 | DISPLAY_FLUSH | `x,y,(w<<32)\|h` | 0 / -1 |
| 87 | SHM_CREATE | `w,h,flags` | id / -1 |
| 88 | SHM_MAP | `id` | VA / -1 |
| 89 | SHM_UNMAP | `id` | 0 / -1 |
| 90 | SHM_INFO | `id,uout{w,h,stride,size}` | 0 / -1 |
| 91 | SHM_DESTROY | `id` | 0 / -1 |
| 92 | INPUT_READ | `ubuf,max_events,flags` | olay sayısı / -1 |
| 93 | IPC_LISTEN | - | server_id / -1 |
| 94 | IPC_CONNECT | `server_id` | conn_id / -1 |
| 95 | IPC_SEND | `id,msg_ptr` | 0 / -1 |
| 96 | IPC_RECV | `id,msg_ptr` | 1/0/-1 |
| 97 | IPC_CLOSE | `id` | 0 / -1 |

Kullanıcı sarmalayıcıları `include/user64/charos64.h` ve `user/lib64/ulib64.c`'ye eklenir; 64-bit syscall tablosu testi aşamalı olarak güncellenir (M1B: 87/87, M1C: 92/92, M1D: 93/93, M1E: 98/98).

### 5.7 Kullanıcı Alanı Wayland Benzeri Protokol (`libwl64`)

`include/user64/wl64.h` ve `user/gui/libwl64.c`:

```c
struct wl64_msg {
    u32 object;
    u16 opcode;
    u16 len;       /* kullanılan veri uzunluğu */
    u32 a, b, c, d;
    char text[32];
    u32 source;    /* sunucu kuyrugunda kernel doldurur: kaynak conn_id */
    u32 pad;
}; /* 64 bayt */
```

- Kernel sunucu kuyruğuna gelen mesajda `source` alanını gönderen istemcinin `conn_id`'si ile doldurur; istemci kuyruğunda `source=server_id` olur. İstemciler `source` alanını 0 gönderir. Sunucu yanıt gönderirken `SYS_IPC_SEND(conn_id, msg)` kullanır. Böylece tek sunucu kuyruğunda çoklu istemci karışmaz.

- İstemci nesne kimliklerini kendi belirler: `object=1` compositor, `object=2` shm/seat gibi sanal nesneler, `object>=10` yüzeyler.
- İstemci → sunucu opcode'ları:
  - `WL_OP_CREATE_SURFACE (1)`: `a=surface_id, b=shm_id, c=w, d=h`
  - `WL_OP_DESTROY_SURFACE (2)`: `object=surface_id`
  - `WL_OP_SET_TITLE (3)`: `object=surface_id, text=başlık`
  - `WL_OP_COMMIT (4)`: `object=surface_id` (istemci shm'e çizimini bitirdi)
  - `WL_OP_MOVE (5)`: `object=surface_id, a=x, b=y` (isteğe bağlı istemci önerisi)
- Sunucu → istemci olayları:
  - `WL_EV_CONFIGURE (1)`: `object=surface_id, a=w, b=h`
  - `WL_EV_CLOSE (2)`: `object=surface_id`
  - `WL_EV_POINTER_ENTER (3)`: `a=yerel_x, b=yerel_y`
  - `WL_EV_POINTER_MOTION (4)`: `a=yerel_x, b=yerel_y`
  - `WL_EV_POINTER_BUTTON (5)`: `a=buton, b=basıldı`
  - `WL_EV_KEY (6)`: `a=ASCII, b=basıldı`
  - `WL_EV_FOCUS (7)`: `a=1/0`
- `libwl64` yardımcıları: `wl64_connect`, `wl64_send`, `wl64_recv`, `wl64_surface_create`, `wl64_surface_set_title`, `wl64_surface_commit`, `wl64_shm_create_map`, `wl64_surface_destroy`.

Bu protokol gerçek Wayland wire formatı değildir; aynı nesne/olay modelini ve paylaşımlı tampon yaklaşımını taşıyan charOS'a özgü minimal bir sözleşmedir.

### 5.8 `wlcomp64` Compositor

Kullanıcı alanında `user/gui/wlcomp64.c`; saf pencere mantığı `user/gui/wm_core.c` içinde (host test edilebilir), çizim/IO `wlcomp64.c` içinde.

- Başlangıç:
  - `SYS_DISPLAY_INFO` + `SYS_DISPLAY_MAP` ile ekran tamponunu eşler.
  - `SYS_IPC_LISTEN` ile sunucu olur.
  - Kendi 8x16 bitmap font tablosunu kullanır (32-bit `gfx.c`/`k64font.h`'den uyarlanmış ASCII tablo; çekirdeğe bağımlılık yok).
- Pencere durumu (`wm_core`):
  - `struct wm_win { id, conn, shm_id, x, y, w, h, title[32], mapped, focused, z, maximized, sx, sy, sw, sh, pix_ptr, stride }`
  - En fazla 16 pencere; z sırası, odak, hit-test (başlık, kapatma düğmesi, maximize, istemci alanı, kenarlıklar).
- Çizim:
  - Arka plan rengi + alt panel (yükseklik 28px: "charOS 64" ve pencere düğmeleri; ilk teslimde basit başlık listesi).
  - Her pencere: 1px kenarlık, 18px başlık çubuğu (odaklı/odaksız renk), başlık metni, sağda kapatma `X` ve maximize `[]` düğmeleri, istemci yüzeyi içeriği kırpılarak blit.
  - Yazılım imleci en üstte (beyaz ok, siyah kenar) çizilir.
  - Kirli dikdörtgen birleşimi tutulur; `SYS_DISPLAY_FLUSH(dirty)` çağrılır.
- Girdi:
  - `SYS_INPUT_READ` döngüsü; pointer hareketi imleci günceller, pencere içindeyse istemciye yerel koordinat gönderir.
  - Sol tık: en üstteki pencereyi bulur; başlıkta sürükleme başlar; kapatma düğmesinde `WL_EV_CLOSE` gönderir ve pencereyi kaldırır; maximize düğmesinde durumu değiştirir; istemci alanında `WL_EV_POINTER_BUTTON` gönderir.
  - Klavye: odaklı istemciye `WL_EV_KEY`; odak yoksa yok sayılır.
  - Kapatma sonrası odak bir sonraki görünür pencereye geçer.
- IPC:
  - `SYS_IPC_RECV` ile istemci mesajlarını işler: surface create/destroy/title/commit; commit sonrası pencere haritalanır ve `WL_EV_CONFIGURE` gönderilir; bağlantı koparsa pencereleri kapatır.
- Döngü: input + IPC tara → gerekirse composite + flush → `SYS_SLEEP_MS(10)` (veya yield).

### 5.9 `wldemo64` İstemci

`user/gui/wldemo64.c`:

- `SYS_SHM_CREATE(240, 140)` + `SYS_SHM_MAP` ile yüzey oluşturur.
- Yüzeyi doldurur: pid'e göre farklı renk, üzerine basit desen/çizgi ve `u_print` ile seri log.
- `WL_OP_CREATE_SURFACE`, `WL_OP_SET_TITLE("DEMO <pid>")`, `WL_OP_COMMIT` gönderir.
- Olay döngüsü:
  - `WL_EV_POINTER_BUTTON` / `WL_EV_KEY`: yüzey rengini değiştirir, yeniden çizer ve commit eder (piksel testinin klavye/fare yönlendirmesini görmesini sağlar).
  - `WL_EV_CONFIGURE`: boyut değişirse yeni shm oluşturup yüzeyi günceller (ilk teslimde opsiyonel; pencere boyutu sabit kalabilir).
  - `WL_EV_CLOSE`: yüzeyi temizleyip `u_exit(0)`.
- İki demo süreci aynı blob'dan başlatılır; renk/başlık `getpid()` ile ayrışır.

### 5.10 Boot ve Test Akışı

- Mevcut test sırası korunur; `k64_sched_run_test()` tamamlandıktan sonra yeni `k64_gui_run_test()` çalışır (framebuffer ve en az bir AP varsa; yoksa `[K64] wl compositor [SKIP]`).
- `k64_gui_run_test()`:
  1. Görev tablosunu temizler; `wlcomp64` blob'unu slot 1'de compositor olarak, iki `wldemo64` blob'unu aynı/uygun AP slotunda istemci olarak başlatır.
  2. `k64_sched_enable = 1`; BSP kesmeleri açık bekleme döngüsüne girer.
  3. Compositor `SYS_DISPLAY_FLUSH` çağırdığında `k64_display_flushes` artar; test en az bir flush ve pencere piksellerinin göründüğünü doğrular (masaüstü arka planı, başlık rengi, istemci iç rengi).
  4. Sentetik fare olayları enjekte edilir: pointer'ı pencere B başlığına taşı, bas, sürükle; başlık renginin B'ye geçtiğini ve B istemci renginin yeni konumda göründüğünü doğrula.
  5. Odaklı istemciye tuş olayı enjekte et; istemci yüzey rengini değiştirsin; pikselin değiştiğini doğrula.
  6. Pencere B'nin kapatma düğmesine tıkla; pencerenin kaybolduğunu ve odak/çizimin A'ya döndüğünü doğrula.
  7. Başarıda `[K64] user-space wl compositor window/drag/focus/close [PASS]`; hata durumunda aşama numarasıyla `[FAIL]` ve `ok = 0`.
  8. Görevleri sonlandır/temizle; framebuffer son masaüstü görüntüsünü korur, ardından normal `ALL TESTS PASS (halt)` / fiziksel doğrulama akışı devam eder.
- Etkileşimli mod (tamamlandı, M3 takip): loader, ESP'de `\boot\gui.mode` dosyası varsa `k64_bootinfo.gui_mode` bayrağını set eder; çekirdek testleri atlayıp `k64_gui_interactive_run()` ile AP'ler için ring-3 boş döngü sayfası eşler, `wlcomp64` + iki `wldemo64` görevini AP1'de başlatır, BSP PS/2 IRQ'larını işleyip `sti; hlt` döngüsünde bekler. `build/charos64-gui.iso` (`efiboot-gui.img` içinde `/boot/gui.mode`) ayrı üretilir; `make run-uefi64-gui` bu ISO'yu grafik pencereyle açar, `scripts/gui64_interactive.py` QMP ile gerçek PS/2 klavye/fare olaylarını doğrular. Normal test ISO'su değişmeden otomatik test modunda kalır. Bu modda USB HID başlatılmaz (PS/2); kapatma/çıkış kısayolu ve uygulama başlatıcı yoktur.

## 6. Dosya ve Bileşen Yerleşimi

| Dosya | İçerik |
|-------|--------|
| `include/arch/x86_64/longmode.h` | Yeni kullanıcı VM sabitleri, syscall numaraları, shm/input/ipc/gui API prototipleri |
| `kernel/arch/x86_64/paging64.c` | Çoklu PT kullanıcı eşleme, `cr3` PT serbest bırakma, VA→fizik çeviri |
| `kernel/arch/x86_64/kernel64.c` | Görev alanları, `k64_user_range_ok`, çok sayfalı görev yükleyici, syscall glue, GUI boot testi |
| `kernel/arch/x86_64/gfx64.c` | Ekran arka tamponu, `SYS_DISPLAY_*`, VRAM flush |
| `kernel/arch/x86_64/shm64.c` | Paylaşımlı yüzey nesneleri, `SYS_SHM_*`, görev eşleme kayıtları |
| `kernel/arch/x86_64/input64.c` | Girdi kuyruğu, PS/2 fare/klavye, USB HID klavye/fare rapor çevirisi, `SYS_INPUT_READ` |
| `kernel/arch/x86_64/ipcchan64.c` | Sunucu/bağlantı kuyrukları, `SYS_IPC_*` (mevcut host-testli `ipc64.c` durum modeli korunur) |
| `kernel/arch/x86_64/k64vec.S` | IRQ1/IRQ12 stub'ları (mevcut IRQ0/AP timer yanında) |
| `kernel/arch/x86_64/idt64.c` | Vektör 33/44 kayıtları |
| `include/user64/charos64.h`, `user/lib64/ulib64.c` | Syscall 84..98 sarmalayıcıları |
| `include/user64/wl64.h` | Protokol mesajı (64B), opcode'lar, sabitler, saf yardımcı prototipleri |
| `user/gui/wm_core.c/.h` | Saf pencere/odak/z-sıra/hit-test mantığı (host test edilebilir) |
| `user/gui/wl64_proto.c` | Saf mesaj kurucuları/doğrulama (host test edilebilir) |
| `user/gui/libwl64.c` | İstemci/sunucu mesaj ve yüzey yardımcıları |
| `user/gui/wlcomp64.c` | Ring-3 compositor + yazılım renderer + animasyon/snap/fullscreen/başlatıcı menüsü |
| `user/gui/wldemo64.c` | Ring-3 demo istemci |
| `user/gui/wlterm64.c` | Ring-3 basit terminal istemcisi (`TERM`, tuş yankılama, configure) |
| `user/gui/font8x8.h` | 8x8 ASCII bitmap font (compositor baslik metni) |
| `user/gui/gui64.ld` | GUI programları için çok sayfalı kullanıcı bağlantı düzeni |
| `scripts/mkblob64.py` | ELF64 → `k64_gui_blob_hdr` + code + data blob üretici |
| `kernel/arch/x86_64/gui64_blob.S` | wlcomp64/wldemo64/wlterm64 blob'larını çekirdek `.rodata64`'e gömen `.incbin` |
| `tests/host/test_wlcomp64.c` | wm_core + protokol + shm/event mantığı host testi |
| `Makefile` | GUI blob üretimi, `K64L_C_SRCS`/`K64L_OBJS` eklemeleri, `test-wlcomp64`, `run-uefi64-gui` |
| `scripts/gui64_harness.py` | QEMU/QMP ekran görüntüsü ve piksel doğrulama yardımcısı (boot sonu) |
| `scripts/gui64_interactive.py` | Etkileşimli QMP testi (PS/2 ve `--usb-mouse` ile USB HID fare) |
| `scripts/build_and_vm64.sh`, `scripts/gui64_usb_boot.py` | Fiziksel USB GUI imajı üretimi ve QEMU USB boot doğrulaması |
| `docs/*` | CHANGELOG, KNOWN_ISSUES, ROADMAP, BUILD_AND_TEST, ARCHITECTURE, SYSTEM_CALLS (64-bit bölümü) |

## 7. Kilometre Taşları

### M1 — Çekirdek GUI Alt Yapısı
- Çoklu PT kullanıcı VM + görev başına brk/mmap + VA→fizik çeviri + çok sayfalı görev yükleyici.
- `gfx64` (display info/map/flush), `shm64` (create/map/unmap/info/destroy).
- `input64` (PS/2 fare + klavye IRQ, USB HID klavye poll, input_read).
- `ipc64` (listen/connect/send/recv/close).
- Syscall 84..104 + lib64 sarmalayıcıları + syscall tablosu 105/105 testi.
- Host/derleme testleri: `make check`, `make check64`, mevcut 64-bit VM testleri bozulmaz.

### M2 — Compositor + İstemci + Boot Testi
- `libwl64`, `wl64_proto`, `wm_core`, `wlcomp64`, `wldemo64` ve GUI linker script. (M2A: `wl64.h`, `wl64_proto.c`, `libwl64.c`, `wm_core` ve 52 PASS host testi; M2B/M2C: `gui64.ld`, `mkblob64.py`, `wlcomp64` compositor, `wldemo64` istemci, boot testi `window/drag/focus/close` PASS, tam VM 41 PASS — tamamlandı.)
- Blob üretimi + çekirdek testine `k64_gui_run_test()` eklenmesi.
- Pencere oluşturma/commit/çizim, odak/z-sırası, başlıktan sürükleme, kapatma düğmesi, klavye yönlendirmesi.
- Boot testinde piksel + sentetik girdi doğrulamaları; `make test-wlcomp64` host testi.
- Dokümantasyon güncellemeleri.

### M3 — Masaüstü Olgunlaştırma (özel wlcomp64 iptal edildi; i3 4.25-charOS masaüstü kullanılıyor)
> **2026-12-20 güncellemesi:** Özel wlcomp64 masaüstü kernel/ISO'dan kaldırıldı; i3 4.25 kaynağı `third_party/i3/` altına aktarıldı ve `user/gui/i3_core.c` + `user/gui/i3comp64.c` ile charOS'a uyarlandı (ağaç düzeni, 10 çalışma alanı, i3bar, launcher, floating/fullscreen/resize, Super kısayolları).
> **2026-12-21 güncellemesi:** i3 config (`user/gui/i3_config.c`, `/boot/i3.conf` + `/boot/i3.d/` → `/etc/i3/config` + `/etc/i3/conf.d/*`, include/criteria/for_window/assign/renk/font/exec), parçalı `i3-msg` IPC (2047B), tam JSON + event/subscribe (`i3msg64`, `i3event64`), `u_gui_exec` argv/keyfi komut, marks/scratchpad, Super+fare tiling swap ve RTC i3bar saati eklendi. Aşağıdaki maddeler tarihsel M3 hedefleridir; güncel durum için `third_party/i3/CHAROS_ADAPTATION.md`, `CHANGELOG.md` ve `docs/KNOWN_ISSUES.md` i3 bölümüne bakın.
- Panel/görev çubuğu (pencere düğmeleri, tıklayınca odak/minimize/restore, çalışma alanı göstergeleri, sağda `MENU`). **Tamamlandı.**
- Kenardan fareyle yeniden boyutlandırma + `WL_EV_CONFIGURE` ile istemci yüzeyi yenileme. **Tamamlandı (sol/sağ/alt kenar; configure bırakmada; tiling/klavye resize'da da senkron).**
- Maximize/restore düğmesi, çoklu çalışma alanı, basit başlatıcı. **Maximize + 4 çalışma alanı + `MENU`/`Alt+Space` başlatıcı (TERMINAL/DEMO, `SYS_GUI_SPAWN=98`, `wlterm64`) tamam.**
- **Hyprland benzeri döşeme katmanı:** master-stack/dwindle/accordion dinamik düzen, boşluk/kenarlık, klavye kısayollarıyla pencere taşıma/odak/çalışma alanı değiştirme, yumuşak geçiş animasyonları (yazılım render). **Master-stack/dwindle/accordion + Alt+T/O/M/1-4/Q/Tab/HJKL/Shift+HJKL + açılış/geometri/çalışma alanı animasyonları tamam; oran/gap ayarı, çalışma alanı başına kalıcı tile sırası ve kapatma/solma animasyonu takipte.**
- **Fullscreen/snap:** `Alt+F` fullscreen (panel/başlık gizli, ölçekli blit), `Alt+S` snap sol/sağ/max/geri ve fareyle kenara sürükleme snap'i. **Tamamlandı.**
- Etkileşimli `\boot\gui.mode` + `run-uefi64-gui` hedefi, QMP `screendump` görsel doğrulama scripti. **Tamamlandı: `build/charos64-gui.iso`, `run-uefi64-gui`, `scripts/gui64_harness.py` (boot sonu) ve `scripts/gui64_interactive.py` (etkileşimli, 101 kontrol; `--usb-mouse` ile USB HID fare).**
- USB HID fare desteği ve fiziksel doğrulama (kullanıcı USB boot ile). **USB HID fare (`input64_hid_mouse_report`, xHCI/EHCI proto 1/2, xHCI Link TRB sarma düzeltmesi) ve canlı QMP poll doğrulaması tamam; `build/charos64-usb-gui.img` + `run-usb-gui` QEMU USB boot PASS; gerçek donanımda USB boot kullanıcıya bağlı.**

## 8. Test ve Doğrulama Planı

### Host
- `make test-wlcomp64`: `wm_core` (create/map/commit/focus/z-order/hit-test/drag/close/maximize), `wl64_msg` encode/decode, olay kuyruğu, shm boyut/pitch hesabı.
- Mevcut `make test-wserver64`, `test-de64`, `test-libc64`, `test-elf64`, `test-user64` değişmeden geçer.
- `make check`, `make check64`.

### VM (OVMF 64-bit)
- `make run-uefi64` veya `./scripts/vm_charos64_phys.sh --full`: tüm eski `[K64] ... [PASS]` satırları korunur.
- Yeni satır: `[K64] user-space wl compositor window/drag/focus/close [PASS]`.
- `K64 PASS` sayısı yeni testlerle artar; `ALL TESTS PASS` / `PHYSICAL VALIDATION PASS` akışı bozulmaz.
- Hata ayıklama: her test aşaması numarasıyla `[FAIL] stage=N`; compositor/istemci seri logları `[WL64]` önekiyle.

### Görsel / Etkileşimli
- QMP `screendump` ile PPM alıp beklenen renk noktalarını doğrulayan `scripts/gui64_harness.py` (M3).
- `run-uefi64-gui`: grafik pencerede (`QEMU64_DISPLAY`, varsayılan `gtk`) `charos64-gui.iso` açar; kullanıcı PS/2 fare/klavyeyle pencereleri sürükleyip kapatabilir, kısayolları kullanabilir (kapatmak için QEMU penceresini kapat).
- `scripts/gui64_interactive.py`: QMP üzerinden gerçek PS/2 klavye/fare olayları gönderir; tiling/düzen/swap/snap/fullscreen/klavye move-resize/Alt+Tab/panel fare tıklaması/başlatıcı-terminal-uygulama/kenara sürükleme snap/Alt+Q adımlarını screendump pikselleriyle doğrular (101 kontrol). `--usb-mouse` ile `qemu-xhci + usb-mouse` eklenir, HMP `mouse_set` ile USB HID fareye yönlendirilir.
- `scripts/build_and_vm64.sh --gui` + `scripts/gui64_usb_boot.py`: `build/charos64-usb-gui.img` üretir ve OVMF q35 + qemu-xhci + usb-storage üzerinden USB'den GUI boot'u QMP screendump ile doğrular.
- Fiziksel USB doğrulaması: kullanıcı imajı USB'ye yazıp harici USB'den boot eder; agent `sudo` olmadan yazamaz.

## 9. Riskler ve Önlemler

| Risk | Önlem |
|------|-------|
| Kullanıcı adres alanı/çoklu PT değişikliği mevcut 32-bit/64-bit testleri bozar | Eski 2MB tek-PT yolu ve `ulibtest` düzeni korunur; yeni genişletme yalnız ek PT'lerle geriye uyumlu; her adımda `make check64` + VM regresyon |
| PS/2 IRQ12 64-bit PIC/IDT'de çakışır | IRQ2 cascade + IRQ12 unmask, ayrı stub/vektör; init sırasında kesme kapalı; mevcut IRQ0/AP timer testleri korunur |
| USB HID klavye poll'u mevcut sendkey testini bozar | Mevcut test yolu ayrı kalır; poll yalnız yeni `SYS_INPUT_READ`/input init sonrası çalışır; xHCI/EHCI durum makinesi paylaşımlı ama kilitli/tek CPU |
| Compositor/istemci 4KB blob sınırını aşar | Çok sayfalı yükleyici + GUI linker düzeni; blob boyu derleme sırasında kontrol edilir |
| Paylaşımlı yüzeyler güvenlik açığı | İlk aşamada aynı uid/root kontrolü; VRAM doğrudan eşlenmez; kullanıcı VA penceresi dışına taşma denetimi; ileride sandbox/portal |
| QEMU headless testte GUI görünmez | Piksel doğrulaması çekirdek framebuffer readback + compositor flush sayacı ile yapılır; görsel doğrulama QMP screendump ile ayrıca |
| Test süresi/kararlılığı | GUI testi mevcut testlerden sonra sınırlı tick bütçesiyle çalışır; başarısızlıkta aşama numarası; eski testler etkilenmez |
| Framebuffer yok/çözünürlük farklı | `SYS_DISPLAY_INFO` gerçek modu döner; compositor boyutu dinamik; fb yoksa GUI testi SKIP |

## 10. Bilinçli İlk-Aşama Sınırları (Dokümantasyona Yazılacak)

- Protokol Wayland wire uyumlu değil; charOS'a özgü minimal mesaj seti.
- Tek ekran, tek compositor, yazılım render; GPU/DMA-BUF/DRM yok.
- Yüzey başına en fazla 1024×768×4, toplam 8 yüzey; 16 pencere.
- IPC nonblocking 64B sabit mesaj; fd geçişi, paylaşımlı bellek fd'si, çoklu sunucu yok.
- Girdi: PS/2 fare/klavye + USB HID boot klavye; USB HID fare, I2C HID, dokunmatik yok.
- İlk teslimde pencere taşıma/odak/kapatma/maximize; kenardan resize + configure akışı M3'te.
- Kullanıcı görevleri arasında tam POSIX fork/exec/thread/paylaşımlı mmap genişletmesi yok; compositor/istemci fork kullanmaz.
- Kalıcı oturum/init, güvenlik sandbox'ı, portal, pano, ses, çoklu monitör yok.
- Fiziksel doğrulama kullanıcının USB imajını yazıp boot etmesine bağlı; QEMU/OVMF doğrulaması otomatik.

## 11. Onay

Bu tasarım onaylanırsa sonraki adım `writing-plans` ile uygulama planı çıkarmak ve M1'den başlamak olacaktır.
