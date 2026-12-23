# A — Gerçek kabuk ve coreutils: wsh64 + PTY + harici ELF komutlar

## Amaç / neden

charOS'un yeni PTY ve harici süreç altyapısını günlük kullanılabilir bir terminale çevirmek. Kullanıcı `wlterm64` içinde gerçek kabuk komutları, boru hatları, yönlendirmeler, ortam değişkenleri ve arka plan işleriyle çalışabilmeli; komutlar ayrı ring3 süreçleri olarak çalışmalı ve stdio'ları PTY/pipe/dosya üzerinden doğru bağlanmalı.

Bu tur i3/görsel donanım işlerini genişletmek yerine terminalin kullanılabilirliğini hedefler.

## Mevcut durum

- `kernel/arch/x86_64/kernel64.c`: görev başına `fds[32]`, refcount'lu pipe/PTY, `/dev/ptmx` ve `/dev/pts/N`, bloklu okuma, `SIGINT/SIGTSTP/SIGSTOP/SIGCONT/SIGKILL`, `setpgid/getpgrp/setsid`, `waitpid(WNOHANG|WUNTRACED)`, `SYS_SPAWN_PTY=100` ve `SYS_SPAWN_CHILD=101`.
- `user/gui/wsh64.c`: küçük bir kabuk. `echo/printf/clock/date/cat/ls/pwd/uname/pid/sleep/ext/help/exit` komutları var; `-c` ve etkileşimli `sh>` var. Boru/yönlendirme/`&&`/`||`/`;`/değişken/glob/arka plan `&` yok.
- `user/gui/wecho64.c`, `user/gui/wcat64.c`: harici süreç stdio kanıtı. `k64_spawn_attached` şu an yalnız gömülü blob seçer; `/boot/apps/*` disk ELF'i ancak `k64_sys_gui_spawn_fn` üzerinden başlatılır.
- `user/gui/wlterm64.c`: PTY iş başlatma (`sh`/`run`), `jobs`, `fg`, `bg`, Ctrl-C/Ctrl-Z var.
- QMP testi `scripts/i3_advanced_qmp_test.py` bu temel akışı doğruluyor; tam VM 41 PASS/0 FAIL, host testleri 85/99/94, VBox 85, multi-HID 8, EHCI64 PASS durumunda.

## Kapsam

### 1) Kabuk ayrıştırıcı ve komut yürütücü (`wsh64`)

- Ayrı, host-test edilebilir `user/gui/wsh_parse.c` + `wsh_parse.h`: tokenizasyon, tek/çift tırnak, backslash kaçışı, `|`, `>`, `>>`, `<`, `;`, `&&`, `||`, `&`, `$NAME`, `$?`.
- Basit glob: `*` ve `?` mevcut VFS `readdir` üzerinden (yol segmenti başına, nokta dosyaları hariç tutulabilir). Eşleşme yoksa kalıp olduğu gibi kalsın.
- Ortam değişkenleri: `export NAME=value`, `NAME=value` ataması, `$NAME` ve `$?` genişlemesi.
- Komut zinciri: `;` sıralı, `&&` başarıya bağlı, `||` hataya bağlı kısa devre; `|` gerçek pipe ile bağlanır; `>`/`>>` dosya yazma/ekleme, `<` okuma; `&` arka plan.

### 2) Harici komutlar ve stdio bağlama

- `k64_spawn_attached` önce gömülü blob, sonra `/boot/apps/<ad>` ELF64 arar. ELF yolu mevcut `k64_spawn_gui_task_elf` kullanır ve child 0/1/2 fd'lerini bağlar.
- `SYS_SPAWN_CHILD=101` üçüncü argüman olarak opsiyonel `int fds[3]` kullanıcı işaretçisi alır. `NULL` ise mevcut stdio miras alınır; değilse child fd 0/1/2 belirtilen fd'lerden kopyalanır (pipe/PTY/dosya/dev). Böylece pipeline ve redirection gerçek fd bağlaması yapılır.
- `/boot/apps` altına ELF64 coreutils eklenir: `wecho64`, `wcat64`, `wls64`, `wsleep64`, `wps64`, `wkill64`, `wgrep64`, `wwc64`. Mevcut `wecho64`/`wcat64` korunur; diğerleri `user/gui/w*.c` ve `Makefile`/`gui64_blob.S` yerine ISO/USB FAT `/boot/apps/` paketine eklenir. `wlterm64`'ün `exec` ve `i3-msg exec` davranışı bozulmaz.
- `wsh64` her harici komutu ayrı ring3 süreç olarak başlatır; stdio fd'lerini `spawn_child_fds` ile verir. Bilinmeyen komut önce builtin/coreutils tablosuna bakar; bulunamazsa hata basar (eski `wlterm64 -c` fallback'i korunur).

### 3) PTY ve iş kontrolü tamamlama

