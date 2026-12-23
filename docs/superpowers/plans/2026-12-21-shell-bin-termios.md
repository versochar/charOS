# Kabuk Genişletmeleri, `/bin`, Kalıcı `/tmp` ve Tam Termios Uygulama Planı

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `wsh64`'a `$(...)`, subshell ve `**` glob; `/bin` sanal ekosistemi ve `wbox64` applet'leri; charOS FS üzerinde kalıcı `/tmp`; PTY'de tam POSIX termios/line discipline eklemek.

**Architecture:** Kabuk modeli sabit boyutlu kalır: `wsh_program` içine komut ikamesi metin havuzu, `wsh_stage` içine subshell komutu eklenir; yürütme fork+pipe ile yapılır. `/bin`, kernel VFS'te `/boot/apps` ELF'lerine sanal alias olur; yeni applet'ler tek çok çağrılı `wbox64` ELF'inde toplanır. `/tmp` RAM tmpfs olarak kalır, charOS FS bağlıyken `/tmp/<ad>` dosyalarına yansıtılır ve boot'ta geri yüklenir. Termios ABI 64B'lik `termios_min` içinde genişletilir; line discipline kernel `k64_pty` içinde uygulanır.

**Tech Stack:** Freestanding C (x86_64), charOS syscall ABI, UEFI loader TLV bundle, charOS ATA FS, Python QMP testleri, host C testleri.

**Spec:** `docs/superpowers/specs/2026-12-21-shell-bin-termios-design.md`

## Global Constraints

- Kullanıcı talimatı: **commit yok**. Tüm değişiklikler çalışma ağacında commit edilmeden kalır; her görev sonunda commit adımı yerine "Commit yok" adımı vardır.
- Dokümanlar ve test çıktıları Türkçe kalır; gerçek sınırlar dürüstçe belgelenir.
- Mevcut 147+ commit edilmemiş dosya korunur; ilgisiz dosyalar değiştirilmez.
- `wsh64` etkileşimli oturumun tek iş kontrolcüsü kalır; `wlterm64` yalnız PTY önyüzüdür.
- Env değişkenleri yalnız `wsh64` içinde genişletilir; çocuklara env bloğu aktarılmaz.
- Durum değiştiren builtin'ler (`export`, `cd`, `fg`, `bg`, `wait`, `kill`, `exit`) boru/yönlendirme ile reddedilmeye devam eder.
- Sabit sınırlar: `WSH_SUBST_MAX 16`, `WSH_SUBST_LEN 128`, `WSH_SUBSHELL_LEN 240`, `**` derinlik 8 / sonuç 32, komut ikamesi çıktısı 128B, `/tmp` 8×4KB, `/boot` TLV 256KB.
- Termios ABI: `struct termios_min` 64B; ilk 16B eski kullanıcılarla uyumlu; `NCCS 19`; Linux octal bayrak değerleri kullanılır.
- `$(...)` ve `$NAME` sonucu tek kelimeye literal eklenir; field splitting ve ikame çıktısından glob üretimi yoktur.
- Blocking PTY yazımı tüm tamponu kuyruğa alana kadar bekler; sinyalde `-EINTR` (`-4`); `O_NONBLOCK` kısa yazar veya `-11`.
- `IXOFF` eşikleri: yüksek 1536B'de `VSTOP` (19), düşük 512B'de `VSTART` (17).
- `VEOF`: bekleyen satır varsa satır teslim edilir, sonraki okuma bloklar; bekleyen satır yoksa okuma `0` döner.
- Test komutları repo kökünde çalıştırılır. QMP testinden önce `make build/charos64-gui.iso`; tam VM testinden önce `make build/charos64-uefi.iso`.
- QROOT ortamı: `export QROOT=/home/mitsune/lfs-distro/build/iso-tools/root; export PATH=$QROOT/usr/bin:$PATH; export LD_LIBRARY_PATH=$QROOT/usr/lib/x86_64-linux-gnu:$QROOT/lib/x86_64-linux-gnu`.

## Review Focus

- **Tırnak/kaçış içinde `$(`:** `echo '$(x)'`, `echo \$\(x\)`, `echo "$(echo "a b")"` literal kalmalı veya doğru dengelenmeli; yanlış tarama komutu böler.
- **`$(...)` çıktısında `*`/boşluk:** `echo $(printf 'a b')` tek kelime `a b` olmalı, glob tetiklememeli; yanlış genişletme dosya adlarına ayrışır.
- **Subshell içinde `cd`/`export`:** `(cd /; pwd)` üst kabuğun cwd'sini değiştirmemeli; yanlış fork üst durumu bozar.
- **`/bin` alias ile gerçek dosya çakışması:** `/bin/ls` her zaman `wls64` çalıştırmalı, FS'te aynı adlı dosya gölgelememeli — kernel `k64_bin_alias_test` (Task 5) ve `/bin/sh -c` QMP testi.
- **PTY'ye canonical olmayan baytlar:** `ICANON` kapalıyken `\x03` veri olmalı (`ISIG` kapalıysa); yanlış işleme sinyal üretip süreci öldürür.
- **`/tmp` kalıcılığı FS yokken:** Disk yoksa yazma başarısız olmamalı, RAM tmpfs çalışmaya devam etmeli.
- **`OPOST|ONLCR` ve mevcut `wlterm64`:** Yeni varsayılan çıktı `\r\n` üretir; `wlterm64` bunu tek satır sonu saymalı, çift satır atlamamalı.
- **Kısmi PTY yazımı:** Blocking yazımda kısa dönüş olmamalı; `wsh64`/coreutils döngüleri yine de kısa yazıma dayanıklı kalmalı.

---

### Task 1: Parser — komut ikamesi havuzu ve subshell

**Files:**
- Modify: `user/gui/wsh_parse.h`
- Modify: `user/gui/wsh_parse.c`
- Test: `tests/host/test_wshparse.c`

**Interfaces:**
- Produces: `#define WSH_SUBST_MAX 16`, `#define WSH_SUBST_LEN 128`, `#define WSH_SUBSHELL_LEN 240`
- Produces: `struct wsh_program { ...; char subst_pool[WSH_SUBST_MAX][WSH_SUBST_LEN]; int subst_count; }`
- Produces: `struct wsh_stage { ...; unsigned char is_subshell; char subshell_cmd[WSH_SUBSHELL_LEN]; }`
- Produces: kelime metninde komut ikamesi işareti: `0x01` baytı + havuz indeksi baytı; `expand_mask`/`glob_mask` bu iki konumda 0.

