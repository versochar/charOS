# Kabuk genişletmeleri, `/bin` iskeleti, kalıcı `/tmp` ve tam POSIX termios/line discipline

## Amaç

charOS masaüstü ve terminalini bir sonraki seviyeye taşımak: `wsh64`'a POSIX kabuk kompozisyonlarını eklemek, `/tmp`'yi mümkün olduğunda kalıcı yapmak, standart `/bin` görünümü ve temel araç setini kurmak ve PTY'yi `termios(3)`/line discipline davranışının tamamına yakın hale getirmek.

Bu tur yalnız paket **1** (kabuk + `/bin` iskeleti + kalıcı `/tmp`) ve paket **2** (tam POSIX termios/line discipline) kapsamındadır. Dinamik ELF/libc, gerçek X11 ve port edilmiş dash/toybox paket 3–4'e aittir.

## Hedefler / hedef olmayanlar

Hedefler:
- `$(...)` komut ikamesi (iç içe ve çift tırnak içinde dahil), `( ... )` subshell, `**` özyinelemeli glob.
- `/bin/<ad>` sanal yol erosu ve `PATH` araması; mevcut `/boot/apps` araçlarına ek olarak standart isimlerle (`/bin/ls`, `/bin/cat`, `/bin/sh`, ...) çalışma.
- charOS FS bağlıyken `/tmp` içeriğinin yeniden başlatmada korunması; FS yoksa RAM-only fallback.
- `termios` bayraklarının ve özel karakterlerin tam yelpazesi; canonical line editing, echo kuralları, output processing, IXON/IXANY/IXOFF, sinyaller, noncanonical VMIN/VTIME, `TCSETSW/TCSETSF/TCFLSH` ve lib64 sarmalayıcıları.

Hedef olmayanlar:
- Gerçek Linux/glibc ABI uyumu, dinamik ELF, `dlopen`, dash/bash/toybox portu.
- Gerçek X11 protokolü veya Xlib/XCB.
- Kalıcı `/tmp` için yeni disk bölümü/FS formatı; mevcut charOS FS dışına ham yazma.
- Ağ/NVMe/USB sürücülerinde değişiklik.

## Kısıtlar ve mevcut durum

- Kullanıcı değişikliklerin commit edilmemesini istiyor; mevcut 147+ commit edilmemiş dosya korunarak aynı ağaçta çalışılacak.
- Türkçe doküman ve dürüst sınır belgeleme kuralı sürüyor.
- `wsh_parse` şu an düz model: 8 pipeline × 8 aşama × 16 kelime; sabit 95KB program mmap ile ayrılıyor. Komut ikamesi/subshell için model genişletilecek.
- `k64_fs` charOS ATA FS: 64 giriş, 4KB/dosya, `/tmp` sanal tmpfs'i RAM'de 8×4KB. `/boot/apps` bundle TLV 256KB.
- PTY şu an `echo/canon/isig/ixon/tostop` alt kümesi tutuyor; `termios_min` 64B, `TCGETS/TCSETS` yalnız 16B alan okuyor/yazıyor.
- Kullanıcı alanı freestanding; lib64 `u_` önekli sarmalayıcılar.

## Yaklaşımlar ve seçim

### 1) Kabuk sözdizimi: genişletilmiş düz model (seçildi)
Mevcut sabit modeli koruyup:
- `struct wsh_word` içindeki metne 0x01+indeks komut ikamesi işaretçisi koymak; komut metinlerini `wsh_program` içindeki sabit havuza yazmak.
- `struct wsh_stage`'a `is_subshell` ve sabit `subshell_cmd[240]` eklemek; parser `(` gördüğünde dengeli `)` taraması yapıp iç metni saklar, execution sırasında child shell bunu yeniden parse eder.
Alternatif tam AST daha temiz olurdu ama mevcut mmap modelini ve tüm çağrıları yeniden yazmayı gerektirir; bu tur için sabit limitli hibrit model yeterli ve test edilebilir.

### 2) `/bin` görünümü: VFS sanal alias (seçildi)
`/bin`, bundle'daki `/boot/apps` ELF'lerine sanal alias olur; ikinci kopya disk alanı harcanmaz. Kernel `k64_i3_bundle_get` ve yeni bir ad eşleme tablosu `/bin/ls → apps/wls64` gibi çevirir; VFS `stat/open/readdir` ve `spawn_attached` aynı eşlemeyi kullanır. `wbox64` çok çağrılı yardımcı, yeni küçük applet'leri tek ELF'te toplar.
Alternatif `/boot/bin` dizinini ayrıca paketlemek 256KB sınırını zorlar ve mevcut `/boot/apps` testlerini ikiye ayırır.