- `posix_openpt`, `grantpt`, `unlockpt`, `ptsname` yardımcıları (`include/user64/charos64.h`, `user/lib64/ulib64.c`) ve `TIOCGPTPEER` ioctl desteği; mevcut `/dev/ptmx` + `TIOCSPTLCK` davranışıyla uyumlu.
- Termios: `ICANON`, `ECHO`, `ISIG`, `IXON`, `TOSTOP` bayrakları; Ctrl-C SIGINT, Ctrl-Z SIGTSTP, Ctrl-D EOF, Ctrl-S/Ctrl-Q XON/XOFF.
- Arka plan terminal I/O: ön plan pgrp dışındaki slave okuma `SIGTTIN`, `TOSTOP` açıkken slave yazma `SIGTTOU`; `waitpid` `WCONTINUED` desteği ve devam raporu. `waitpid` çıkış kodlarını POSIX'e yakın tut (mevcut raw `exit_code` testlerini bozmadan stop/continue status kodları ekle).
- `wsh64` jobs: `&`, `jobs`, `wait [pid|%n]`, `fg [pid|%n]`, `bg [pid|%n]`, `kill [pid|%n]`; durumlar running/stopped/done ve devam/çıkış durumları. `wlterm64`'ün mevcut `fg`/`bg` akışı bozulmaz.

## Kapsam dışı (bu tur)

- X11/XEmbed tray, XRandR/fiziksel çoklu monitör, yeni donanım sürücüleri, HiDPI/double buffer, i3 config genişletmesi.
- Tam POSIX libc/ELF dinamik linker, `/bin/sh` 32-bit eski userland, dosya sistemi journaling, tam termios bayrak seti ve tüm ioctl'ler.
- Fiziksel USB boot doğrulaması (kullanıcıya bağlıdır; agent `sudo`/fiziksel PC kullanmaz).

## Yaklaşımlar ve seçim

1. **Bu tasarım (seçildi):** mevcut PTY/süreç altyapısını kullanarak gerçek kabuk + coreutils + stdio/iş kontrolü. En yüksek günlük kullanım faydası; yeni GUI uygulaması yazmadan kullanıcıya doğrudan etki eder.
2. **Yalnız GUI uygulamaları (B):** dosya yöneticisi/metin düzenleyici eklemek. Daha görünür ama terminalin temel eksiklerini çözmez; sonraki tur.
3. **i3/görsel derinleştirme (C):** output config, i3bar/animasyon/double buffer. Mevcut i3 daha da iyileşir ama A'daki pratik eksiklik kalır; sonraki tur.

## Uygulama adımları

1. `wsh_parse` ve host testleri; ayrıştırma sonucu komut zinciri/segment/pipe/redirection/glob modeli.
2. `SYS_SPAWN_CHILD` için `fds[3]` opsiyonu + disk ELF arama ve child stdio bağlama; `TIOCGPTPEER` ve `posix_openpt` yardımcıları.
3. `wsh64` yürütücü: builtin/coreutils dispatch, gerçek pipe/redirection/`;`/`&&`/`||`/`&`, env/glob, `jobs`/`wait`/`fg`/`bg`/`kill`.
4. PTY/termios ve SIGTTIN/SIGTTOU/WCONTINUED; `wlterm64` uyumluluğu.
5. Coreutils ELF64'lerin `/boot/apps` paketine eklenmesi ve `exec` akışları.
6. QMP/host/VM testleri ve Türkçe dokümanlar.

## Doğrulama

- Yeni host testi `tests/host/test_wshparse.c`: tırnak/kaçış, tokenlar, `|`/`>`/`>>`/`<`/`;`/`&&`/`||`/`&`, `$NAME`/`$?`, glob, hata yolları.
- Yeni/genişletilmiş `scripts/i3_advanced_qmp_test.py`:
  - `echo a | cat`, `echo x > /tmp/out` + `cat /tmp/out`, `>>` append, `<` okuma.
  - `false || echo fallback`, `true && echo ok`, `;` sıralama.
  - `$FOO`/`$?`, `export FOO=bar`, glob (`/etc/*.conf` veya `/boot/i3*`).
  - `/boot/apps/wls64`, `wcat64`, `wecho64` harici ELF çalıştırma; `wls64 /` ve `wcat64 /etc/motd` çıktıları.
  - Arka plan `sleep ... &`, `jobs`, `fg`, `bg`, `wait`, `kill`, Ctrl-C/Ctrl-Z ve `SIGTTIN/SIGTTOU` kanıtı (seri log).
  - `TIOCGPTPEER`/`posix_openpt` için küçük bir `wptytest64` yardımcısı (başarı durumunu PTY/seri üzerinden raporlar).