- [ ] **Step 1: Host testlerini yaz (kırmızı)**

`tests/host/test_wshparse.c` sonuna şu kontrolleri ekle:

```c
/* komut ikamesi */
CHECK(parse_ok("echo $(echo x)", &p), "komut ikamesi parse");
CHECK(p.pipelines[0].stages[0].nwords == 2 &&
      p.subst_count == 1 && strcmp(p.subst_pool[0], "echo x") == 0,
      "komut ikamesi havuzu");
CHECK((unsigned char)p.pipelines[0].stages[0].words[1].text[0] == 0x01 &&
      (unsigned char)p.pipelines[0].stages[0].words[1].text[1] == 0,
      "komut ikamesi isareti");
CHECK(parse_ok("echo \"$(echo $(date))\"", &p), "ic ice komut ikamesi parse");
CHECK(p.subst_count == 1 && strcmp(p.subst_pool[0], "echo $(date)") == 0,
      "ic ice ikame havuzda ham kalir");
CHECK(parse_ok("echo '$(x)' \\$(y)", &p), "tirnakli/kacisli ikame literal");
CHECK(strcmp(p.pipelines[0].stages[0].words[1].text, "$(x)") == 0 &&
      strcmp(p.pipelines[0].stages[0].words[2].text, "$(y)") == 0,
      "literal ikame metni");
CHECK(parse_fail("echo $(echo"), "kapanmamis komut ikamesi hata");
/* subshell */
CHECK(parse_ok("(a; b) | c", &p), "subshell + boru parse");
CHECK(p.pipelines[0].nstages == 2 && p.pipelines[0].stages[0].is_subshell == 1 &&
      strcmp(p.pipelines[0].stages[0].subshell_cmd, "a; b") == 0 &&
      p.pipelines[0].stages[1].nwords == 1,
      "subshell komutu ve sonraki asama");
CHECK(parse_ok("(cd /; pwd) > /tmp/x", &p), "subshell yonlendirme parse");
CHECK(p.pipelines[0].stages[0].is_subshell == 1 &&
      p.pipelines[0].stages[0].has_out &&
      strcmp(p.pipelines[0].stages[0].out_path.text, "/tmp/x") == 0,
      "subshell cikis yonlendirmesi");
CHECK(parse_fail("(a; b"), "kapanmamis subshell hata");
CHECK(parse_fail("()"), "bos subshell hata");
/* ** */
CHECK(parse_ok("echo a/**/b", &p), "cift yildiz parse");
{
    struct wsh_word *w = &p.pipelines[0].stages[0].words[1];
    CHECK(w->glob_mask == 0x3ULL, "cift yildiz iki glob biti");
}
```

Ayrıca sınır testleri ekle: tek kelimede 17 kez `$(x)` (`echo $(x)$(x)...` 17 tekrar) `parse_fail`; 128 bayttan uzun tek ikame (`echo $(` + 126 `a` + `)`) `parse_fail`.

- [ ] **Step 2: Testleri çalıştır, kırmızıyı doğrula**

Run: `make test-wshparse`
Expected: FAIL — `p.subst_count`/`is_subshell` alanları yok veya değerler yanlış.

- [ ] **Step 3: `wsh_parse.h` modelini genişlet**

Sabitleri ve alanları yukarıdaki Interfaces bloğundaki gibi ekle. `WSH_WORD_MAX 64` değişmez.

- [ ] **Step 4: Parser'ı uygula**

`wsh_parse.c` içinde:
- `flush_word` kelime metnini kopyalarken `subst` işaret baytlarını da kopyalar (metin zaten `0x01,idx` içerir).
- `parse_subst(const char *line, int n, int start, char *out, int cap)`: `start` `$(` konumudur; `'` içinde hiçbir şey, `"` içinde `\` kaçışı ve iç içe `"` sayılarak dengeli `)` bulunur. İç metin boşsa veya `cap-1` aşılırsa hata. Dönüş: kapanış `)` sonrası indeks; hata `-1`.
- `dollar_expands` yanında `$(` algısı: `quote==0` veya `quote==2`, `line[i]=='$' && line[i+1]=='('`; `subst_count >= WSH_SUBST_MAX` ise `WSH_ERR_OVERFLOW`. Metni `out->subst_pool[idx]`e yaz, `wb_add(&p.wb, 0x01, 0, 0)` ve `wb_add(&p.wb, (char)idx, 0, 0)`; `i = end`.
- Subshell: `quote==0 && c=='(' && !p.wb.started && (p.si<0 || stage words/redirs boş)` iken dengeli `)` tara (tırnak/kaçış kurallarıyla), iç metni `st->subshell_cmd`e kopyala, `st->is_subshell=1`, `i = end`. `)` hemen ardından harf/`$`/`(` gelirse `WSH_ERR_SYNTAX`.
- `**` için ek kod gerekmez; mevcut `*` işleme iki biti de set eder.

- [ ] **Step 5: Testleri çalıştır, yeşili doğrula**

Run: `make test-wshparse`
Expected: `SONUC: WSH PARSE TEST PASS`, toplam kontrol ≥ 65, hata 0.

- [ ] **Step 6: Commit yok**

Değişiklikleri çalışma ağacında bırak.

---

### Task 2: `wsh64` — `$(...)` yürütme

**Files:**
- Modify: `user/gui/wsh64.c`
- Test: `user/gui/wshtest64.c` (`[SHELL5]` bölümü)

**Interfaces:**
- Consumes: `g_prog->subst_pool[idx]`, `subst_count` (Task 1).
- Produces: `static int subst_run(int idx, char *out, int cap)` — çıktıyı `out`a yazar, dönüş 0/-1; `g_last_status` değişmez.

- [ ] **Step 1: Kırmızı testleri yaz**

`wshtest64.c` içine `[SHELL5]` sayaçları (`g5_checks`, `g5_fails`, `expect5`, `expect5_contains`) ve şu komutları ekle:

```c
expect5("subst_simple", "echo $(echo x)", "x\n", 0);
expect5("subst_multiword_literal", "echo $(printf 'a b')", "a b\n", 0);
expect5("subst_quoted", "echo \"<$(echo hi)>\"", "<hi>\n", 0);
expect5("subst_nested", "echo $(echo $(echo deep))", "deep\n", 0);
expect5("subst_status_preserved", "false; echo $(echo x) $?", "x 1\n", 0);
expect5("subst_in_pipe", "echo $(echo hi) | cat", "hi\n", 0);
expect5("subst_glob_literal", "echo $(printf '*')", "*\n", 0);
```