### 3) Kalıcı `/tmp`: charOS FS üzerinde `/tmp` yansıması (seçildi)
FS bağlıysa tmpfs dosyaları `/tmp/<ad>` olarak `k64_fs_write/unlink` ile aynalanır; boot'ta `k64_fs_list("/tmp")` ile RAM tmpfs'e geri yüklenir. FS yoksa bugünkü RAM-only davranış sürer. Diske ham sabit LBA yazmak seçilmedi: GPT/başka içerik bozma riski taşır.

### 4) Termios: 64B genişletilmiş yapı + gerçek line discipline (seçildi)
`struct termios_min` 64B kalır; ilk 16B aynı kalır, kalan alana `c_line`, `c_cc[19]` ve reserve eklenir. Kernel `k64_pty` içinde tam termios bayrakları ve satır tamponu durumu tutulur. Canonical modda okunabilir bayt sayısı (`in_ready`) ayrı izlenir; noncanonical VMIN/VTIME zamanlayıcı destekli beklemeyle uygulanır.

## Ayrıntılı tasarım

### A. Kabuk (`wsh_parse`, `wsh64`)

**Parser modeli:**
- `wsh_program` sonuna `char subst_pool[16][128]; int subst_count;` eklenir.
- `wsh_stage` sonuna `unsigned char is_subshell; char subshell_cmd[240];` eklenir.
- Kelime içinde `$(` (tek tırnak dışında, kaçışsız) dengeli parantez/quote/kaçış taranarak komut metni havuza alınır, kelime metnine `0x01, indeks` işaretçisi yazılır. İç içe `$()` ve `$( )` içindeki `( )` doğru eşlenir; limit aşımı parse hatasıdır.
- Aşama başında `(` görülürse eşleşen `)` dahil taranır; `subshell_cmd`e yazılır, `is_subshell=1` yapılır; ardından redirection/operator akışı normal devam eder. `(a; b) | c`, `$(...)`, `echo "$(date)"`, `echo $(echo x)` desteklenir.
- Tek tırnak içi `$()` literal kalır; `\$\(` kaçışlı literal kalır.
- `**` mevcut glob maskesinde iki `*` olarak işaretlenir; parser değişikliği gerekmez.

**Yürütücü:**
- Komut ikamesi genişletme sırasında `u_fork` + pipe ile çalışır: child stdout pipe'a bağlanır, `run_line` ile iç komut parse/yürütülür; parent çıktıyı okur, sonundaki `\n`'leri kırpar, en fazla 128B saklar, fazlasını boşaltır. Parent'ın `$?`'si değişmez. İç içe ikame child içinde aynı mekanizmayla çalışır.
- Subshell aşaması `fork` edilmiş alt kabukta yürütülür; child kendi parser buffer'ında iç metni parse eder ve `run_line` çağırır; redirection ve pipeline stdio'su child'a uygulanır, child çıkışı parent'a durum olarak döner. Mevcut pgrp/barrier/job-control mekanizmasıyla etkileşimli ön plan ve arka plan davranışı korunur.
- Durumsuz builtin/builtin-dışı ayrımı korunur; `($(...))` gibi durum değiştiren komutlar subshell içinde kendi kopyasında çalışır.
- `**` glob: `glob_expand` segment tabanlı özyinelemeli yürüyüş yapar; tam `**` segmenti sıfır veya daha fazla dizin seviyesi eşler, gizli dosyalar (`.` ile başlayan) açıkça desen `.` ile başlamadıkça atlanır, derinlik 8 ve sonuç 32 ile sınırlanır, sembolik bağlantı yoktur.
- `$(...)`/`( )` başına `$?`, `$NAME` ve glob içeren komut metinleri child'da normal parse edilir.