- Regresyon: `make check`, `make check64`, `make test-i3core` (85), `test-i3config` (99), `test-wlcomp64` (94), yeni parse testi, tam 64-bit OVMF VM 41 PASS/0 FAIL, VirtualBox 85, QMP 34, özel config 17, ileri QMP (genişletilmiş), multi-HID 8, EHCI64 PASS, USB GUI boot PASS. `K64_NSYS` artışı varsa beklenen tablo değeri güncellenir.
- Değişiklikler çalışma ağacında kalır; commit edilmez. Dokümanlar Türkçe kalır ve kalan gerçek sınırlar dürüstçe yazılır.

## Netleştirilen tasarım kararları (inceleme sonrası)

### 1) İş kontrolünün sahibi

`wsh64` interaktif kabuk oturumunun sahibi ve iş kontrolcüsüdür; `wlterm64` yalnız terminal önyüzüdür. `wlterm64` PTY açıp en dış `wsh64` sürecini başlatır, master fd'den okuyup ekrana basar, kullanıcı girdisini master'a yazar ve en dış `wsh64` çıktığında onu `waitpid` ile toplar. Alt işlerin `waitpid`, foreground-pgrp, SIGINT/SIGTSTP/SIGCONT, `jobs`, `fg`, `bg`, `wait`, `kill` ve devam/çıkış durumları `wsh64` tarafından yönetilir; `wlterm64` bunları ayrıca yönetmez.

`wlterm64`'ün mevcut `jobs` listesi yalnız GUI uygulamaları için kalır. PTY oturumunda `fg`/`bg`/`jobs` sözleri aktif `wsh64`'e komut olarak iletilir; ikinci bağımsız bir iş kontrolcüsü yoktur.

### 2) Ortam değişkenlerinin kapsamı

Bu turda `export NAME=value` ve `$NAME` yalnız `wsh64` içinde genişletilir. Harici ELF çocuklara ayrı bir ortam bloğu aktarılmaz; çocuğun `getenv` okuması gerekmez. Böylece kernel/libc env-transferi gerekmez, ama `export FOO=bar; echo $FOO` ve `export FOO=bar; /boot/apps/wecho64 $FOO` doğru çalışır. Sonraki turda isterseniz env bloğu ve child-side getenv eklenebilir.

### 3) Builtin'lerin pipeline/redirection davranışı

- Basit (pipe/redirection içermeyen) komutlarda builtin'ler mevcut `wsh64` sürecinde çalışır.
- Pipe veya redirection olan durumda **durumsuz** builtin'ler (`echo`, `printf`, `clock`, `pwd`, `uname`, `pid`, `help`, `cat`, `ls` gibi) gerekirse ayrı bir `wsh64 -c <komut>` alt sürecinde çalışır; çıktısı pipe/dosyaya gider. Böylece `echo x | cat` ve `jobs > file` doğru çalışır.
- Durum değiştiren builtin'ler (`export`, `cd` benzeri state komutları, `fg`, `bg`, `wait`, `kill`) yalnız mevcut shell'de, pipe/redirection olmadan çalışır; bunların pipe/redirection ile kullanımı hatadır (`export X=y | cat` kabul edilmez). Bu kural hem doğruluğu hem de küçük bir yürütücüyü korur.

### 4) Desteklenen başlatma biçimleri ve nested shell

- `wlterm64` içinden `sh` veya `run`: interaktif `wsh64` PTY oturumu. `wlterm64` sadece önyüz.
- `sh <cmd>` / `run <cmd>`: `wsh64 -c <cmd>`; `wsh64` alt süreçlerinin sahibi ve toplayıcısı, `wlterm64` ise yalnız en dış `wsh64`'ü toplar.
- `wlterm64 -c "<komut>"`: eski, küçük GUI kabuğu fallback'i olarak kalır. O içinden `sh`/`run` seçilirse tam `wsh64` PTY oturumu devralır.
- Nested `wsh64` desteklenir: her shell kendi alt işlerinden sorumludur, controlling-terminal foreground pgrp aktif shell/işe verilir. `waitpid` yalnız doğrudan ebeveyn tarafından yapılır (`wlterm64` en dış `wsh64`, `wsh64` kendi çocukları, harici çocuklar kendi alt işleri varsa onlar).

Bu dört karar da benim (ajan) tasarım çağrılarımdır; amaç iki bağımsız iş kontrolcüsü yarışmasını önlemek ve env-transferi gibi gereksiz kernel/libc işlerini bu turdan çıkarmaktır.

## Kalan bilinçli sınırlar

- `gui64.ld` yerleşimli statik ELF64 zorunluluğu; dinamik ELF/relocation/paylaşımlı kütüphane yok.
- Glob basit segment/VFS readdir düzeyinde; `**`, karakter sınıfı, tilde, subshell/command substitution yok.
- PTY/pipe yazma kısa yazma olabilir; tüm termios bayrakları ve `/bin` ekosistemi yok.
- `/boot/apps` paketi sınırlı; büyük coreutils paketi değil, küçük freestanding yardımcılar.
- Fiziksel USB doğrulaması kullanıcıya bağlıdır; VirtualBox headless fare yok (fare testleri QMP ile).