`main` sonunda `[SHELL5] PASS/FAIL` yaz ve çıkış koduna `g5_fails` ekle.

- [ ] **Step 2: Kırmızıyı doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL5] FAIL` (QMP çıktısında `SHELL5` kontrolü yoksa önce QMP'ye `sh ext wshtest64` sonrası `[SHELL5] PASS` beklentisini ekle — Task 10'da kalıcılaşır).

- [ ] **Step 3: `subst_run` uygula**

`wsh64.c`:
- `u_pipe`, `u_fork`; çocukta `u_dup2(p[1],1)`, `u_close(p[0])`, `close_fd_range(3,31)`, sinyalleri varsayılana döndür, `g_interactive = 0;`, `run_line(g_prog->subst_pool[idx])`, `u_exit(status & 0xff)`.
- Ebeveyn `p[1]`i kapatır, en fazla 127 bayt okur, fazlasını boşaltır (pipe tıkanmasın), `u_waitpid` ile çocuğu toplar; sondaki `\n`/`\r` kırpılır; `g_last_status` korunur.
- `expand_text` döngüsünde `0x01` gördüğünde sonraki baytı indeks sayar, `subst_run` çağırır, sonucu `out`a ekler; indeks `>= subst_count` ise hata.

- [ ] **Step 4: Yeşili doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL5] PASS`, mevcut 25 kontrol PASS.

- [ ] **Step 5: Commit yok**

---

### Task 3: `wsh64` — subshell yürütme

**Files:**
- Modify: `user/gui/wsh64.c`
- Test: `user/gui/wshtest64.c` (`[SHELL5]` devamı)

**Interfaces:**
- Consumes: `wsh_stage.is_subshell`, `subshell_cmd` (Task 1).
- Produces: `static long fork_subshell(const struct wsh_stage *st, int in_fd, int out_fd, int pgid, int set_pgrp, int wait_fg)` — `fork_builtin` ile aynı sözleşme.

- [ ] **Step 1: Kırmızı testleri ekle**

```c
expect5("subshell_seq", "(echo a; echo b)", "a\nb\n", 0);
expect5("subshell_pipe", "(echo a; echo b) | cat", "a\nb\n", 0);
expect5("subshell_state_isolated", "export S=1; (export S=2; echo $S); echo $S", "2\n1\n", 0);
expect5("subshell_cd_isolated", "cd /tmp; (cd /; pwd); pwd", "/\n/tmp\n", 0);
expect5("subshell_redir", "(echo x) > /tmp/sub; cat /tmp/sub", "x\n", 0);
expect5("subshell_status", "(false); echo $?", "1\n", 0);
```

- [ ] **Step 2: Kırmızıyı doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL5] FAIL` (subshell komutları bilinmeyen komut/parse hatası verir).

- [ ] **Step 3: Uygula**

- `fork_subshell`: `u_fork`; çocukta `set_pgrp` ise `u_setpgid(0, pgid)`, `wait_fg` ise `wait_terminal_fg()`, `in_fd`/`out_fd` `dup2`, `close_fd_range(3,31)`, sinyalleri varsayılana döndür, `g_interactive = 0;`, `run_line(st->subshell_cmd)`, `u_exit`.
- `run_pipeline` tek aşama `!has_redir_any && !background` dalında `st->is_subshell` ise `is_builtin` kontrolünden önce `fork_subshell` kullan; etkileşimli ön planda pgrp + `wait_foreground_job`, değilse `wait_pid_status`.
- Tek aşama redirection/background dalında ve çok aşamalı boruda `st->is_subshell` durumunu `is_builtin` gibi ele al: redirection'lar `open_redirs` ile açılır, `fork_subshell` çocuğa uygular; boru fd'leri verilir; durum builtin'lerle aynı (`rc=127` spawn hatasında).
- `stage_stateful_name` subshell için 0 döner (durum çocukta izole).

- [ ] **Step 4: Yeşili doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL5] PASS`; `[JOB] PASS`, `[PTY3] PASS` korunur.

- [ ] **Step 5: Commit yok**

---

### Task 4: `wsh64` — `**` özyinelemeli glob

**Files:**
- Modify: `user/gui/wsh64.c`
- Test: `user/gui/wshtest64.c` (`[SHELL5]` devamı)

**Interfaces:**
- Produces: `static int glob_walk(const char *base, const char *pat, int depth, char out[][ARG_LEN], int max, int *count)` — segment tabanlı özyinelemeli eşleme; `depth > 8` veya `*count >= 32` durur.

- [ ] **Step 1: Kırmızı testleri ekle**

Mevcut `/boot` ağacı iki seviye derinlik sağlar (`/boot/apps/wsh64`); ek dizin gerekmez:

```c
expect5("glob_starstar_zero", "echo /boot/**/i3.conf", "/boot/i3.conf\n", 0);
expect5("glob_starstar_one", "echo /boot/**/wsh64", "/boot/apps/wsh64\n", 0);
expect5("glob_starstar_multi", "echo /boot/**/wls64 /boot/**/i3.conf",
        "/boot/apps/wls64 /boot/i3.conf\n", 0);
expect5("glob_starstar_dir", "echo /boot/**/apps", "/boot/apps\n", 0);
expect5("glob_starstar_hidden", "echo x > /tmp/.h; echo /tmp/**/.h", "/tmp/.h\n", 0);
expect5("glob_starstar_nomatch", "echo /boot/**/nope", "/boot/**/nope\n", 0);
```

- [ ] **Step 2: Kırmızıyı doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL5] FAIL` (`**` tek `*` gibi davranır, `z` bulunmaz).

- [ ] **Step 3: Uygula**

- `glob_expand` segment döngüsünü `glob_walk` kullanacak şekilde yeniden düzenle: tam `**` segmenti sıfır veya daha fazla dizin seviyesi eşler; diğer segmentler mevcut `pattern_match` ile eşlenir.
- Gizli dosya kuralı: bir sonraki desen segmenti `.` ile başlamıyorsa `.` ile başlayan girdiler atlanır.
- `u_open(dir, O_RDONLY|O_DIRECTORY)` + `u_readdir` kullan; `u_getcwd` tabanı korunur; mutlak/bağıl yollar aynı davranır.
- Derinlik 8, toplam sonuç 32; aşımda sessizce dur (hata değil).

- [ ] **Step 4: Yeşili doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL5] PASS` (glob testleri dahil).

