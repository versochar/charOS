# i3 4.25 -> charOS uyarlaması

Bu dizin i3'ün upstream kaynak kodunu içerir (https://github.com/i3/i3,
commit `8a97b0feaf1aefc1a3a9828c29df8d540344f741`, sürüm 4.25, BSD lisansı).

## Neden tam i3 binary'si değil?

i3 bir **X11 pencere yöneticisidir**; `xcb`, `xkbcommon`, `cairo`, `pango`,
`yajl`, `libev` ve bir X sunucusu gerektirir. charOS'ta Faz 1 ile X11 wire
protokol sunucusu (`x11_proto.c`) ve `wl64` IPC taşıması eklendi; `i3comp64`
X11 pencerelerini `i3_core` ağacıyla yönetiyor, `x11test64` gerçek wire akışını
doğruluyor. Upstream i3'ün XCB/cairo/pango/yajl/libev tabanlı binary'si henüz
derlenmez;
64-bit GUI yığını kendi wl64 protokolü + shm yüzeyleri + ring-3 compositor
üzerinedir. Bu nedenle i3'ün X11'e bağlı kodu doğrudan derlenemez.

## charOS'a uyarlanan kısım

`user/gui/i3_core.c/.h` (host testli) ve `user/gui/i3comp64.c` i3'ün pencere
yönetimi modelini charOS'a taşır:

| i3 upstream | charOS uyarlaması |
|---|---|
| `include/data.h` (`Con`, `CT_ROOT/OUTPUT/WORKSPACE/CON/FLOATING`, `L_SPLITH/L_SPLITV/L_STACKED/L_TABBED`) | `struct i3_con`, `enum i3_con_type`, `enum i3_layout` (`i3_core.h`) |
| `src/tree.c` (`con_attach`, `con_detach`, `tree_close_internal`, container collapse, split wrap) | `link_child/unlink_child/replace_child`, `collapse_container`, `i3_open_window`, `i3_close_window` |
| `src/workspace.c` (workspace switch, move container to workspace) | `i3_workspace_switch`, `i3_move_to_workspace` (10 çalışma alanı) |
| `src/move.c` (focus/move direction, sibling swap) | `i3_focus_direction`, `i3_move_direction`, `swap_adjacent_siblings` |
| `src/resize.c` (tiling percent ve floating resize) | `i3_resize`, `i3_resize_floating_edge` |
| `src/floating.c` (floating toggle/disable) | `i3_toggle_floating` — orijinal parent/kardeş/split düzenini saklar; floating kapanınca eski konteynerine (gerekirse daralan split'i yeniden kurarak) döner |
| `src/layout.c` (split/stacked/tabbed) | `i3_split`, `i3_layout_toggle`, `i3_set_layout`, `layout_node` |
| i3 config (`bindsym`, `set`, `mode`, `bar`, `gaps`, `workspace_layout`, `include`, `for_window`, `assign`, criteria, renkler, `font`, `exec`) | `user/gui/i3_config.c/.h`: host-testli ayrıştırıcı; `/boot/i3.conf` + `/boot/i3.d/` → loader64 TLV paketi (256KB) → `/etc/i3/config` + `/etc/i3/conf.d/*` VFS |
| `i3-msg` / IPC | `WL_OP_I3_MSG` parçalı (32B zarf, 2047B komut), `WL_OP_I3_SUBSCRIBE`/`WL_EV_I3_EVENT`; `wlterm64` içinde `i3-msg`, `i3msg64` (`Super+m`), `i3event64` (`Super+Shift+m`); `get_version/get_workspaces/get_tree/get_focused/get_marks/get_outputs/get_config/get_binding_state/get_bar_config` JSON |
| scratchpad / marks / tiling swap | `i3_move_to_scratchpad`, `i3_scratchpad_show`, `i3_set_mark/i3_unmark/i3_find_mark`, `i3_swap_windows`; Super+sol fare sürükleme |
| `i3bar` (workspace düğmeleri, odaklı başlık, durum, saat, renkler) | `i3comp64.c` içindeki `draw_i3bar`; `bar { position top|bottom colors font status_command }`, RTC saat |
| i3 varsayılan keybinding/renkleri | Varsayılan `i3.conf` + `i3.d/10-charos.conf`: `Super+Return/d/m`, `Super+Shift+m`, `Super+minus/Shift+minus`, `Super+j/k/l/;`, `Super+Shift+...`, `Super+1..0`, `i3` renk paleti |

## Eklenen charOS özellikleri

- wl64 `WL_OP_DAMAGE` ile istemci taraflı hasar bölgesi; imleç 7×11 hızlı yolu.
- `wlterm64` basit kabuğu: `help`, `echo`, `clear`, `ls`, `cat`, `pwd`,
  `uname`, `pid`, `ticks`, `demo`, `term`, `i3-msg <komut>`; `-c "<komut>"` argv.
- `i3bar` fare tıklaması, `Super+d` launcher (TERMINAL/DEMO), floating pencere
  başlıktan sürükleme ve kenardan boyutlandırma, Super+sol fare tiling swap.
- `shm64` yüzey sınırı 1920×1080'e çıkarıldı (1080p tam ekran istemciler).
- i3 config: `set $var`, `bindsym`, `mode`, `bar`, `gaps`, `workspace_layout`,
  `include`, `for_window`/`assign` + criteria, marks, scratchpad, `client.*`
  ve bar renkleri, `font`, başlangıç `exec`; 256KB config+apps paketi.
- i3-msg IPC: parçalı komut (2047B), tam JSON şemaları, event/subscribe
  (`WL_OP_I3_SUBSCRIBE`/`WL_EV_I3_EVENT`), `i3msg64` + `i3event64`.
- `exec`: `u_gui_exec(cmdline)` + `U_GUI_ARG_VA`; `wlterm64 -c`,
  `wldemo64 --title/--color`, `i3msg64 <komut>`, `i3event64 <olaylar>`.
- i3bar RTC saati (`HH:MM`), config renkleri, harici `status_command` süreci (`wsh64 -c` + PTY) + `<span foreground="#rrggbb">` markup, charOS yerel tray protokolü (`wltray64`).
- AST backtracking criteria regex (gruplama/geri referans/lookaround/`{m,n}`), sanal VFS kökü + ATA FS mount + `/tmp` tmpfs (64 düğüm × 16KB hiyerarşik, C64FS dinamik çok sektörlü yansıma; charOS FS bağlıyken `/tmp` ağacına kalıcı yansıma ve boot'ta özyinelemeli geri yükleme, FS yoksa RAM-only), terminal geçmiş/Tab/pipe/jobs/kill/exec; `wsh64` gerçek kabuk (boru/yönlendirme/`&&`/`||`/`;`/`&`, `$VAR/$?`, komut ikamesi `$(...)`/backtick 128B çıktı, tırnaksızda `IFS` değişkenine göre alan bölme (boş IFS bölmez; ikame çıktısından glob yok), `$(( ))` aritmetik, `${...}` parametre genişletme, subshell `( ... )` izole durum, `*`/`?` segment glob + özyinelemeli `**` derinlik 8/sonuç 32, builtin'ler, `jobs/fg/bg/wait/kill`) ve PTY/iş kontrolü.
- **`/bin` sanal alias tablosu + `wbox64`:** kernel VFS `/bin/<ad>` adlarını `/boot/apps` ELF'lerine sanal olarak yönlendirir (`ls->wls64`, `cat->wcat64`, `echo->wecho64`, `box`/`mkdir`/`rmdir`/`rm`/`touch`/`head`/`tail` (`-n/-c/-q/-v/-f/--follow`, çoklu dosya başlıkları)/`cp` (`-r/-i/-f/-p/-a/-n/-u/-l/-s` gerçek mtime, sabit/sembolik bağ, çoklu kaynak)/`ln` (`-s/-f`)/`readlink`/`mv` (`-i/-f`)/`rm` (`-r/-f/-i`)/`find` (`-name/-regex/-type/-maxdepth/-print0/-delete/-exec/-L`, çoklu kök)/`pwd`/`uname`/`basename`/`dirname`/`true`/`false` -> `wbox64` vb.); varsayılan `PATH=/bin` yalnız `wsh64` içinde genişletilir. FS'te aynı adlı dosya alias'ı gölgeleyemez; `/bin` gerçek bir dosya sistemi değildir, keyfi `/bin` dosyası/shebang yoktur. `wbox64` tek çok çağrılı ELF'tir; `mkdir`/`rmdir` `/tmp` altında hiyerarşik RAM tmpfs dizinleri oluşturur; charOS FS bağlıyken gerçek FS yolları da çalışır.
- **Termios / line discipline:** `struct termios_min` 64B (ilk 16B eski kullanıcılarla uyumlu, `NCCS 19`, Linux octal bayrakları), `TCGETS/TCSETS/TCSETSW/TCSETSF/TCFLSH` ve `tcgetattr/tcsetattr/tcflush`; `OPOST` (`ONLCR`/`OCRNL`/`ONOCR`/`ONLRET`/`OFILL`/`OFDEL`, CBAUD tabanlı çok baytlı dolgu), `TCSETSW` drain beklemesi, canonical satır düzenleme (`ICANON/ERASE/KILL/WERASE/ECHO/ECHOE/ECHOK/ECHONL/ECHOCTL/ECHOPRT/ECHOKE/NOFLSH/FLUSHO/PENDIN/VLNEXT/VREPRINT`), `ISIG`, `IXON/IXANY/IXOFF` (1536/512 eşikleri, `VSTOP`/`VSTART`), `VMIN/VTIME`, bloklayan PTY yazımı (sinyalde `-EINTR`, `O_NONBLOCK` kısa yazma/`-11`) ve POSIX `VEOF` parçalı okuma. `i3bar` `status_command` süreci (`wsh64 -c` + PTY) ve görev başına kernel cwd bu değişikliklerden etkilenmez; PTY çıktısı `ONLCR` ile `\r\n` üretse de `wlterm64` satır sonunu tek satır atlaması olarak işler. Sınırlar: break/parity/modem/baud sembolik, `OFILL`/`OFDEL` CBAUD tabanlı sentetik dolgu sayısı, `ECHOPRT` VERASE/WERASE/VKILL ters `\c` hardcopy; ayrıntılar `docs/KNOWN_ISSUES.md`'de.
- Türkçe Q + AltGr (`SYS_SET_KEYMAP=99`, `K64_NSYS=112`), Türkçe 8x8 glifler.
- `/boot/apps/` disk ELF64 exec (`k64_spawn_gui_task_elf`): `wlpad64`, `wsh64`, `wecho64`, `wcat64`, `wls64`, `wsleep64`, `wps64`, `wkill64`, `wgrep64`, `wwc64`, `wbox64`; `wsh64` önce gömülü blob, sonra `/bin` sanal alias'ı, sonra `/boot/apps` arar; `SYS_SPAWN_CHILD` seçili `fds[3]` stdio; malformed/overflow ELF reddi (kernel self-testi).
- Sanal çoklu çıkış (1..4): `virtual_outputs`, `create_output`/`focus output`/`move workspace to output`, çoklu `get_outputs`; çıktı başına çalışma alanı ve hit-test.
- PAT write-combining framebuffer + VGA retrace vsync (`DISPLAY_FLUSH` öncesi).
- Aynı xHCI veya EHCI denetleyicisinde 4'e kadar HID cihazı (klavye+fare birlikte).

## Test

- `make test-i3core` — i3_core ağaç/düzen/çalışma alanı + floating geri dönüş +
  marks/scratchpad/swap + sanal çoklu çıkış host testi (85 PASS).
- `make test-i3config` — i3 config (criteria/include/renk/font/exec) + i3-msg
  komut ayrıştırıcı host testi (99 PASS).
- `make test-wlcomp64` — wl64 protokol (parçalı IPC + subscribe/event) + eski
  wm_core host testi (94 PASS).
- `make test-wshparse` — wsh64 kabuk lexer/parser (tırnak/kaçış, boru,
  yönlendirme, `;`/`&&`/`||`/`&`, `$VAR`/`$?`, glob işaretleri, `$(...)`/subshell/`**`
  ve hata sınırları; 91 PASS).
- `python3 scripts/vbox_i3_test.py` — VirtualBox UEFI testi + ekran görüntüleri
  (`build/vbox_i3/`, 85 kontrol; include/for_window/assign, 31+ karakter IPC,
  keyfi exec, mark/scratchpad, event subscribe dahil).
- `python3 scripts/i3_qmp_test.py` — QEMU/QMP gerçek fare sürükleme/resize/
  kapatma + Super+sol swap + Super+sağ resize testi (34 kontrol).
- `python3 scripts/i3_config_qmp_test.py` — özel 9841B config + include +
  renk/font/startup exec + `/boot/apps/wlpad64` disk ELF + harici status süreci testi (17 kontrol).
- `python3 scripts/i3_advanced_qmp_test.py` — PTY/harici süreç/iş kontrolü + `wshtest64` (boru/yönlendirme/`$VAR`/glob/zincir + `/boot/apps` ELF coreutils + `[SHELL5]` komut ikamesi/subshell/`**`/bin/PATH + `[SHELL6]` `wbox64` applet'leri) + `wjobtest64` (jobs/fg/bg/kill/Ctrl-Z/Ctrl-C, SIGTTIN/SIGTTOU, Ctrl-D/IXON, WCONTINUED + `[TERM]` tam termios/line discipline) + tray + sanal çoklu çıkış testi (28 kontrol).
- `python3 scripts/multihid_qmp_test.py` — aynı xHCI ve EHCI denetleyicisinde klavye+fare testi (8 kontrol).
- Tam 64-bit OVMF VM (`scripts/vm_charos64_phys.sh --full`) — 45 PASS / 0 FAIL; `[K64] tmpfs persistent mirror [PASS]`, `[K64] box fs mkdir/list/rmdir [PASS]`, `[K64] /bin alias table [PASS]`, `[K64] disk ELF malformed/overflow rejection [PASS]`, `syscall table 112/112 [PASS]`.
- `python3 scripts/gui64_usb_boot.py` — USB imajından i3 boot doğrulaması.