**`/bin` iskeleti:**
- Kernel `k64_bin_map_name(ad, app)` sabit tablosu: `sh→wsh64`, `ls→wls64`, `cat→wcat64`, `echo→wecho64`, `sleep→wsleep64`, `ps→wps64`, `kill→wkill64`, `grep→wgrep64`, `wc→wwc64`, `wbox64→wbox64`; yeni applet'ler `mkdir/rmdir/rm/touch/head/tail/cp/mv/find/pwd/uname/basename/dirname/true/false` → `wbox64`.
- `k64_i3_bundle_get("/bin/<ad>")` adı `apps/<app>`e çevirir; `/bin` listeleme ve `stat` erişimi aynı tabloyu kullanır. `/boot/apps` yolları geriye uyumlu kalır.
- `k64_spawn_attached` önce gömülü blob, sonra `/bin` alias haritasıyla `/boot/apps/<app>` arar; `exec`/`wsh64` harici çağrıları `/bin/ls` gibi yollarla çalışır.
- `wsh64` başlangıçta `PATH=/bin` ortamını tanımlar; eğik çizgisiz komutlar `/bin/<ad>` üzerinden aranır (builtin'ler önceliklidir), bulunamazsa mevcut davranışla hata basılır.
- `user/gui/wbox64.c` çok çağrılı freestanding yardımcı: ilk argümandan applet adı (veya `wbox64` çağrıldıysa ikinci argüman) seçer; `mkdir/rmdir/rm/touch/head/tail/cp/mv/find/pwd/uname/basename/dirname/true/false` temel uygulamalarını `u_*` syscall'larıyla yapar. FS dışı `/tmp` dosya işlemleri `u_open/u_fs_unlink` yoluyla mümkün olduğu kadar desteklenir; desteklenmeyen yollar dürüst hata verir.

### B. Kalıcı `/tmp` (kernel VFS)

- `k64_tmp_write_at/create/truncate/unlink` işlemlerinden sonra `k64_tmpfs_mirror(path)` çağrılır; `k64_fs_mounted` ve `k64_blk_sectors()` varsa `/tmp` dizini yoksa `k64_fs_mkdir("/tmp")` ile oluşturulur, dosya `k64_fs_write("/tmp/<ad>", veri, len)` ile yazılır; unlink `k64_fs_unlink`.
- Boot'ta FS init/mount sonrasında `k64_tmpfs_load_fs()`: `/tmp` listelenir, en fazla 8 dosya 4KB'a kadar RAM tmpfs'e yüklenir; dizin yoksa oluşturulmaz (ilk yazmada oluşur).
- FS yoksa veya yazma başarısızsa RAM tmpfs çalışmaya devam eder; kernel seri logunda `[K64] tmpfs persistent backing ...` durumu raporlanır. Kalıcı backing yalnız charOS FS içinde kalır, ham LBA'ya dokunulmaz.
- `/tmp` hâlâ 8×4KB ve düz dosya; alt dizin yok. FS yeniden başlatmada `k64_fs_init/mount_existing` ile bağlanır.

### C. Tam POSIX termios / line discipline

**ABI ve userlib:**
- `include/user64/charos64.h` içinde `struct termios_min` 64B:
  `u32 iflag, oflag, cflag, lflag; u8 c_line; u8 c_cc[19]; u8 rsvd[28];`
  İlk 16B mevcut kullanıcılarla uyumlu; `rsvd` kullanan kod yok.
- Tüm POSIX `termios` bayrak sabitleri (`IGNBRK/BRKINT/.../IUTF8`, `OPOST/.../OFDEL`, `CSIZE/CS5..CS8/CSTOPB/CREAD/PARENB/PARODD/HUPCL/CLOCAL`, `ISIG/ICANON/XCASE/ECHO/ECHOE/ECHOK/ECHONL/NOFLSH/TOSTOP/ECHOCTL/ECHOPRT/ECHOKE/FLUSHO/PENDIN/IEXTEN`), `NCCS`, `VINTR..VEOL2`, `TCSANOW/TCSADRAIN/TCSAFLUSH`, `TCSETSW/TCSETSF/TCFLSH/TCIFLUSH/TCOFLUSH/TCIOFLUSH`.
- `u_tcgetattr`, `u_tcsetattr`, `u_tcflush`, `u_cfgetispeed` benzeri ince sarmalayıcılar `ulib64.c` + header.

**Kernel `k64_pty` durumu:**
- `u32 iflag, oflag, cflag, lflag; u8 c_line; u8 c_cc[19];` + `u32 in_ready;` + canonical line buffer/editing durumu (ring `in_buf`/`in_count` üzerinde), `u8 flow_stopped; u8 eof_pending;`.
- `posix_openpt`/`/dev/ptmx` sıfırlama varsayılanları POSIX benzeri: `iflag=ICRNL|IXON`, `oflag=OPOST|ONLCR`, `cflag=CREAD|CS8`, `lflag=ISIG|ICANON|ECHO|ECHOE|ECHOK|ECHOCTL|IEXTEN`, control char varsayılanları.
- `TCGETS` / `TCSETS` / `TCSETSW` / `TCSETSF` 64B kopyalar; `TCSETSF` giriş/çıkış tamponlarını boşaltır; `TCFLSH` `TCIFLUSH/TCOFLUSH/TCIOFLUSH` uygular.
- **Input processing:** `IGNBRK`, `BRKINT` (break yok/şimdilik 0 byte olarak ele alınır), `ISTRIP`, `INLCR`, `IGNCR`, `ICRNL`; `IXON` XON/XOFF, `IXANY`, `IXOFF` (output akışında input durdurmaya sınırlı); `ISTRIP`.
- **Line discipline (canonical):** `VERASE` son karakteri siler (ECHOE ile `\b \b`), `VKILL` satırı siler (ECHOK/ECHOCTL), `VWERASE` son kelimeyi siler (`IEXTEN`), `VLNEXT` sonraki karakteri literal yapar (`IEXTEN`), `VREPRINT` satırı yeniden basar (`IEXTEN`), `VEOF` mevcut satırı okunabilir yapar ve sonraki okumada EOF döndürür, `VEOL`/`VEOL2` satır sonlandırır, `VINTR` `SIGINT`, `VQUIT` `SIGQUIT`, `VSUSP` `SIGTSTP` (`ISIG`), `VSTART`/`VSTOP` XON/XOFF; `NOFLSH` sinyalde giriş/çıkış tamponlarını korur.
- **Echo:** `ECHO`, `ECHOE`, `ECHOK`, `ECHONL`, `ECHOCTL` (`^X` gösterimi), `ECHOPRT`, `ECHOKE`, `TOSTOP`; yankı çıkışı `OPOST` işlemine tabidir. `PENDIN`/`FLUSHO` yeniden basma/toplama davranışı.
- **Output processing:** `OPOST` ile `ONLCR` (`\n`→`\r\n`), `OCRNL`, `ONOCR`, `ONLRET`, `OLCUC`, `OFILL/OFDEL` temel davranışı; çıkış tamponu doluysa bloklu yazma için reader/writer wake mekanizması (mevcut `wait_fd` benzeri). `IXOFF`: slave giriş halkası yüksek eşiği (1536B) geçince master'a `VSTOP`, düşük eşiğe (512B) inince `VSTART` gönderilir; gönderim durumu `ixoff_sent` ile izlenir. Master yazımı halka dolunca bloklanır/`O_NONBLOCK`ta kısa döner; ek olarak satır disiplini master'ı ayrıca kapılamaz.
- **Canonical görünürlük:** canonical modda `in_ready` yalnız satır sonlandığında/EOF/VEOL ile artar; okuma `in_ready` kadar döner; noncanonical modda `in_count` anında okunabilir. `VEOF` POSIX gibi davranır: bekleyen satır verisi varsa satır okunur ve sonraki okuma bloklar; bekleyen veri yoksa okuma 0 (EOF) döner. `VMIN/VTIME`: blocking okumada `VMIN` bayta ulaşana kadar veya `VTIME` ondalık saniye zaman aşımına kadar beklenir; `O_NONBLOCK` anında `-11`/mevcut bayt.
- **Sinyal/kuyruk:** `ISIG` kapalıysa kontrol karakterleri veri olarak akar; `SIGQUIT/SIGTSTP/SIGINT` mevcut `k64_signal_one/pgrp` ile ilgili ön plan pgrp'ye gider. `poll/select` `in_ready`/`out_count` durumunu raporlar.
- **Bloklu yazma:** blocking PTY yazımı tüm `N` bayt kuyruğa girene kadar döngüde bekler; sinyalle kesilirse `-EINTR` döner. `O_NONBLOCK` yazımı sığan kadarını döndürür, hiç sığmazsa `-11` verir. Master yazımı slave giriş halkası dolduğunda bekler; slave okuması master yazarını uyandırır. Mevcut çağrıların kısa yazma döngüleri korunur.
- **Süreklilik:** mevcut `wlterm64`, `i3comp64` status süreci, `wptytest64`, `wjobtest64` çağrıları yeni 64B yapıyla uyumlu kalır; `wlterm64` `OPOST|ONLCR` ve `ISIG` ayarlarını kullanır.

## Test planı

- Host parser: `$(...)`, iç içe `$()`, tırnak/kaçış, subshell `(a; b) | c`, sözdizimi hataları, `**` işaretleri ve sınır aşımı.
- Yeni/Genişletilmiş QMP:
  - `echo $(echo x)`, `$(...)` içinde pipe/`$?`, quoted substitution, subshell `(cd /; pwd)`, `(echo a; echo b) | cat`, subshell redirection/status.
  - `**` glob ile iç içe `/tmp`/VFS dosyaları (test için gerekirse tmpfs alt dizin veya charOS FS dizin ağacı), gizli dosya ve derinlik sınırı.
  - `/bin` listeleme, `/bin/sh -c`, `/bin/ls /`, `/bin/cat /etc/motd`, `/bin/wbox64 mkdir/touch/cp/mv/head/tail/find`, PATH araması.
  - Kalıcı `/tmp`: diskli boot'ta `/tmp/keep` yazıp yeniden başlatarak okuma; FS yoksa RAM fallback. Kernel tmpfs mirror/load self-testi.
  - Termios: host/kernel self-test + QMP: canonical editing (erase/kill/werase), ECHOCTL, OPOST/ONLCR/OCRNL, ISIG/QUIT, IXON/IXANY/IXOFF, INLCR/IGNCR/ICRNL/ISTRIP, VMIN/VTIME noncanonical, TCSETS/TCSETSW/TCSETSF/TCFLSH, poll/select, bloklu yazma.
- Regresyon: `make check`, `make check64`, `test-i3core` 85, `test-i3config` 99, `test-wlcomp64` 94, `test-wshparse` + yeni testler, tam OVMF VM 42+ PASS, VirtualBox 85, QMP 34/config 17/advanced 25+, multi-HID 8, EHCI64, USB GUI boot.

## Builder-check sonrası netleştirilen çağrılar

- **Bloklu PTY yazımı:** blocking yazım tüm tamponu kuyruğa alana kadar bekler; sinyalde `-EINTR`; `O_NONBLOCK` kısa yazar veya `-11`. Master yazımı slave giriş halkası dolunca bekler; slave okuması uyandırır.
- **`$(...)` alan bölme:** Bu turda tırnaksız komut ikamesi de değişken genişletmesi gibi tek kelimeye literal eklenir; field splitting ve ikame çıktısından glob üretimi yoktur. Gerçek POSIX field splitting paket 3'teki gerçek kabuk/libc işine bırakılır.
- **IXOFF:** high-water 1536B'de `VSTOP`, low-water 512B'de `VSTART` master çıkışına yazılır; `ixoff_sent` durumu ile tekrar gönderim engellenir. Master yazımı halka dolunca bloklanır/kısa döner; ek kapı yok.
- **VEOF:** bekleyen satır varsa satır teslim edilir, sonraki okuma bloklar; bekleyen satır yoksa okuma 0 (EOF) döner.

## Kalan bilinçli sınırlar

- `/bin` sanal alias'tır; yeni `wbox64` applet'leri tam POSIX coreutils değildir. Gerçek dash/toybox/coreutils portu paket 3 (dinamik ELF/libc) sonrasıdır.
- Kalıcı `/tmp` yalnız charOS FS bağlıyken çalışır; FS yoksa RAM-only. `/tmp` 8×4KB düz dosya sınırı korunur.
- Komut ikamesi çıktısı 128B ile sınırlıdır; tırnaksız `$(...)` ve `$NAME` sonuçları tek kelimeye literal eklenir, POSIX field splitting yapılmaz ve ikame çıktısındaki `*`/`?` glob tetiklemez; glob yalnız kaynakta parser'ın işaretlediği tırnaksız `*`/`?` için çalışır. Backtick `` `...` `` bu turda desteklenmez (yalnız `$(...)`).
- `**` derinliği 8, sonuç 32, gizli dosya kuralı basitleştirilmiştir; sembolik bağlantı yoktur.
- Termios'ta break/parity/fiziksel modem hatları (`PARMRK`, `INPCK`, `HUPCL` etkileri, baud hızı donanımı) gerçek UART olmadığı için sembolik/PTY düzeyinde kalır; tam POSIX `tcsetattr` drain süresi ve tüm ioctl ailesi kapsam dışıdır.
- Fiziksel USB boot kullanıcı doğrulamasına bağlıdır.