- [ ] **Step 5: Commit yok**

---

### Task 5: `/bin` sanal alias ve `PATH`

**Files:**
- Modify: `kernel/arch/x86_64/kernel64.c`
- Modify: `user/gui/wsh64.c`
- Test: `user/gui/wshtest64.c` (`[SHELL5]` devamı)

**Interfaces:**
- Produces: `static const char *k64_bin_app(const char *name)` — `/bin` adını uygulama adına çevirir; bilinmeyen adda 0.
- Produces: `static int k64_bin_path(const char *path, char app[32])` — `/bin/<ad>` yolunu çözer; alt dizin/boş adda 0.
- Produces: `static int k64_bin_list(char *out, u32 max)` — `/bin` girdilerini `\n` ayrılmış yazar.
- Produces: `wsh64` başlangıçta `PATH=/bin`; `spawn_external` eğik çizgisiz komutta önce `/bin/<cmd>` dener, başarısızsa özgün adı dener.

- [ ] **Step 1: Kırmızı testleri ekle**

```c
expect5_contains("bin_listing", "ls /bin", "ls", 0);
expect5("bin_sh_c", "/bin/sh -c 'echo from-sh'", "from-sh\n", 0);
expect5_contains("bin_ps_lookup", "ps", "PID", 0);
expect5("bin_grep_lookup", "grep i3 /etc/motd", "charOS 64-bit i3 masaustu\n", 0);
expect5_contains("bin_wc_lookup", "wc /etc/motd", "1 4 26", 0);
expect5_contains("bin_missing", "/bin/no_such_tool", "bulunamadi", 127);
expect5_contains("bin_missing_noslash", "no_such_tool_xyz", "bulunamadi", 127);
expect5_contains("path_default", "echo $PATH", "/bin", 0);
```

- [ ] **Step 2: Kırmızıyı doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL5] FAIL` (`/bin` yok).

- [ ] **Step 3: Kernel alias tablosunu ve VFS'i uygula**

Eşleme tablosu (sıra önemli değil):

```c
sh→wsh64, ls→wls64, cat→wcat64, echo→wecho64, sleep→wsleep64,
ps→wps64, kill→wkill64, grep→wgrep64, wc→wwc64, box→wbox64,
mkdir/rmdir/rm/touch/head/tail/cp/mv/find/pwd/uname/basename/dirname/true/false→wbox64
```

- `k64_i3_bundle_get` başında `/bin/<ad>` yolunu `apps/<app>`e çevir (mevcut `/boot/apps/` mantığına ek).
- `k64_vfs_special_kind`: `/bin` dizini ve `/bin/<eşlenen>` dosyası FS bağlı olsa da görünür; mod `0755`/`0644`.
- `k64_vfs_proc_read`/`k64_vfs_stat_path`: `/bin/<ad>` için bundle verisi ve boyutu.
- `k64_vfs_dir_names`: `/bin` için `k64_bin_list`; `/` listesine FS modunda da `bin\n` ekle (yinelenmiyorsa).
- `k64_spawn_attached`: yol `/bin/<ad>` ise `k64_bin_path` ile uygulama adını çöz; blob aramasını ve `/boot/apps/<app>` aramasını bu adla yap. `/bin/sh` → `wsh64` blob'u.
- Kernel self-testi `k64_bin_alias_test()`: FS bağlı/bağsız `k64_vfs_special_kind("/bin", ...)` ve `("/bin/ls", ...)` 1 döner; `k64_bin_app("ls")` `"wls64"` ve `k64_bin_app("nope")` 0; `/bin/ls` için `k64_i3_bundle_get` ELF döndürür. Boot logu: `[K64] /bin alias table [PASS]`. (VFS `special_kind`, FS lookup'ından önce çağrıldığı için FS dosyası alias'ı gölgeleyemez.)

- [ ] **Step 4: `wsh64` PATH aramasını uygula**

- `_start` içinde `env_set("PATH", "/bin")` (kullanıcı ortamında PATH yoksa).
- `spawn_external`: `argv[0]` eğik çizgi içermiyorsa `char bin[96] = "/bin/" + argv[0]` ile ilk deneme; `u_spawn_child_fds(bin, line, fds)`; başarısızsa mevcut özgün adla ikinci deneme. Hata mesajı özgün adı yazar.

- [ ] **Step 5: Yeşili doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL5] PASS`; `[SHELL4]` `/boot/apps` testleri korunur.

- [ ] **Step 6: Commit yok**

---

### Task 6: `wbox64` çok çağrılı applet'ler

**Files:**
- Create: `user/gui/wbox64.c`
- Modify: `Makefile`
- Test: `user/gui/wshtest64.c` (`[SHELL6]`)

**Interfaces:**
- Produces: `wbox64` ELF'i `/boot/apps/wbox64`; applet seçimi ilk argümanın basename'i (`/bin/mkdir`) veya `wbox64 <applet> ...`.
- Produces: applet'ler `mkdir`, `rmdir`, `rm`, `touch`, `head`, `tail`, `cp`, `mv`, `find`, `pwd`, `uname`, `basename`, `dirname`, `true`, `false`; başarıda 0, hatada 1, kullanım hatasında 2.

- [ ] **Step 1: Kırmızı testleri ekle**

QMP GUI ISO'da disk yoktur ve `/tmp` düz RAM tmpfs'tir (alt dizin yok); bu yüzden testler düz `/tmp/wbox_*` dosyaları kullanır. Dizin applet'lerinin (`mkdir`/`rmdir`) başarı yolu Task 7'de eklenecek kernel FS self-testiyle, hata yolu burada doğrulanır.

```c
expect6("box_touch_cat", "touch /tmp/wbox_a; cat /tmp/wbox_a", "", 0);
expect6("box_cp", "echo hi > /tmp/wbox_a; cp /tmp/wbox_a /tmp/wbox_b; cat /tmp/wbox_b", "hi\n", 0);
expect6("box_mv_rm", "mv /tmp/wbox_b /tmp/wbox_c; rm /tmp/wbox_a; cat /tmp/wbox_c", "hi\n", 0);
expect6("box_head_tail_setup", "echo one > /tmp/wbox_h; echo two >> /tmp/wbox_h; echo three >> /tmp/wbox_h", "", 0);
expect6("box_head", "head -n 2 /tmp/wbox_h", "one\ntwo\n", 0);
expect6("box_tail", "tail -n 1 /tmp/wbox_h", "three\n", 0);
expect6_contains("box_find", "find /tmp", "/tmp/wbox_h", 0);
expect6("box_pwd", "pwd", "/\n", 0);
expect6("box_basename", "basename /a/b/c", "c\n", 0);
expect6("box_dirname", "dirname /a/b/c", "/a/b\n", 0);
expect6("box_true_false", "true; echo $?; false; echo $?", "0\n1\n", 0);
expect6_contains("box_mkdir_nofs", "mkdir /tmp/wboxdir", "olusturulamadi", 1);
```

`mkdir /tmp/wboxdir` RAM-only tmpfs'te alt dizin desteklenmediği için `stderr`e Türkçe hata (`olusturulamadi`) yazıp 1 dönmelidir; diskli boot'ta aynı applet `u_fs_mkdir` ile başarılı olur.

- [ ] **Step 2: Kırmızıyı doğrula**

- [ ] **Step 2: Kırmızıyı doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL6] FAIL` (komutlar yok).

- [ ] **Step 3: `wbox64.c` uygula**

- `_start` `U_GUI_ARG_VA` metnini basit boşluk ayrımıyla `argv[]`e böl (tırnak desteği yok; wsh64 zaten kelimeleri genişletmiş olarak gönderir).
- Applet adı: `argv[0]` basename'i; `wbox64` ise `argv[1]`.
- Dosya işlemleri: `u_open`, `u_read`, `u_write_fd`, `u_close`, `u_stat`, `u_fs_mkdir`, `u_fs_rmdir`, `u_fs_unlink`, `u_fs_rename`, `u_fs_read`, `u_fs_write`.
- `mkdir`: her argüman için `u_fs_mkdir`; `FS yok` veya `-1` dönüşte `wbox64: mkdir: <yol> olusturulamadi` yazar ve 1 döner. `-p` desteklenmez (düz tek seviye).
- `find`: verilen dizinden başlayarak `u_open(dir, O_RDONLY|O_DIRECTORY)` + `u_readdir`; derinlik 8; her yolu tam yol olarak yaz (RAM `/tmp` düz listesinde `/tmp/wbox_h` gibi).
- `cp`/`mv`: 4KB'a kadar `u_fs_read` + `u_fs_write`; `mv` önce `u_fs_rename`, başarısızsa kopyala+sil.
- `head`/`tail`: `-n N` (varsayılan 10); satır bazlı.
- `rmdir` yalnız boş dizin (`u_fs_rmdir`); `rm` dosya (dizin değil) siler (`u_fs_unlink`).
- Hata mesajları `stderr`e `wbox64: <applet>: <neden>` biçiminde.

- [ ] **Step 4: Makefile'a ekle**

- `GUI_WBOX_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wbox64.o`
- `$(GUI_BUILD)/wbox64.elf: $(GUI_WBOX_OBJS) $(GUI_DIR)/gui64.ld` kuralı (diğer coreutil'lerle aynı).
- `GUI_BOOT_APPS` listesine `wbox64` ekle (FAT imajına `/boot/apps/wbox64` olarak kopyalanır; TLV paketi 256KB sınırı korunur).
- Blob gerekmez; `/bin` alias'ı bundle'dan yükler.

- [ ] **Step 5: Yeşili doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[SHELL6] PASS`; `i3.conf bundle entries` sayısı ve `bytes` 256KB altında.

- [ ] **Step 6: Commit yok**

---

### Task 7: Kalıcı `/tmp` (charOS FS yansıması)

**Files:**
- Modify: `kernel/arch/x86_64/kernel64.c`
- Test: kernel self-test + `--full` VM

**Interfaces:**
- Produces: `static void k64_tmpfs_mirror(int ti)` — RAM tmpfs girdisini `/tmp/<ad>` olarak FS'e yazar; FS yoksa no-op.
- Produces: `static void k64_tmpfs_unmirror(const char *name)` — `/tmp/<ad>` FS kaydını siler.
- Produces: `static int k64_tmpfs_load_fs(void)` — boot'ta `/tmp` dizinini okuyup en fazla 8 dosyayı RAM tmpfs'e yükler; 0 başarı.
- Produces: `static int k64_tmpfs_persist_test(void)` — kernel self-testi.
- Produces: `static int k64_box_fs_test(void)` — charOS FS'te `k64_fs_mkdir("/wboxdir")`, `k64_fs_write("/wboxdir/a")`, `k64_fs_list("/wboxdir")`, `k64_fs_unlink`, `k64_fs_rmdir` başarı yolu (wbox64 `mkdir/rmdir/find` altyapısı); boot logu `[K64] box fs mkdir/list/rmdir [PASS]`.

- [ ] **Step 1: Kırmızı kernel testini yaz**

`k64_elf_malformed_test` yanına `k64_tmpfs_persist_test` ekle:

```c
/* FS bagliysa /tmp yansimasini dogrula; degilse SKIP. */
static int k64_tmpfs_persist_test(void) {
    if (!k64_fs_mounted) { k64_ser_puts("[K64] tmpfs persistent mirror [SKIP no FS]\n"); return 1; }
    const char *p = "/tmp/persist";
    int ti = k64_tmp_create(p);
    if (ti < 0) return 0;
    const char *msg = "keep42\n";
    if (k64_tmp_write_at(p, 0, (const u8 *)msg, 7, 0) != 0) return 0;
    k64_tmpfs_mirror(ti);
    u8 buf[32];
    int n = k64_fs_read("/tmp/persist", buf, sizeof(buf));
    if (n != 7 || buf[0] != 'k' || buf[6] != '\n') return 0;
    for (int i = 0; i < K64_TMP_MAX_FILES; i++) { k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; }
    if (k64_tmpfs_load_fs() != 0) return 0;
    n = k64_tmp_read_at(p, 0, buf, sizeof(buf));
    if (n != 7 || buf[0] != 'k' || buf[6] != '\n') return 0;
    (void)k64_tmp_unlink(p);
    return 1;
}
```

Boot self-test listesine hem `k64_tmpfs_persist_test` hem `k64_box_fs_test` çağrılarını ekle (mevcut `k64_elf_malformed_test` çağrısının yanına):

```c
if (k64_box_fs_test())
    k64_ser_puts("[K64] box fs mkdir/list/rmdir [PASS]\n");
else { k64_ser_puts("[K64] box fs mkdir/list/rmdir [FAIL]\n"); ok = 0; }
if (k64_tmpfs_persist_test())
    k64_ser_puts("[K64] tmpfs persistent mirror [PASS]\n");
else { k64_ser_puts("[K64] tmpfs persistent mirror [FAIL]\n"); ok = 0; }
```

- [ ] **Step 2: Kırmızıyı doğrula**

Run: `make build/charos64-uefi.iso && VM_TIMEOUT=260 ./scripts/vm_charos64_phys.sh --full`
Expected: `[K64] tmpfs persistent mirror [FAIL]` (veya `[PASS]` yalnız RAM'de kaldığı için ikinci okuma başarısız).

- [ ] **Step 3: Yansımayı uygula**

- `k64_tmp_create`/`k64_tmp_write_at`/truncate sonrası `k64_tmpfs_mirror(ti)`; `k64_tmp_unlink` sonrası `k64_tmpfs_unmirror(name)`.
- `k64_tmpfs_mirror`: `k64_fs_mounted` değilse dön; `/tmp` yoksa `k64_fs_mkdir("/tmp")`; `k64_fs_write("/tmp/<ad>", k64_tmp_data[ti], k64_tmp_len[ti])`.
- `k64_tmpfs_load_fs`: `k64_fs_list("/tmp", buf, 512)`; her satırı ad say (`.`/`..` atla), `k64_fs_stat` tip 1 ise `k64_fs_read` ile 4KB'a kadar oku, `k64_tmp_create` + `k64_tmp_write_at` ile RAM'e koy.
- Boot'ta `k64_fs_init`/`k64_fs_mount_existing` başarısından sonra `k64_tmpfs_load_fs()` çağır; seri log: `[K64] tmpfs persistent backing active` veya `ram-only`.

- [ ] **Step 4: Yeşili doğrula**

Run: `make build/charos64-uefi.iso && VM_TIMEOUT=260 ./scripts/vm_charos64_phys.sh --full`
Expected: `[K64] tmpfs persistent mirror [PASS]`, toplam VM 43 PASS / 0 FAIL.

Ayrıca FS'siz yolda (GUI ISO, disk yok) RAM tmpfs çalışmaya devam etmeli:
Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: mevcut `/tmp` testleri PASS, seri logda `[K64] tmpfs persistent mirror [SKIP no FS]` (FAIL yok).

- [ ] **Step 5: Commit yok**

---

### Task 8: Termios ABI, ioctl'ler ve çıktı işleme

**Files:**
- Modify: `include/user64/charos64.h`
- Modify: `user/lib64/ulib64.c`
- Modify: `kernel/arch/x86_64/kernel64.c`
- Modify: `user/gui/wlterm64.c` (64B yapı + varsayılan c_cc)
- Modify: `user/gui/wjobtest64.c` (`make_pty` varsayılan c_cc + `[TERM]` ilk bölüm)

**Interfaces:**
- Produces: `struct termios_min { u32 iflag, oflag, cflag, lflag; u8 c_line; u8 c_cc[19]; u8 rsvd[28]; };` (64B)
- Produces: `#define NCCS 19`, `VINTR..VEOL2` indeksleri 0..16, `TCSANOW 0`, `TCSADRAIN 1`, `TCSAFLUSH 2`, `TCSETSW 0x5403`, `TCSETSF 0x5404`, `TCFLSH 0x540B`, `TCIFLUSH 0`, `TCOFLUSH 1`, `TCIOFLUSH 2`.
- Produces: `long u_tcgetattr(int fd, struct termios_min *t);`, `long u_tcsetattr(int fd, int optional_actions, const struct termios_min *t);`, `long u_tcflush(int fd, int queue_selector);`
- Produces: kernel `k64_pty` alanları: `u32 iflag, oflag, cflag, lflag; u8 c_line; u8 c_cc[19]; u8 ixoff_sent; u32 in_ready;`

- [ ] **Step 1: Kırmızı `[TERM]` testlerini yaz**

`wjobtest64.c` içine `termios_flags_ok` ve `termios_output_ok` fonksiyonları ekle; `main` sonunda `[TERM] PASS/FAIL` yaz. Testler:

```c
/* varsayilanlar */
struct termios_min t;
u_tcgetattr(s, &t);
ok &= (t.iflag & (ICRNL|IXON)) == (ICRNL|IXON);
ok &= (t.oflag & (OPOST|ONLCR)) == (OPOST|ONLCR);
ok &= (t.cflag & (CREAD|CS8)) == (CREAD|CS8);
ok &= (t.lflag & (ISIG|ICANON|ECHO|ECHOE|ECHOK|ECHOCTL|IEXTEN)) ==
      (ISIG|ICANON|ECHO|ECHOE|ECHOK|ECHOCTL|IEXTEN);
ok &= t.c_cc[VINTR] == 3 && t.c_cc[VEOF] == 4 && t.c_cc[VERASE] == 127;
/* ONLCR: slave -> master \n => \r\n */
/* OCRNL: oflag = OPOST|OCRNL; slave -> master \r => \n */
/* ICRNL: iflag = ICRNL; master -> slave \r => \n */
/* INLCR/IGNCR/ISTRIP benzer tek bayt kontrolleri */
/* TCSETSW/TCSETSF/TCFLSH: TCSETSF giris tamponunu bosaltir; TCFLSH(TCIFLUSH) okunabilir bayti siler */
```

Test yardımcıları mevcut `make_pty`, `read_until`, `send_s` üzerine kurulur.

- [ ] **Step 2: Kırmızıyı doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[TERM] FAIL` (yeni alanlar/ioctl'ler yok).

- [ ] **Step 3: ABI ve userlib'i genişlet**

- `charos64.h`: `termios_min` 64B; Linux octal bayrak sabitleri (`IGNBRK..IUTF8`, `OPOST..OFDEL`, `CSIZE..CLOCAL`, `ISIG..EXTPROC`), `NCCS 19`, `V*` indeksleri, `TC*` sabitleri, üç prototip.
- `ulib64.c`: `u_tcgetattr` → `u_ioctl(fd, TCGETS, t)`; `u_tcsetattr` → `optional_actions` eşlemesi (`TCSANOW→TCSETS`, `TCSADRAIN→TCSETSW`, `TCSAFLUSH→TCSETSF`), geçersizde `-22`; `u_tcflush` → `u_ioctl(fd, TCFLSH, (void *)(long)queue_selector)`.

- [ ] **Step 4: Kernel ioctl ve çıktı işlemeyi uygula**

- `k64_pty` alanlarını ekle; `k64_pty_alloc` varsayılanlarını POSIX yap: `iflag=ICRNL|IXON`, `oflag=OPOST|ONLCR`, `cflag=CREAD|CS8`, `lflag=ISIG|ICANON|ECHO|ECHOE|ECHOK|ECHOCTL|IEXTEN`, `c_cc` varsayılanları (VINTR 3, VQUIT 28, VERASE 127, VKILL 21, VEOF 4, VTIME 0, VMIN 1, VSTART 17, VSTOP 19, VSUSP 26, VREPRINT 18, VWERASE 23, VLNEXT 22, VEOL/VEOL2 0).
- `TCGETS`/`TCSETS` 36 bayt kopyala (4×u32 + c_line + 19 cc), kalan rsvd sıfır; `TCSETSW` aynı, `TCSETSF` aynı + giriş/çıkış halkalarını boşalt; `TCFLSH` `TCIFLUSH/TCOFLUSH/TCIOFLUSH`.
- `k64_pty_emit(pt, c)`: `OPOST` açıksa `ONLCR` (`\n`→`\r\n`), `OCRNL` (`\r`→`\n`), `ONOCR` (sütun 0'da `\r` at), `ONLRET`, `OLCUC`, `OFILL/OFDEL` yaklaşımı; sütun sayacı `pt->column`.
- Slave→master yazımında ve echo'da `k64_pty_emit` kullan; master→slave girişinde OPOST uygulanmaz.
- `wlterm64` `term_pty_start` ve `wjobtest64` `make_pty` sıfırlanmış `termios_min` içine varsayılan `c_cc` değerlerini yazar (VINTR 3, VQUIT 28, VERASE 127, VKILL 21, VEOF 4, VTIME 0, VMIN 1, VSTART 17, VSTOP 19, VSUSP 26, VREPRINT 18, VWERASE 23, VLNEXT 22, VEOL/VEOL2 0); `wlterm64` `u_tcsetattr` kullanır. Kernel sıfır c_cc'yi sihirli şekilde varsayılana çevirmez. `i3comp64.c` `comp_status_start` aynı 64B yapıyla derlenmeli (isterseniz varsayılan c_cc'yi orada da doldurun).

- [ ] **Step 5: Yeşili doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[TERM] PASS` (bu görevin bayrak/çıktı kontrolleri); `[PTY5]`, `[PTY3]`, `[JOB]` korunur.

- [ ] **Step 6: Commit yok**

---

### Task 9: Canonical line discipline, IXOFF, VMIN/VTIME, blocking yazma

**Files:**
- Modify: `kernel/arch/x86_64/kernel64.c`
- Modify: `user/gui/wjobtest64.c`
- Modify: `user/gui/wcat64.c`, `user/gui/wgrep64.c`, `user/gui/wwc64.c` (yalnız gerekirse `-4`/kısa yazma döngüsü)

**Interfaces:**
- Produces: `static void k64_pty_input(struct k64_pty *pt, int idx, u8 c)` — input processing + line discipline.
- Produces: `static int k64_pty_read_ready(struct k64_pty *pt)` — canonical `in_ready` veya noncanonical `in_count` durumunu döndürür.
- Produces: `static void k64_pty_ixoff(struct k64_pty *pt)` — eşik geçişlerinde `VSTOP`/`VSTART` yazar.

- [ ] **Step 1: Kırmızı `[TERM]` testlerini ekle**

```c
/* canonical editing: "abc\b\n" -> slave okuma "ab\n"; echo "abc\b \b" */
/* VKILL: "abc\x15\n" -> okuma "\n"; echo "^U" */
/* VWERASE: "ab cd\x17\n" -> okuma "ab \n" */
/* ECHOCTL: ECHO|ECHOCTL, 0x01 yaz -> echo "^A" */
/* VEOF bos satir -> okuma 0; VEOF dolu satir -> once satir, sonra blok */
/* ISIG kapali: 0x03 veri olarak okunur; ISIG acik: pgrp'ye SIGINT */
/* IXOFF: 2000 bayt master->slave okunmadan yaz; master cikisinda 19;
   600 bayt okuyunca 17 */
/* VMIN=2,VTIME=0 nonblock: 1 bayt -> -11; 2 bayt -> 2 */
/* VMIN=0,VTIME=1 blocking: veri yokken ~100ms sonra 0 */
/* blocking write: 2500 bayt, slave okumaya baslayinca tamami yazilir; kisa donus yok */
```

- [ ] **Step 2: Kırmızıyı doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[TERM] FAIL` (canonical/IXOFF/VMIN kontrolleri).

- [ ] **Step 3: Input processing ve line discipline uygula**

- `k64_pty_input`: `ISTRIP` (`c &= 0x7f`), `IGNCR` (CR at), `ICRNL` (CR→NL), `INLCR` (NL→CR); `IXON` açıksa `VSTOP`/`VSTART` tüket (akışı durdur/başlat); `ISIG` açıksa `VINTR→SIGINT`, `VQUIT→SIGQUIT`, `VSUSP→SIGTSTP`, `NOFLSH` yoksa girişi temizle, `ECHOCTL` ile `^C`/`^\`/`^Z` yankıla.
- `ICANON`: `VERASE` son baytı sil (ECHOE ile `\b \b`; değilse ECHO/ECHOCTL gösterimi), `VKILL` satırı sil (ECHOK ile satır sonu), `VWERASE` son kelimeyi sil (`IEXTEN`), `VLNEXT` sonraki baytı literal yap (`IEXTEN`), `VREPRINT` satırı yeniden yankıla (`IEXTEN`), `VEOL/VEOL2` ve NL satırı teslim et (`in_ready = in_count`), `VEOF` tasarımdaki gibi.
- Noncanonical: baytlar anında `in_buf`a; `VMIN/VTIME` okuma tarafında uygulanır.
- `k64_pty_read_avail`: canonical modda yalnız `in_ready` kadar oku ve `in_ready`i düşür; `eof_pending` yalnız bekleyen veri yokken EOF döndürür.
- `k64_pty_ixoff`: `IXOFF` açıksa `in_count > 1536 && !ixoff_sent` → `VSTOP`, `in_count < 512 && ixoff_sent` → `VSTART`; doğrudan `out_buf`a yaz (flow_stopped'tan etkilenmeden).
- `IXANY`: `IXON|IXANY` açıkken herhangi bir giriş baytı askıdaki XOFF'u kaldırır (`flow_stopped=0`; bayt ayrıca normal işlenir).
- Echo bayrakları: `ECHOPRT` (`ECHOCTL` ile) silinen karakterleri `\<c>` biçiminde gösterir; `ECHOKE` satır silmede geri alma dizisini kullanır; `FLUSHO` açıkken giriş yankılanmaz ve `TCFLSH`/sinyal sonrası temizlenir; `PENDIN` bir sonraki okumada satırı yeniden yankılar.
- Read syscall PTY dalında: canonical ise `in_ready == 0 && !eof` beklenir; noncanonical `VMIN>0` ise `in_count >= VMIN` beklenir; `VMIN==0 && VTIME>0` için `k64_timer_ms` tabanlı son tarih kullan, süre dolunca 0 dön.
- Write syscall PTY dalında: blocking modda `out_count < K64_PTY_BUF` oldukça döngü; her turda `u_sleep_ms(1)`/`k64_fd_wake` benzeri uyandırma; sinyalde `-4`; `O_NONBLOCK`ta sığan kadar veya `-11`. `k64_pty_write_avail` tek çağrıda kısa dönebilir; syscall döngüsü tamamlar.
- `k64_fd_wake_readers` canonical `in_ready` ve noncanonical `in_count` durumunu kullanır.

- [ ] **Step 4: Yeşili doğrula**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `[TERM] PASS`; `[PTY5]`, `[WCONT]`, `[PTY3]`, `[JOB]` PASS; toplam kontrol ≥ 27, hata 0.

- [ ] **Step 5: Commit yok**

---

### Task 10: QMP entegrasyonu, dokümanlar ve tam regresyon

**Files:**
- Modify: `scripts/i3_advanced_qmp_test.py`
- Modify: `docs/BUILD_AND_TEST.md`, `docs/KNOWN_ISSUES.md`, `docs/ROADMAP.md`, `CHANGELOG.md`, `third_party/i3/CHAROS_ADAPTATION.md`
- Modify: `.superpowers/sdd/2026-12-21-shell-bin-termios/progress.md` (oluştur)

**Interfaces:**
- Consumes: `[SHELL5] PASS`, `[SHELL6] PASS`, `[TERM] PASS` log satırları.

- [ ] **Step 1: QMP kontrollerini ekle**

`scripts/i3_advanced_qmp_test.py` içinde `sh ext wshtest64` sonrası:

```python
txt = wait_log(b"[SHELL5] PASS", 30, 1)
t.check("wsh64 komut ikamesi/subshell/** glob", b"[SHELL5] PASS" in txt, txt[-500:])
txt = wait_log(b"[SHELL6] PASS", 30, 1)
t.check("wsh64 /bin + wbox64 applet'leri", b"[SHELL6] PASS" in txt, txt[-500:])
```

`sh ext wjobtest64` sonrası:

```python
txt = wait_log(b"[TERM] PASS", 30, 1)
t.check("PTY tam termios/line discipline", b"[TERM] PASS" in txt, txt[-500:])
```

- [ ] **Step 2: QMP'yi çalıştır**

Run: `make build/charos64-gui.iso && python3 scripts/i3_advanced_qmp_test.py`
Expected: `toplam kontrol: 28, hata: 0`, `SONUC: I3 ADVANCED QMP TEST PASS`.

- [ ] **Step 3: Türkçe dokümanları güncelle**

- `CHANGELOG.md`: yeni yetenekler (`$(...)`, subshell, `**`, `/bin`, `wbox64`, kalıcı `/tmp`, tam termios) + test sayıları.
- `docs/KNOWN_ISSUES.md`: kalan sınırlar (field splitting yok, backtick yok, `/bin` sanal alias, `wbox64` tam POSIX değil, `/tmp` 8×4KB, termios'ta break/parity donanımı yok, tam `tcsetattr` drain süresi yok).
- `docs/ROADMAP.md`: paket 1–2 tamamlandı; paket 3 (dinamik ELF/libc) ve 4 (gerçek X11) sonraki adım.
- `docs/BUILD_AND_TEST.md`: yeni test komutları/çıktıları, `wbox64` paketleme, `[SHELL5]/[SHELL6]/[TERM]`, VM sayısı.
- `third_party/i3/CHAROS_ADAPTATION.md`: `/bin` alias ve termios notu.

- [ ] **Step 4: Tam regresyonu çalıştır**

```bash
make check
make check64
make test-wshparse
make test-i3core
make test-i3config
make test-wlcomp64
make build/charos64-uefi.iso
VM_TIMEOUT=260 ./scripts/vm_charos64_phys.sh --full
python3 scripts/i3_qmp_test.py
python3 scripts/i3_config_qmp_test.py
python3 scripts/i3_advanced_qmp_test.py
python3 scripts/multihid_qmp_test.py
python3 scripts/ehci64_harness.py
python3 scripts/vbox_i3_test.py
./scripts/build_and_vm64.sh --gui
```

Expected:
- `make check` exit 0; `check64` OK; `test-wshparse` ≥ 65 PASS; `i3core` 85; `i3config` 99; `wlcomp64` 94.
- `--full` VM ≥ 43 PASS / 0 FAIL, `[K64] tmpfs persistent mirror [PASS]`, `disk ELF malformed/overflow rejection [PASS]`.
- QMP 34/0, config QMP 17/0, advanced QMP 28/0, multi-HID 8/0, EHCI64 PASS, VBox 85/0, USB GUI boot PASS.

- [ ] **Step 5: Ledger ve commit yok**

`.superpowers/sdd/2026-12-21-shell-bin-termios/progress.md` içine görev durumları, test sonuçları ve alınan kararlar yazılır. Commit yok; değişiklikler çalışma ağacında kalır.

---

## Kalan Bilinçli Sınırlar (uygulama sonrası belgelenir)

- `$(...)` çıktısı 128B, tek kelime literal; POSIX field splitting ve ikame kaynaklı glob yok.
- Backtick `` `...` ``, `$((...))`, `${...}` genişletmeleri yok.
- `/bin` sanal alias; `wbox64` applet'leri tam POSIX coreutils değil, `-p`/çok seçenek desteği sınırlı.
- Kalıcı `/tmp` yalnız charOS FS bağlıyken; 8×4KB düz dosya, alt dizin yok.
- Termios'ta break/parity/modem hatları sembolik; `tcsetattr` drain süresi ve tüm ioctl ailesi kapsam dışı.
- Gerçek X11/Xlib/XCB, dinamik ELF/linker ve gerçek `/bin` portları paket 3–4'e bırakıldı.
- Fiziksel USB boot kullanıcı doğrulamasına bağlı.
