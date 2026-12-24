# charOS Makefile - Using host GCC with -m32 for bare-metal i386
# Note: For production, use i686-elf- cross-compiler
# Basarisiz tarif hedefi (yarim/stale imaj) birakmasin.
.DELETE_ON_ERROR:

CC      = gcc
CXX     = g++
LD      = ld
AS      = as
OBJCOPY = objcopy
OBJDUMP = objdump
NM      = nm

# Compiler flags for bare-metal 32-bit
CFLAGS  = -std=gnu99 -ffreestanding -O2 -Wall -Wextra -nostdlib -nostartfiles -nodefaultlibs
CFLAGS += -Iinclude
CFLAGS += -fno-stack-protector -fno-pic -fno-pie
CFLAGS += -m32 -march=i686
# Ek bulgu düzeltmesi: header bağımlılık takibi. .h değişince bağımlı
# .c'ler yeniden derlenir; bayat .o artığı kaynak gerçeğini maskeleyemez.
CFLAGS += -MMD -MP

# Assembler flags
ASFLAGS = --32

# Linker flags
LDFLAGS = -T linker.ld -nostdlib -melf_i386

# Directories
BOOT_DIR    = boot
KERNEL_DIR  = kernel
INCLUDE_DIR = include
BUILD_DIR   = build
ISO_DIR     = $(BUILD_DIR)/iso

# Source files
BOOT_SRCS   = $(BOOT_DIR)/boot.s \
              $(BOOT_DIR)/interrupts.s
KERNEL_SRCS = $(KERNEL_DIR)/kernel.c \
              $(KERNEL_DIR)/core/gdt.c \
              $(KERNEL_DIR)/core/idt.c \
              $(KERNEL_DIR)/core/pic.c \
              $(KERNEL_DIR)/core/isr.c \
              $(KERNEL_DIR)/core/spinlock.c \
              $(KERNEL_DIR)/core/syscall.c \
              $(KERNEL_DIR)/core/apic.c \
              $(KERNEL_DIR)/core/krand.c \
              $(KERNEL_DIR)/core/aslr.c \
              $(KERNEL_DIR)/core/stackprot.c \
              $(KERNEL_DIR)/core/cpu_sec.c \
              $(KERNEL_DIR)/security/lsm.c \
              $(KERNEL_DIR)/memory/paging.c \
              $(KERNEL_DIR)/memory/pae_math.c \
              $(KERNEL_DIR)/memory/mmap.c \
              $(KERNEL_DIR)/memory/pmm.c \
              $(KERNEL_DIR)/memory/mb2.c \
              $(KERNEL_DIR)/memory/kheap.c \
               $(KERNEL_DIR)/memory/swap.c \
              $(KERNEL_DIR)/memory/brk.c \
              $(KERNEL_DIR)/process/pty.c \
              $(KERNEL_DIR)/process/futex.c \
              $(KERNEL_DIR)/core/syslog.c \
              $(KERNEL_DIR)/drivers/vga.c \
              $(KERNEL_DIR)/drivers/serial.c \
              $(KERNEL_DIR)/drivers/timer.c \
              $(KERNEL_DIR)/drivers/keyboard.c \
              $(KERNEL_DIR)/drivers/mouse.c \
              $(KERNEL_DIR)/drivers/rtc.c \
              $(KERNEL_DIR)/drivers/acpi.c \
              $(KERNEL_DIR)/drivers/input.c \
              $(KERNEL_DIR)/drivers/fb.c \
              $(KERNEL_DIR)/drivers/gfx.c \
              $(KERNEL_DIR)/drivers/comp.c \
              $(KERNEL_DIR)/drivers/wm.c \
              $(KERNEL_DIR)/drivers/wserver.c \
              $(KERNEL_DIR)/drivers/widget.c \
              $(KERNEL_DIR)/drivers/shell.c \
              $(KERNEL_DIR)/drivers/menu.c \
              $(KERNEL_DIR)/drivers/term.c \
              $(KERNEL_DIR)/drivers/fm.c \
              $(KERNEL_DIR)/drivers/inr.c \
              $(KERNEL_DIR)/drivers/font.c \
              $(KERNEL_DIR)/drivers/clip.c \
              $(KERNEL_DIR)/drivers/vt.c \
              $(KERNEL_DIR)/drivers/theme.c \
              $(KERNEL_DIR)/drivers/apps.c \
              $(KERNEL_DIR)/drivers/de.c \
              $(KERNEL_DIR)/drivers/dev.c \
              $(KERNEL_DIR)/drivers/pci.c \
              $(KERNEL_DIR)/drivers/virtio_blk.c \
              $(KERNEL_DIR)/drivers/xhci.c \
               $(KERNEL_DIR)/drivers/usbhid.c \
               $(KERNEL_DIR)/drivers/usbdesc.c \
               $(KERNEL_DIR)/drivers/pcibar.c \
               $(KERNEL_DIR)/drivers/raster.c \
               $(KERNEL_DIR)/drivers/pcm.c \
               $(KERNEL_DIR)/drivers/hdaverb.c \
              $(KERNEL_DIR)/drivers/nvme.c \
              $(KERNEL_DIR)/drivers/gpt.c \
              $(KERNEL_DIR)/drivers/blk.c \
              $(KERNEL_DIR)/drivers/hda.c \
              $(KERNEL_DIR)/drivers/clock.c \
              $(KERNEL_DIR)/drivers/timer_queue.c \
              $(KERNEL_DIR)/drivers/cpu_features.c \
              $(KERNEL_DIR)/drivers/thermal.c \
              $(KERNEL_DIR)/drivers/desktop_v2.c \
              $(KERNEL_DIR)/drivers/dual_gpu.c \
              $(KERNEL_DIR)/drivers/app_platform.c \
              $(KERNEL_DIR)/drivers/pkg_mgr.c \
              $(KERNEL_DIR)/drivers/sysmon.c \
              $(KERNEL_DIR)/core/boot_flow.c \
              $(KERNEL_DIR)/test/hardware.c \
              $(KERNEL_DIR)/drivers/panic.c \
              $(KERNEL_DIR)/drivers/perf.c \
              $(KERNEL_DIR)/drivers/network_note.c \
              $(KERNEL_DIR)/drivers/release.c \
              $(KERNEL_DIR)/lib/string.c \
               $(KERNEL_DIR)/process/shell.c \
               $(KERNEL_DIR)/process/task.c \
               $(KERNEL_DIR)/process/fork.c \
               $(KERNEL_DIR)/process/exec.c \
               $(KERNEL_DIR)/process/semaphore.c \
               $(KERNEL_DIR)/process/wait.c \
               $(KERNEL_DIR)/process/clone.c \
               $(KERNEL_DIR)/process/userprog.c \
               $(KERNEL_DIR)/fs/chfs.c \
               $(KERNEL_DIR)/fs/vfs_core.c \
               $(KERNEL_DIR)/fs/chfs_vfs.c \
               $(KERNEL_DIR)/fs/diskfs_vfs.c \
              $(KERNEL_DIR)/net/net.c \
              $(KERNEL_DIR)/net/e1000.c \
              $(KERNEL_DIR)/net/tcp.c \
              $(KERNEL_DIR)/net/socket.c \
               $(KERNEL_DIR)/process/pipe.c \
               $(KERNEL_DIR)/process/cap.c \
               $(KERNEL_DIR)/process/sandbox.c \
               $(KERNEL_DIR)/process/seccomp.c \
               $(KERNEL_DIR)/core/verify.c \
               $(KERNEL_DIR)/core/trace.c \
               $(KERNEL_DIR)/core/prof.c \
               $(KERNEL_DIR)/core/version.c \
               $(KERNEL_DIR)/core/doc.c \
$(KERNEL_DIR)/core/abi.c \
                $(KERNEL_DIR)/core/power.c \
                $(KERNEL_DIR)/core/auth.c \
                $(KERNEL_DIR)/test/selftest.c \
               $(KERNEL_DIR)/process/signal.c \
              $(KERNEL_DIR)/fs/proc.c \
              $(KERNEL_DIR)/fs/diskfs.c
KERNEL_ASM_SRCS = $(KERNEL_DIR)/core/switch.s \
                  $(KERNEL_DIR)/embed_userprog.s \
                  $(KERNEL_DIR)/embed_exec_test.s \
                  $(KERNEL_DIR)/embed_sh.s \
                  $(KERNEL_DIR)/embed_init.s \
                  $(KERNEL_DIR)/embed_getty.s \
                  $(KERNEL_DIR)/embed_echo.s \
                  $(KERNEL_DIR)/embed_cat.s \
$(KERNEL_DIR)/embed_libmath.s \
                   $(KERNEL_DIR)/embed_libtls.s \
                   $(KERNEL_DIR)/embed_liba.s \
                   $(KERNEL_DIR)/embed_libb.s \
                   $(KERNEL_DIR)/embed_libe.s \
$(KERNEL_DIR)/embed_libg.s \
                    $(KERNEL_DIR)/embed_libpie.s \
                    $(KERNEL_DIR)/embed_libn1.s \
                    $(KERNEL_DIR)/embed_libn2.s \
                    $(KERNEL_DIR)/embed_libla.s \
                    $(KERNEL_DIR)/embed_libk.s \
                    $(KERNEL_DIR)/embed_libj.s \
                    $(KERNEL_DIR)/embed_libg1.s \
                    $(KERNEL_DIR)/embed_libg2.s \
                    $(KERNEL_DIR)/embed_libg3.s \
                    $(KERNEL_DIR)/embed_trampoline.s
KERNEL_ASM_OBJS = $(patsubst $(KERNEL_DIR)/%.s,$(BUILD_DIR)/%.o,$(KERNEL_ASM_SRCS))

# Object files
BOOT_OBJS   = $(patsubst $(BOOT_DIR)/%.s,$(BUILD_DIR)/%.o,$(BOOT_SRCS))
KERNEL_OBJS = $(patsubst $(KERNEL_DIR)/%.c,$(BUILD_DIR)/%.o,$(KERNEL_SRCS))
ALL_OBJS    = $(BOOT_OBJS) $(KERNEL_OBJS) $(KERNEL_ASM_OBJS)

# Output files
KERNEL_ELF  = $(BUILD_DIR)/kernel.elf
KERNEL_BIN  = $(BUILD_DIR)/kernel.bin
ISO_FILE    = $(BUILD_DIR)/charos.iso

# User program (Ring 3, bladder as blob)
USERPROG_C      = user/userprog.c
USERPROG_ELF    = $(BUILD_DIR)/userprog.elf
USERPROG_BIN    = $(BUILD_DIR)/userprog.bin
EXEC_TEST_C     = user/exec_test.c
EXEC_TEST_ELF   = $(BUILD_DIR)/exec_test.elf
EXEC_TEST_BIN   = $(BUILD_DIR)/exec_test.bin
SH_C            = user/sh.c
SH_ELF          = $(BUILD_DIR)/sh.elf
SH_BIN          = $(BUILD_DIR)/sh.bin
INIT_C          = user/init.c
INIT_ELF        = $(BUILD_DIR)/init.elf
INIT_BIN        = $(BUILD_DIR)/init.bin
GETTY_C         = user/getty.c
GETTY_ELF       = $(BUILD_DIR)/getty.elf
GETTY_BIN       = $(BUILD_DIR)/getty.bin
ECHO_C          = user/echo.c
ECHO_ELF        = $(BUILD_DIR)/echo.elf
ECHO_BIN        = $(BUILD_DIR)/echo.bin
CAT_C           = user/cat.c
CAT_ELF         = $(BUILD_DIR)/cat.elf
CAT_BIN         = $(BUILD_DIR)/cat.bin

# Default target (test diski de hazır olur; varsa silinmez)
all: $(KERNEL_BIN) $(ISO_FILE) $(HD_IMG)

# 14A: libcharos ortak kitaplığı (userprog'a linklenir)
LIBCHAROS_C   = user/libcharos.c
LIBCHAROS_OBJ = $(BUILD_DIR)/libcharos.o
$(LIBCHAROS_OBJ): $(LIBCHAROS_C) user/libcharos.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fstack-protector-strong -mstack-protector-guard=global -c $(LIBCHAROS_C) -o $@

# 14I/15B: user yardımcıları (userprog'a linklenir)
USERHELP_C   = user/dns.c user/http.c user/pthread.c user/dl.c
USERHELP_OBJ = $(BUILD_DIR)/dns.o $(BUILD_DIR)/http.o $(BUILD_DIR)/pthread.o $(BUILD_DIR)/dl.o
$(BUILD_DIR)/%.o: user/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# User program: freestanding, link 16MB, raw binary
# 19A-notu: userprog.c -O0 ile derlenir. -O2, syscall-yoğun bu dosyada
# yanlış makine kodu üretiyordu (yanlış syscall numarası/operant karışması);
# test kütüğü için -O0 yapısal olarak güvenlidir (argümanlar stack'te).
$(USERPROG_BIN): $(USERPROG_C) $(LIBCHAROS_OBJ) $(USERHELP_OBJ) user/user.ld
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O0 -fstack-protector-strong -mstack-protector-guard=global -c $(USERPROG_C) -o $(BUILD_DIR)/userprog.o
	$(LD) -T user/user.ld -nostdlib -melf_i386 -o $(USERPROG_ELF) $(BUILD_DIR)/userprog.o $(LIBCHAROS_OBJ) $(USERHELP_OBJ)
	cp $(USERPROG_ELF) $@   # 3E: ELF olarak gomulur (W^X + coklu PT_LOAD)
	@echo "User program built: $@"

$(EXEC_TEST_BIN): $(EXEC_TEST_C) user/user.ld
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $(EXEC_TEST_C) -o $(BUILD_DIR)/exec_test.o
	$(LD) -T user/user.ld -nostdlib -melf_i386 -o $(EXEC_TEST_ELF) $(BUILD_DIR)/exec_test.o
	cp $(EXEC_TEST_ELF) $@   # 3E: ELF olarak gomulur (W^X + coklu PT_LOAD)
	@echo "Exec test program built: $@"

$(SH_BIN): $(SH_C) user/user.ld
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O0 -c $(SH_C) -o $(BUILD_DIR)/sh.o
	$(LD) -T user/user.ld -nostdlib -melf_i386 -o $(SH_ELF) $(BUILD_DIR)/sh.o
	cp $(SH_ELF) $@   # 3E: ELF olarak gomulur (W^X + coklu PT_LOAD)
	@echo "Shell built: $@ (size $$(stat -c%s $@) bytes, limit 32768; -O0: syscall-heavy kodda -O2 yanlış derliyor)"

$(INIT_BIN): $(INIT_C) user/user.ld
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $(INIT_C) -o $(BUILD_DIR)/init.o
	$(LD) -T user/user.ld -nostdlib -melf_i386 -o $(INIT_ELF) $(BUILD_DIR)/init.o
	cp $(INIT_ELF) $@   # 3E: ELF olarak gomulur (W^X + coklu PT_LOAD)
	@echo "Init built: $@"

$(GETTY_BIN): $(GETTY_C) user/user.ld
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $(GETTY_C) -o $(BUILD_DIR)/getty.o
	$(LD) -T user/user.ld -nostdlib -melf_i386 -o $(GETTY_ELF) $(BUILD_DIR)/getty.o
	cp $(GETTY_ELF) $@   # 3E: ELF olarak gomulur (W^X + coklu PT_LOAD)
	@echo "Getty built: $@"

# 19A/19C: echo/cat yardımcıları (exec argv konvansiyonu: user/args.h)
$(ECHO_BIN): $(ECHO_C) user/args.h user/user.ld
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $(ECHO_C) -o $(BUILD_DIR)/echo.o
	$(LD) -T user/user.ld -nostdlib -melf_i386 -o $(ECHO_ELF) $(BUILD_DIR)/echo.o
	cp $(ECHO_ELF) $@   # 3E: ELF olarak gomulur (W^X + coklu PT_LOAD)
	@echo "Echo built: $@"

$(CAT_BIN): $(CAT_C) user/args.h user/user.ld
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $(CAT_C) -o $(BUILD_DIR)/cat.o
	$(LD) -T user/user.ld -nostdlib -melf_i386 -o $(CAT_ELF) $(BUILD_DIR)/cat.o
	cp $(CAT_ELF) $@   # 3E: ELF olarak gomulur (W^X + coklu PT_LOAD)
	@echo "Cat built: $@"

# 15A: paylaşımlı kütüphane (ET_DYN, sysv-hash, eager bind)
LIBMATH_C   = user/libmath.c
LIBMATH_SO  = $(BUILD_DIR)/libmath.so
# Not: chfs dosya sınırı 16KB (CHFS_DATABLOCKS) -> sıkı link (sayfa dolgusu yok, strip).
$(LIBMATH_SO): $(LIBMATH_C)
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -ffreestanding -Os -Wall -m32 -march=i686 -Iinclude -fno-stack-protector -fno-asynchronous-unwind-tables -nostdlib -shared -fPIC -Wl,--hash-style=sysv -Wl,-soname,libmath.so -Wl,-z,now -Wl,-z,norelro -Wl,-z,noseparate-code -Wl,--build-id=none -o $@ $<
	strip --strip-unneeded $@
	@echo "Shared lib built: $@"

# 15C-15H: ek paylaşımlı kütüphaneler (aynı sıkı kurallar)
SHLIB_FLAGS = -std=gnu99 -ffreestanding -Os -Wall -m32 -march=i686 -Iinclude -fno-stack-protector -fno-asynchronous-unwind-tables -nostdlib -shared -fPIC -Wl,--hash-style=sysv -Wl,-z,now -Wl,-z,norelro -Wl,-z,noseparate-code -Wl,--build-id=none

LIBTLS_C   = user/libtls.c
LIBTLS_SO  = $(BUILD_DIR)/libtls.so
$(LIBTLS_SO): $(LIBTLS_C)
	@mkdir -p $(dir $@)
	$(CC) $(SHLIB_FLAGS) -ftls-model=global-dynamic -Wl,-soname,libtls.so -o $@ $<
	strip --strip-unneeded $@
	@echo "Shared lib built: $@"

LIBA_C   = user/liba.c
LIBA_SO  = $(BUILD_DIR)/liba.so
$(LIBA_SO): $(LIBA_C)
	@mkdir -p $(dir $@)
	$(CC) $(SHLIB_FLAGS) -Wl,-soname,liba.so -o $@ $<
	strip --strip-unneeded $@
	@echo "Shared lib built: $@"

LIBB_C   = user/libb.c
LIBB_SO  = $(BUILD_DIR)/libb.so
$(LIBB_SO): $(LIBB_C)
	@mkdir -p $(dir $@)
	$(CC) $(SHLIB_FLAGS) -Wl,-soname,libb.so -o $@ $<
	strip --strip-unneeded $@
	@echo "Shared lib built: $@"

LIBE_C   = user/libe.c
LIBE_SO  = $(BUILD_DIR)/libe.so
$(LIBE_SO): $(LIBE_C)
	@mkdir -p $(dir $@)
	$(CC) $(SHLIB_FLAGS) -Wl,-soname,libe.so -o $@ $<
	strip --strip-unneeded $@
	@echo "Shared lib built: $@"

LIBG_C   = user/libg.c
LIBG_SO  = $(BUILD_DIR)/libg.so
$(LIBG_SO): $(LIBG_C)
	@mkdir -p $(dir $@)
	$(CC) $(SHLIB_FLAGS) -Wl,-soname,libg.so -o $@ $<
	strip --strip-unneeded $@
	@echo "Shared lib built: $@"

LIBPIE_C   = user/libpie.c
LIBPIE_SO  = $(BUILD_DIR)/libpie.so
$(LIBPIE_SO): $(LIBPIE_C)
	@mkdir -p $(dir $@)
	$(CC) $(SHLIB_FLAGS) -Wl,-soname,libpie.so -Wl,-e,pie_run -o $@ $<
	strip --strip-unneeded $@
	@echo "Shared lib built: $@"

# embed_userprog.s, userprog.bin'e bağlı (incbin)
$(BUILD_DIR)/embed_userprog.o: $(KERNEL_DIR)/embed_userprog.s $(USERPROG_BIN)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_exec_test.o: $(KERNEL_DIR)/embed_exec_test.s $(EXEC_TEST_BIN)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

# embed_sh.s, sh.bin'e bağlı (incbin) - eksik kural temiz derlemeyi patlatıyordu
$(BUILD_DIR)/embed_sh.o: $(KERNEL_DIR)/embed_sh.s $(SH_BIN)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_init.o: $(KERNEL_DIR)/embed_init.s $(INIT_BIN)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_getty.o: $(KERNEL_DIR)/embed_getty.s $(GETTY_BIN)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

# 19A/19C: echo/cat gömülü binary'leri
$(BUILD_DIR)/embed_echo.o: $(KERNEL_DIR)/embed_echo.s $(ECHO_BIN)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_cat.o: $(KERNEL_DIR)/embed_cat.s $(CAT_BIN)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_libmath.o: $(KERNEL_DIR)/embed_libmath.s $(LIBMATH_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_libtls.o: $(KERNEL_DIR)/embed_libtls.s $(LIBTLS_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_liba.o: $(KERNEL_DIR)/embed_liba.s $(LIBA_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_libb.o: $(KERNEL_DIR)/embed_libb.s $(LIBB_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_libe.o: $(KERNEL_DIR)/embed_libe.s $(LIBE_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_libg.o: $(KERNEL_DIR)/embed_libg.s $(LIBG_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/embed_libpie.o: $(KERNEL_DIR)/embed_libpie.s $(LIBPIE_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

# 16A-16H: kapsam (RTLD_NEXT/DEFAULT), lazy PLT, DT_NEEDED, RTLD_GLOBAL,
# dl_iterate_phdr ve ana program tutamacı için test kütüphaneleri.
define SHLIB_RULE
$(1)_C  = user/$(2).c
$(1)_SO = $$(BUILD_DIR)/$(2).so
$$($(1)_SO): $$($(1)_C)
	@mkdir -p $$(dir $$@)
	$$(CC) $$(SHLIB_FLAGS) -Wl,-soname,$(2).so -o $$@ $$<
	strip --strip-unneeded $$@
	@echo "Shared lib built: $$@"
endef

$(eval $(call SHLIB_RULE,LIBN1,libn1))
$(eval $(call SHLIB_RULE,LIBN2,libn2))
$(eval $(call SHLIB_RULE,LIBLA,libla))
$(eval $(call SHLIB_RULE,LIBK,libk))
$(eval $(call SHLIB_RULE,LIBG1,libg1))
$(eval $(call SHLIB_RULE,LIBG2,libg2))
$(eval $(call SHLIB_RULE,LIBG3,libg3))

# 16E: libj, libk'ya bağımlı (DT_NEEDED) — link sırasında libk.so gerekir.
# Dikkat: -lk KAYNAK DOSYADAN SONRA gelmeli (GNU ld sıra duyarlı) ve
# --no-as-needed DT_NEEDED girdisini garanti eder; aksi halde bağımlılık düşer.
LIBJ_C  = user/libj.c
LIBJ_SO = $(BUILD_DIR)/libj.so
$(LIBJ_SO): $(LIBJ_C) $(LIBK_SO)
	@mkdir -p $(dir $@)
	$(CC) $(SHLIB_FLAGS) -Wl,-soname,libj.so -Wl,--no-as-needed -L$(BUILD_DIR) -o $@ $< -lk
	strip --strip-unneeded $@
	@echo "Shared lib built: $@ (NEEDED: $$(readelf -d $@ | grep -o 'Shared library: \[.*\]'))"

# 16: embed kuralları (incbin -> gömülü kütüphaneler)
$(BUILD_DIR)/embed_libn1.o: $(KERNEL_DIR)/embed_libn1.s $(LIBN1_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@
$(BUILD_DIR)/embed_libn2.o: $(KERNEL_DIR)/embed_libn2.s $(LIBN2_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@
$(BUILD_DIR)/embed_libla.o: $(KERNEL_DIR)/embed_libla.s $(LIBLA_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@
$(BUILD_DIR)/embed_libk.o: $(KERNEL_DIR)/embed_libk.s $(LIBK_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@
$(BUILD_DIR)/embed_libj.o: $(KERNEL_DIR)/embed_libj.s $(LIBJ_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@
$(BUILD_DIR)/embed_libg1.o: $(KERNEL_DIR)/embed_libg1.s $(LIBG1_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@
$(BUILD_DIR)/embed_libg2.o: $(KERNEL_DIR)/embed_libg2.s $(LIBG2_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@
$(BUILD_DIR)/embed_libg3.o: $(KERNEL_DIR)/embed_libg3.s $(LIBG3_SO)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

# AP trampoline: ayrı link 0x8000 (VMA), raw binary olarak gömülür (11D)
TRAMPOLINE_BIN = $(BUILD_DIR)/trampoline.bin
$(TRAMPOLINE_BIN): $(BUILD_DIR)/trampoline.o
	@mkdir -p $(dir $@)
	$(LD) -Ttext 0x8000 -melf_i386 --oformat binary -o $@ $<
	@echo "Trampoline binary: $@"

$(BUILD_DIR)/embed_trampoline.o: $(KERNEL_DIR)/embed_trampoline.s $(TRAMPOLINE_BIN)
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

# Build rules
$(BUILD_DIR)/%.o: $(BOOT_DIR)/%.s
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/%.o: $(KERNEL_DIR)/%.s
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

# 27.4: sürüm bilgisi derleme anında gömülür (yalnızca version.o etkilenir)
CHAROS_VER := $(shell head -1 VERSION 2>/dev/null || echo "charOS dev")
CHAROS_COMMIT := $(shell git rev-parse --short HEAD 2>/dev/null || echo nogit)
$(BUILD_DIR)/core/version.o: CFLAGS += -DCHAROS_VERSION_STR='"$(CHAROS_VER)"' -DCHAROS_VERSION_COMMIT='"$(CHAROS_COMMIT)"'

# 3A/3C: çekirdek stack protector + kernel-only makrolar (host testleri etkilenmez)
$(BUILD_DIR)/%.o: $(KERNEL_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -D__CHAROS_KERNEL__ -fstack-protector-strong -mstack-protector-guard=global -c $< -o $@

# 3I: 32-bit KASLR relocation tablosu (iki asamali link: once --emit-relocs,
# R_386_32 ofsetlerini topla; tablo .data sonrasina eklendigi icin .text/.data
# relokasyon site ofsetleri degismez, ikinci link nihai imaji uretir).
KASLR_GEN = tools/gen_kaslr_relocs.py
KASLR_RELOCS_O = $(BUILD_DIR)/kaslr_relocs.o

$(BUILD_DIR)/kaslr_pre.elf: $(ALL_OBJS)
	$(LD) $(LDFLAGS) --emit-relocs -o $@ $(ALL_OBJS)

$(KASLR_RELOCS_O): $(BUILD_DIR)/kaslr_pre.elf $(KASLR_GEN)
	python3 $(KASLR_GEN) $(BUILD_DIR)/kaslr_pre.elf $(BUILD_DIR)/kaslr_relocs.s
	$(AS) $(ASFLAGS) $(BUILD_DIR)/kaslr_relocs.s -o $@

$(KERNEL_BIN): $(ALL_OBJS) $(KASLR_RELOCS_O)
	$(LD) $(LDFLAGS) -o $(KERNEL_ELF) $(ALL_OBJS) $(KASLR_RELOCS_O)
	cp $(KERNEL_ELF) $@
	@echo "Kernel built: $@ (ELF)"
	@$(NM) $(KERNEL_ELF) | grep -E '(_start|kernel_end)' || true
	@grub-file --is-x86-multiboot $(KERNEL_ELF) && echo "Multiboot header: OK" || echo "Multiboot header: FAILED"

# ISO creation
$(ISO_FILE): $(KERNEL_BIN) grub.cfg
	@mkdir -p $(ISO_DIR)/boot/grub
	cp $(KERNEL_BIN) $(ISO_DIR)/boot/kernel.bin
	cp grub.cfg $(ISO_DIR)/boot/grub/grub.cfg
	grub-mkrescue -o $@ $(ISO_DIR) 2>/dev/null
	@echo "ISO created: $@"

# 26A: UEFI bootloader (BOOTX64.EFI) + FAT imaj (gerçek makine/OVMF)
UEFI_DIR     = boot/uefi
UEFI_BUILD   = $(BUILD_DIR)/uefi
UEFI_CFLAGS  = -std=gnu99 -ffreestanding -O2 -Wall -m64 -mabi=ms \
               -mno-red-zone -fno-stack-protector -fno-pic \
               -nostdlib -nostartfiles -nodefaultlibs -I$(UEFI_DIR)
UEFI_EFI     = $(UEFI_BUILD)/BOOTX64.EFI
UEFI_IMG     = $(BUILD_DIR)/uefi.img

$(UEFI_BUILD)/loader.o: $(UEFI_DIR)/loader.c $(UEFI_DIR)/uefi.h
	@mkdir -p $(UEFI_BUILD)
	$(CC) $(UEFI_CFLAGS) -c $< -o $@

$(UEFI_BUILD)/tramp.o: $(UEFI_DIR)/tramp.S
	@mkdir -p $(UEFI_BUILD)
	$(CC) -m64 -c $< -o $@

# Doğrudan PE32+ link (i386pep): .reloc + subsystem=10, OVMF taşıyabilir
# (link-pe.ld: gereksiz bölümler atılır; VMA=0 .comment OVMF'yi bozuyordu)
$(UEFI_EFI): $(UEFI_BUILD)/loader.o $(UEFI_BUILD)/tramp.o
	$(LD) -m i386pep -T $(UEFI_DIR)/link-pe.ld --subsystem 10 --image-base 0 --nxcompat --dynamicbase -e efi_main -o $@ $^
	@grub-file --is-x86_64-efi $@ && echo "EFI binary: OK" || echo "EFI binary: FAILED"

# FAT imaj: MBR + FAT32 bölümü: /EFI/BOOT/BOOTX64.EFI + /boot/kernel.bin
# (OVMF HD boot, USB'ye dd'lenir)
$(UEFI_IMG): $(UEFI_EFI) $(KERNEL_BIN)
	@rm -f $@
	dd if=/dev/zero of=$@ bs=1M count=64 status=none
	parted -s $@ mklabel msdos mkpart primary fat32 1MiB 100% set 1 boot on set 1 esp on
	@OFF=$$((2048*512)); set -e; \
	mkfs.vfat -F 32 -n CHAROS --offset 2048 $@ >/dev/null; \
	mmd -i $@@@$$OFF ::/EFI ::/EFI/BOOT ::/boot; \
	mcopy -i $@@@$$OFF $< ::/EFI/BOOT/BOOTX64.EFI; \
	mcopy -i $@@@$$OFF $(KERNEL_BIN) ::/boot/kernel.bin
	@echo "UEFI image: $@"

UEFI_EFIBOOT  = $(UEFI_BUILD)/efiboot.img
UEFI_CD      = $(BUILD_DIR)/charos-uefi.iso

# El Torito EFI boot imajı (grub-mkrescue ile aynı: FAT12 2880K): loader + kernel
# 26A notu: mtools MUTLAKA C locale ile (tr_TR'de dizin girdileri bozuluyor!)
$(UEFI_EFIBOOT): $(UEFI_EFI) $(KERNEL_BIN)
	@rm -f $@
	dd if=/dev/zero of=$@ bs=1024 count=2880 status=none
	export LC_ALL=C; set -e; \
	mformat -i $@ -t 80 -h 2 -s 36 ::; \
	mmd -i $@ ::/EFI; \
	mmd -i $@ ::/EFI/BOOT; \
	mmd -i $@ ::/boot; \
	mcopy -i $@ $(UEFI_EFI) ::/EFI/BOOT/BOOTX64.EFI; \
	mcopy -i $@ $(KERNEL_BIN) ::/boot/kernel.bin
	@echo "EFIBOOT image: $@"

# UEFI CD (OVMF -cdrom ile boot; GRUB'suz direkt loader)
$(UEFI_CD): $(UEFI_EFIBOOT)
	xorriso -as mkisofs -o $@ -e efiboot.img -no-emul-boot \
		-V CHAROS_UEFI $(UEFI_BUILD) 2>/dev/null
	@echo "UEFI CD: $@"

uefi: $(UEFI_IMG)

uefi-cd: $(UEFI_CD)

# ============================================================
# 64-bit çekirdek (erken boot) + kendi UEFI yükleyicisi (loader64)
# 32-bit yoluyla karışmaz: ayrı ELF (kernel64.elf) ve ayrı BOOTX64.EFI.
# ============================================================
K64L_DIR    = kernel/arch/x86_64
K64L_CFLAGS = -m64 -ffreestanding -O2 -Wall -Wextra -Iinclude -fPIE \
              -fno-stack-protector -fno-asynchronous-unwind-tables -mno-red-zone \
              -mno-sse -mno-sse2 -mno-mmx -mcmodel=small -fno-builtin -nostdlib \
              -MMD -MP
K64L_C_SRCS = kernel64.c paging64.c gdt64.c idt64.c longmode.c protect64.c pmm64.c apic64.c gfx64.c shm64.c input64.c ipcchan64.c
K64L_C_OBJS = $(patsubst %.c,$(BUILD_DIR)/k64/%.o,$(K64L_C_SRCS))
K64L_OBJS   = $(BUILD_DIR)/k64/boot64.o $(BUILD_DIR)/k64/k64vec.o \
              $(BUILD_DIR)/k64/aptramp64.o $(BUILD_DIR)/k64/userlib64_blob.o \
              $(BUILD_DIR)/k64/gui64_blob.o $(BUILD_DIR)/k64/seccomp_proc.o \
              $(K64L_C_OBJS)
# 31AD: 64-bit kullanici kutuphanesi (freestanding C -> flat blob -> .incbin)
ULIB64_DIR    = user/lib64
ULIB64_BUILD  = $(BUILD_DIR)/user64
ULIB64_CFLAGS = -m64 -ffreestanding -Os -Wall -Wextra -Iinclude -fno-pie -no-pie \
                -fno-stack-protector -fno-asynchronous-unwind-tables -mno-red-zone \
                -mno-sse -mno-sse2 -mno-mmx -fno-builtin -nostdlib -fno-tree-loop-distribute-patterns \
                -MMD -MP
ULIB64_OBJS   = $(ULIB64_BUILD)/ulib64.o $(ULIB64_BUILD)/uclibc.o \
                $(ULIB64_BUILD)/upthread.o $(ULIB64_BUILD)/ulibtest.o
ULIB64_BIN    = $(ULIB64_BUILD)/lib64test.bin

$(BUILD_DIR)/k64/boot64.o: boot/x86_64/boot64.s
	@mkdir -p $(dir $@)
	$(AS) --64 $< -o $@
$(BUILD_DIR)/k64/k64vec.o: $(K64L_DIR)/k64vec.S
	@mkdir -p $(dir $@)
	$(CC) -m64 -c $< -o $@
$(BUILD_DIR)/k64/aptramp64.o: boot/x86_64/aptramp64.s
	@mkdir -p $(dir $@)
	$(AS) --64 $< -o $@
$(ULIB64_BUILD)/%.o: $(ULIB64_DIR)/%.c include/user64/charos64.h
	@mkdir -p $(dir $@)
	$(CC) $(ULIB64_CFLAGS) -c $< -o $@
$(ULIB64_BUILD)/lib64test.elf: $(ULIB64_OBJS) $(ULIB64_DIR)/user64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(ULIB64_DIR)/user64.ld -nostdlib -o $@ $(ULIB64_OBJS)
$(ULIB64_BIN): $(ULIB64_BUILD)/lib64test.elf
	$(OBJCOPY) -O binary $< $@
	@echo "userlib64 blob: $$(stat -c%s $@) bytes"
$(BUILD_DIR)/k64/userlib64_blob.o: $(K64L_DIR)/userlib64_blob.S $(ULIB64_BIN)
	@mkdir -p $(dir $@)
	$(AS) --64 $< -o $@

# M2: GUI uygulamalari (wlcomp64 + wldemo64) -> 32B baslikli blob -> cekirdege gomme
GUI_DIR       = user/gui
GUI_BUILD     = $(BUILD_DIR)/gui64
GUI_CFLAGS    = $(ULIB64_CFLAGS) -I$(GUI_DIR)
DYN64_DIR     = user/dyn64
DYN64_BUILD   = $(BUILD_DIR)/dyn64
DYN64_CFLAGS  = -m64 -ffreestanding -Os -Wall -Wextra -fno-builtin \
                -fno-stack-protector -fno-asynchronous-unwind-tables \
                -mno-red-zone -mno-sse -mno-sse2 -mno-mmx -fPIC -nostdlib -Iinclude
DYN64_LDFLAGS = -Wl,--hash-style=sysv -Wl,-z,now -Wl,-z,norelro \
                -Wl,-z,max-page-size=4096 -Wl,--build-id=none
DYN64_CXXFLAGS = $(filter-out -nostdlib,$(DYN64_CFLAGS)) -fno-exceptions -fno-rtti \
                 -fno-threadsafe-statics -fno-use-cxa-atexit -fno-unwind-tables
DYN64_SSE_CFLAGS = $(filter-out -mno-sse -mno-sse2 -mno-mmx,$(DYN64_CFLAGS)) -msse2
# Faz 3.5: SDK ornek uygulamasi (.char paket -> stage rootfs -> ISO/USB)
SDK_HELLO_PKG = build/sdk/wsdkhello-1.0.char
SDK_HELLO_ELF = build/sdk-root/boot/apps/wsdkhellodyn.elf
SDK_CPP_PKG   = build/sdk/wsdkhellocpp-1.0.char
SDK_CPP_ELF   = build/sdk-root/boot/apps/wsdkhellocppdyn.elf
SDK_DEP_PKG   = build/sdk/wsdkdep-1.0.char
SDK_DEP_ELF   = build/sdk-root/boot/apps/wsdkdepdyn.elf
SDK_BAD_PKG   = build/sdk/wsdkbad-1.0.char
# Lazy fixture GNU_HASH-only + -z lazy (ihracatsiz PIE yolu da test edilir).
DYN64_LAZY_LDFLAGS = -Wl,--hash-style=gnu -Wl,-z,lazy -Wl,-z,norelro \
                     -Wl,-z,max-page-size=4096 -Wl,--build-id=none
DYN64_LIBC_OBJS = $(DYN64_BUILD)/ulib64_pic.o $(DYN64_BUILD)/uclibc_pic.o \
                  $(DYN64_BUILD)/upthread64_pic.o $(DYN64_BUILD)/libchar64_ext.o \
                  $(DYN64_BUILD)/libposix_ext.o $(DYN64_BUILD)/regex64_pic.o \
                  $(DYN64_BUILD)/dyn_cpp.o
DYN64_LIBS    = $(DYN64_BUILD)/libhttps64.so $(DYN64_BUILD)/libflat64.so $(DYN64_BUILD)/libutil64.so $(DYN64_BUILD)/libc.so \
                $(DYN64_BUILD)/libdl.so $(DYN64_BUILD)/libextra.so \
                $(DYN64_BUILD)/libtls64.so $(DYN64_BUILD)/libm.so \
                $(DYN64_BUILD)/libcopy64.so $(DYN64_BUILD)/liblazy64.so \
                $(DYN64_BUILD)/libenv64.so $(DYN64_BUILD)/libenv64_alt.so \
                $(DYN64_BUILD)/libver64.so \
                $(DYN64_BUILD)/libpthread.so $(DYN64_BUILD)/librt.so
DYN64_APP     = $(DYN64_BUILD)/wdyn64.elf
DYN64_APP2    = $(DYN64_BUILD)/wcatdyn.elf
DYN64_APP3    = $(DYN64_BUILD)/wposixdyn.elf
DYN64_APP4    = $(DYN64_BUILD)/wtlsdyn.elf
DYN64_APP5    = $(DYN64_BUILD)/wmathdyn.elf
DYN64_APP6    = $(DYN64_BUILD)/wcopydyn.elf
DYN64_APP7    = $(DYN64_BUILD)/wlazydyn.elf
DYN64_APP8    = $(DYN64_BUILD)/wenvdyn.elf
DYN64_APP9    = $(DYN64_BUILD)/wverdyn.elf
DYN64_APP10   = $(DYN64_BUILD)/wdlclosedyn.elf
DYN64_APP11   = $(DYN64_BUILD)/wseddyn.elf
DYN64_APP12   = $(DYN64_BUILD)/wawkdyn.elf
DYN64_APP13   = $(DYN64_BUILD)/wtardyn.elf
DYN64_APP14   = $(DYN64_BUILD)/wgitdyn.elf
DYN64_APP15   = $(DYN64_BUILD)/wnanodyn.elf
DYN64_APP16   = $(DYN64_BUILD)/wgzipdyn.elf
DYN64_APP17   = $(DYN64_BUILD)/wconformdyn.elf
DYN64_APP18   = $(DYN64_BUILD)/wmulticoredyn.elf
DYN64_APP19   = $(DYN64_BUILD)/wargv64dyn.elf
DYN64_APP20   = $(DYN64_BUILD)/wpkg64dyn.elf
DYN64_APP21   = $(DYN64_BUILD)/wcurl64dyn.elf
DYN64_APP22   = $(DYN64_BUILD)/wostree64dyn.elf
DYN64_APP23   = $(DYN64_BUILD)/wflatpak64dyn.elf
DYN64_APP24   = $(DYN64_BUILD)/wbwrap64dyn.elf
DYN64_APP25   = $(DYN64_BUILD)/wdbus64dyn.elf
DYN64_APP26   = $(DYN64_BUILD)/wportal64dyn.elf
DYN64_APP27   = $(DYN64_BUILD)/wflathello64dyn.elf
DYN64_APP28   = $(DYN64_BUILD)/wflatx11dyn.elf
FLATPAK_FIXTURES = $(BUILD_DIR)/flatpak/platform.flatpak $(BUILD_DIR)/flatpak/hello.flatpak $(BUILD_DIR)/flatpak/hello-ed.flatpak $(BUILD_DIR)/flatpak/x11.flatpak $(BUILD_DIR)/flatpak/remote.flatpak $(BUILD_DIR)/flatpak/ostree-demo.txt $(BUILD_DIR)/flatpak/ostree-demo.sig $(BUILD_DIR)/flatpak/ostree-demo-bad.sig $(BUILD_DIR)/flatpak/ostree-ed-demo.sig $(BUILD_DIR)/flatpak/ostree-ed-demo-bad.sig $(BUILD_DIR)/flatpak/ostree-real.commit $(BUILD_DIR)/flatpak/ostree-real.commitmeta $(BUILD_DIR)/flatpak/ostree-real-bad.commitmeta $(BUILD_DIR)/flatpak/ostree-real.sig
DYN64_CORE_SRC_NAMES = wbox64 wecho64 wcat64 wls64 wps64 wsleep64 wkill64 wgrep64 wwc64
DYN64_CORE_ELFS = $(addprefix $(DYN64_BUILD)/,$(addsuffix dyn.elf,$(DYN64_CORE_SRC_NAMES)))
DYN64_CACHE   = $(DYN64_BUILD)/ld.so.cache
DYN64_ASSETS  = $(DYN64_LIBS) $(DYN64_APP) $(DYN64_APP2) $(DYN64_APP3) $(DYN64_APP4) $(DYN64_APP5) $(DYN64_APP6) $(DYN64_APP7) $(DYN64_APP8) $(DYN64_APP9) $(DYN64_APP10) $(DYN64_APP11) $(DYN64_APP12) $(DYN64_APP13) $(DYN64_APP14) $(DYN64_APP15) $(DYN64_APP16) $(DYN64_APP17) $(DYN64_APP18) $(DYN64_APP19) $(DYN64_APP20) $(DYN64_APP21) $(DYN64_APP22) $(DYN64_APP23) $(DYN64_APP24) $(DYN64_APP25) $(DYN64_APP26) $(DYN64_APP27) $(DYN64_APP28) $(DYN64_CORE_ELFS) $(DYN64_CACHE)
GUI_COMMON_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wl64_proto.o \
                  $(GUI_BUILD)/libwl64.o $(GUI_BUILD)/wm_core.o
GUI_COMP_OBJS = $(GUI_COMMON_OBJS) $(GUI_BUILD)/wlcomp64.o
GUI_I3_OBJS   = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wl64_proto.o \
                $(GUI_BUILD)/libwl64.o $(GUI_BUILD)/i3_core.o \
                $(GUI_BUILD)/i3_config.o $(GUI_BUILD)/x11_proto.o \
                $(GUI_BUILD)/gpucomp64.o $(GUI_BUILD)/i3comp64.o
GUI_DEMO_OBJS = $(GUI_COMMON_OBJS) $(GUI_BUILD)/wldemo64.o
GUI_TERM_OBJS = $(GUI_COMMON_OBJS) $(GUI_BUILD)/wlterm64.o
GUI_I3MSG_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wl64_proto.o \
                 $(GUI_BUILD)/libwl64.o $(GUI_BUILD)/i3msg64.o
GUI_I3EVENT_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wl64_proto.o \
                   $(GUI_BUILD)/libwl64.o $(GUI_BUILD)/i3event64.o
GUI_PAD_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wl64_proto.o \
               $(GUI_BUILD)/libwl64.o $(GUI_BUILD)/wlpad64.o
GUI_WSH_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wsh64.o $(GUI_BUILD)/wsh_parse.o
GUI_WECHO_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wecho64.o
GUI_WCAT_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wcat64.o
GUI_WBOX_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wbox64.o
GUI_X11TEST_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wl64_proto.o \
                   $(GUI_BUILD)/libwl64.o $(GUI_BUILD)/x11test64.o
GUI_WBENCH_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wl64_proto.o \
                  $(GUI_BUILD)/libwl64.o $(GUI_BUILD)/wbench64.o
GUI_LDSO_OBJS  = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/dyn64_core.o \
                 $(GUI_BUILD)/ldso64.o $(GUI_BUILD)/ldso64_jump.o \
                 $(GUI_BUILD)/ldso64_plt.o
GUI_WPTY_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wptytest64.o
GUI_WSHTEST_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wshtest64.o
GUI_WJOBTEST_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wjobtest64.o
GUI_COREUTIL_NAMES = wls64 wsleep64 wps64 wkill64 wgrep64 wwc64
GUI_COREUTIL_ELFS = $(addprefix $(GUI_BUILD)/,$(addsuffix .elf,$(GUI_COREUTIL_NAMES)))
GUI_BOOT_APPS = wlpad64 wsh64 wecho64 wcat64 wls64 wsleep64 wps64 wkill64 wgrep64 wwc64 wbox64 x11test64 wbench64 ldso64 wabi64
GUI_BOOT_APP_ELFS = $(addprefix $(GUI_BUILD)/,$(addsuffix .elf,$(GUI_BOOT_APPS)))
.PHONY: gui64-usb-assets
gui64-usb-assets: build/uefi64/BOOTX64.EFI $(GUI_BOOT_APP_ELFS) $(DYN64_ASSETS) $(FLATPAK_FIXTURES) $(SDK_HELLO_ELF) $(SDK_CPP_ELF) $(SDK_DEP_ELF) $(SDK_HELLO_PKG) $(SDK_DEP_PKG) $(SDK_BAD_PKG)
GUI_TRAY_OBJS = $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wl64_proto.o \
                $(GUI_BUILD)/libwl64.o $(GUI_BUILD)/wltray64.o
GUI_BLOBS     = $(GUI_BUILD)/i3comp64.blob $(GUI_BUILD)/wldemo64.blob \
                $(GUI_BUILD)/wlterm64.blob $(GUI_BUILD)/i3msg64.blob \
                $(GUI_BUILD)/i3event64.blob $(GUI_BUILD)/wsh64.blob \
                $(GUI_BUILD)/wecho64.blob $(GUI_BUILD)/wcat64.blob \
                $(GUI_BUILD)/wptytest64.blob \
                $(GUI_BUILD)/wshtest64.blob \
                $(GUI_BUILD)/wjobtest64.blob \
                $(GUI_BUILD)/wltray64.blob
$(GUI_BUILD)/%.o: $(GUI_DIR)/%.c include/user64/charos64.h include/user64/wl64.h \
                  $(GUI_DIR)/i3_core.h $(GUI_DIR)/i3_config.h $(wildcard $(GUI_DIR)/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(GUI_CFLAGS) -c $< -o $@
$(GUI_BUILD)/wlcomp64.elf: $(GUI_COMP_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_COMP_OBJS)
$(GUI_BUILD)/i3comp64.elf: $(GUI_I3_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_I3_OBJS)
$(GUI_BUILD)/wldemo64.elf: $(GUI_DEMO_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_DEMO_OBJS)
$(GUI_BUILD)/wlterm64.elf: $(GUI_TERM_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_TERM_OBJS)
$(GUI_BUILD)/i3msg64.elf: $(GUI_I3MSG_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_I3MSG_OBJS)
$(GUI_BUILD)/i3event64.elf: $(GUI_I3EVENT_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_I3EVENT_OBJS)
$(GUI_BUILD)/wlpad64.elf: $(GUI_PAD_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_PAD_OBJS)
$(GUI_BUILD)/wsh64.elf: $(GUI_WSH_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_WSH_OBJS)
$(GUI_BUILD)/wecho64.elf: $(GUI_WECHO_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_WECHO_OBJS)
$(GUI_BUILD)/wcat64.elf: $(GUI_WCAT_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_WCAT_OBJS)
$(GUI_BUILD)/wbox64.elf: $(GUI_WBOX_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_WBOX_OBJS)
$(GUI_BUILD)/x11test64.elf: $(GUI_X11TEST_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_X11TEST_OBJS)
$(GUI_BUILD)/wbench64.elf: $(GUI_WBENCH_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_WBENCH_OBJS)
$(GUI_BUILD)/wabi64.elf: $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wabi64.o $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/wabi64.o
# Faz 3.2: userland dinamik yukleyici (ldso64) + ortak ELF64 cekirdegi
$(GUI_BUILD)/dyn64_core.o: $(DYN64_DIR)/dyn64_core.c include/user64/charos64.h include/user64/dyn64.h
	@mkdir -p $(dir $@)
	$(CC) $(GUI_CFLAGS) -I$(DYN64_DIR) -c $< -o $@
$(GUI_BUILD)/ldso64.o: $(DYN64_DIR)/ldso64.c include/user64/charos64.h include/user64/dyn64.h
	@mkdir -p $(dir $@)
	$(CC) $(GUI_CFLAGS) -I$(DYN64_DIR) -c $< -o $@
$(GUI_BUILD)/ldso64_jump.o: $(DYN64_DIR)/ldso64_jump.S
	@mkdir -p $(dir $@)
	$(CC) -m64 -c $< -o $@
$(GUI_BUILD)/ldso64_plt.o: $(DYN64_DIR)/ldso64_plt.S
	@mkdir -p $(dir $@)
	$(CC) -m64 -c $< -o $@
$(GUI_BUILD)/ldso64.elf: $(GUI_LDSO_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_LDSO_OBJS)

# Faz 3.2/3.3: dinamik ELF64 paylasimli kutuphaneler + PIE test uygulamasi
$(DYN64_BUILD)/libutil64.so: $(DYN64_DIR)/libutil64.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libutil64.so $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/ulib64_pic.o: user/lib64/ulib64.c include/user64/charos64.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -c $< -o $@
$(DYN64_BUILD)/uclibc_pic.o: user/lib64/uclibc.c include/user64/charos64.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -c $< -o $@
$(DYN64_BUILD)/upthread_pic.o: user/lib64/upthread.c include/user64/charos64.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -c $< -o $@
$(DYN64_BUILD)/upthread64_pic.o: user/lib64/upthread64.c include/user64/charos64.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -c $< -o $@
$(DYN64_BUILD)/dyn_cpp.o: $(DYN64_DIR)/dyn_cpp.cpp include/user64/charos64.h
	@mkdir -p $(dir $@)
	$(CXX) $(DYN64_CXXFLAGS) -c $< -o $@
$(DYN64_BUILD)/libchar64_ext.o: $(DYN64_DIR)/libchar64_ext.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -c $< -o $@
$(DYN64_BUILD)/libposix_ext.o: $(DYN64_DIR)/libposix_ext.c include/user64/charos64.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -c $< -o $@
$(DYN64_BUILD)/regex64_pic.o: kernel/arch/x86_64/regex64.c include/arch/x86_64/longmode.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -c $< -o $@
$(DYN64_BUILD)/libc.so: $(DYN64_LIBC_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libc.so $(DYN64_LDFLAGS) \
		-o $@ $(DYN64_LIBC_OBJS)
$(DYN64_BUILD)/libtls64.so: $(DYN64_DIR)/libtls64.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libtls64.so $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/libhttps64.so: $(DYN64_DIR)/libhttps64.c include/user64/charos64.h include/user64/https64.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libhttps64.so $(DYN64_LDFLAGS) -L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_BUILD)/libflat64.so: $(DYN64_DIR)/libflat64.c include/user64/flat64.h include/user64/charos64.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libflat64.so $(DYN64_LDFLAGS) -L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_BUILD)/libm.so: $(DYN64_DIR)/libm.c include/user64/math.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_SSE_CFLAGS) -shared -Wl,-soname,libm.so $(DYN64_LDFLAGS) -L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_BUILD)/libcopy64.so: $(DYN64_DIR)/libcopy64.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libcopy64.so $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/liblazy64.so: $(DYN64_DIR)/liblazy64.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,liblazy64.so $(DYN64_LAZY_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/libenv64.so: $(DYN64_DIR)/libenv64.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libenv64.so $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/libenv64_alt.so: $(DYN64_DIR)/libenv64_alt.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libenv64.so $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/libver64.so: $(DYN64_DIR)/libver64.c $(DYN64_DIR)/libver64.map
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libver64.so \
		-Wl,--version-script,$(DYN64_DIR)/libver64.map $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/libpthread.so: $(DYN64_DIR)/libempty.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libpthread.so $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/librt.so: $(DYN64_DIR)/libempty.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,librt.so $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/libdl.so: $(DYN64_DIR)/libdl.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libdl.so $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_BUILD)/libextra.so: $(DYN64_DIR)/libextra.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -shared -Wl,-soname,libextra.so $(DYN64_LDFLAGS) -o $@ $<
$(DYN64_APP): $(DYN64_DIR)/wdyn64.c $(DYN64_BUILD)/libc.so $(DYN64_BUILD)/libdl.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -lc -ldl -o $@ $<
$(DYN64_APP2): $(DYN64_DIR)/wcatdyn.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -lc -o $@ $<
$(DYN64_APP3): $(DYN64_DIR)/wposixdyn.c $(DYN64_BUILD)/libc.so $(DYN64_BUILD)/libpthread.so $(DYN64_BUILD)/librt.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -lc -lpthread -lrt -o $@ $<
$(DYN64_BUILD)/core:
	@mkdir -p $@
$(DYN64_BUILD)/dyn_shim.o: $(DYN64_DIR)/dyn_shim.c
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -c $< -o $@
$(DYN64_BUILD)/core/%.o: user/gui/%.c include/user64/charos64.h user/gui/wutil.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -Iuser/gui -DCHAROS_DYN_PORT -D_start=legacy_start -c $< -o $@
$(DYN64_BUILD)/%dyn.elf: $(DYN64_BUILD)/core/%.o $(DYN64_BUILD)/dyn_shim.o $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -lc -o $@ $(DYN64_BUILD)/core/$*.o $(DYN64_BUILD)/dyn_shim.o
$(DYN64_APP4): $(DYN64_DIR)/wtlsdyn.c $(DYN64_BUILD)/libtls64.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -ltls64 -lc -o $@ $<
$(DYN64_APP5): $(DYN64_DIR)/wmathdyn.c $(DYN64_BUILD)/libm.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_SSE_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -lm -lc -o $@ $<
$(DYN64_BUILD)/wcopydyn.o: $(DYN64_DIR)/wcopydyn.c include/user64/charos64.h
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -fno-pic -fno-pie -c $< -o $@
$(DYN64_APP6): $(DYN64_BUILD)/wcopydyn.o $(DYN64_BUILD)/libcopy64.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $(DYN64_BUILD)/wcopydyn.o -lcopy64
$(DYN64_APP7): $(DYN64_DIR)/wlazydyn.c $(DYN64_BUILD)/liblazy64.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LAZY_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -llazy64 -lc
$(DYN64_APP8): $(DYN64_DIR)/wenvdyn.c $(DYN64_BUILD)/libenv64.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		$(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lenv64 -lc
$(DYN64_APP9): $(DYN64_DIR)/wverdyn.c $(DYN64_BUILD)/libver64.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lver64 -lc
$(DYN64_APP10): $(DYN64_DIR)/wdlclosedyn.c $(DYN64_BUILD)/libc.so $(DYN64_BUILD)/libdl.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc -ldl
$(DYN64_APP11): $(DYN64_DIR)/wsed.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP12): $(DYN64_DIR)/wawk.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP13): $(DYN64_DIR)/wtar.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP14): $(DYN64_DIR)/wgit.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP15): $(DYN64_DIR)/wnano.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP16): $(DYN64_DIR)/wgzip.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP17): $(DYN64_DIR)/wconformdyn.c $(DYN64_BUILD)/libtls64.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -ltls64 -lc
$(SDK_HELLO_ELF): sdk/examples/wsdkhello.c scripts/sdk64.py include/user64/charos64.h build/dyn64/libc.so
	python3 scripts/sdk64.py build --source sdk/examples/wsdkhello.c \
		--name wsdkhello --version 1.0 --app wsdkhellodyn.elf \
		--package $(SDK_HELLO_PKG) --stage build/sdk-root --depends wsdkdep>=1.0
	cp $(SDK_HELLO_PKG) build/sdk-root/boot/apps/$(notdir $(SDK_HELLO_PKG))
	cp etc/ssl/certs/ca.pem build/sdk-root/boot/apps/ca.pem
$(SDK_DEP_ELF): sdk/examples/wsdkdep.c scripts/sdk64.py include/user64/charos64.h build/dyn64/libc.so
	python3 scripts/sdk64.py build --source sdk/examples/wsdkdep.c \
		--name wsdkdep --version 1.0 --app wsdkdepdyn.elf \
		--package $(SDK_DEP_PKG) --stage build/sdk-root
	cp $(SDK_DEP_PKG) build/sdk-root/boot/apps/$(notdir $(SDK_DEP_PKG))
$(SDK_BAD_PKG): sdk/examples/wsdkdep.c scripts/sdk64.py include/user64/charos64.h build/dyn64/libc.so
	python3 scripts/sdk64.py build --source sdk/examples/wsdkdep.c \
		--name wsdkbad --version 1.0 --app wsdkbaddyn.elf \
		--package $(SDK_BAD_PKG) --stage build/sdk-bad-stage --corrupt-signature
	cp $(SDK_BAD_PKG) build/sdk-root/boot/apps/$(notdir $(SDK_BAD_PKG))
$(DYN64_APP18): $(DYN64_DIR)/wmulticore.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(SDK_CPP_ELF): sdk/examples/wsdkhellocpp.cpp scripts/sdk64.py include/user64/charos64.h build/dyn64/libc.so
	python3 scripts/sdk64.py build --source sdk/examples/wsdkhellocpp.cpp \
		--name wsdkhellocpp --version 1.0 --app wsdkhellocppdyn.elf \
		--package $(SDK_CPP_PKG) --stage build/sdk-root
$(DYN64_APP20): $(DYN64_DIR)/wpkg64.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP19): $(DYN64_DIR)/wargv64dyn.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP21): $(DYN64_DIR)/wcurl64dyn.c include/user64/https64.h $(DYN64_BUILD)/libhttps64.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lhttps64 -lc
$(DYN64_APP22): $(DYN64_DIR)/wostree64dyn.c $(DYN64_BUILD)/libflat64.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lflat64 -lc
$(DYN64_APP23): $(DYN64_DIR)/wflatpak64dyn.c include/user64/https64.h $(DYN64_BUILD)/libflat64.so $(DYN64_BUILD)/libhttps64.so $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lflat64 -lhttps64 -lc
$(DYN64_APP24): $(DYN64_DIR)/wbwrap64dyn.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP25): $(DYN64_DIR)/wdbus64dyn.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP26): $(DYN64_DIR)/wportal64dyn.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP27): $(DYN64_DIR)/wflathello64dyn.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(DYN64_APP28): $(DYN64_DIR)/wflatx11dyn.c $(DYN64_BUILD)/libc.so
	@mkdir -p $(dir $@)
	$(CC) $(DYN64_CFLAGS) -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld64.so.1 \
		-Wl,-rpath,/boot/apps $(DYN64_LDFLAGS) -Wl,--allow-shlib-undefined \
		-L$(DYN64_BUILD) -Wl,--no-as-needed -o $@ $< -lc
$(BUILD_DIR)/flatpak/platform.flatpak: scripts/mkflatpak64.py
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py platform
$(BUILD_DIR)/flatpak/hello.flatpak: scripts/mkflatpak64.py $(DYN64_APP27)
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py hello
$(BUILD_DIR)/flatpak/x11.flatpak: scripts/mkflatpak64.py $(DYN64_APP28)
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py x11
$(BUILD_DIR)/flatpak/remote.flatpak: scripts/mkflatpak64.py $(DYN64_APP27)
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py remote
$(BUILD_DIR)/flatpak/ostree-demo.txt: scripts/mkflatpak64.py tests/keys/flatpak-signing.json
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py ostree
$(BUILD_DIR)/flatpak/ostree-demo.sig: scripts/mkflatpak64.py tests/keys/flatpak-signing.json
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py ostree
$(BUILD_DIR)/flatpak/ostree-demo-bad.sig: scripts/mkflatpak64.py tests/keys/flatpak-signing.json
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py ostree
$(BUILD_DIR)/flatpak/ostree-ed-demo.sig: scripts/mkflatpak64.py tests/keys/flatpak-signing.json
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py ostree
$(BUILD_DIR)/flatpak/ostree-ed-demo-bad.sig: scripts/mkflatpak64.py tests/keys/flatpak-signing.json
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py ostree
$(BUILD_DIR)/flatpak/hello-ed.flatpak: scripts/mkflatpak64.py tests/keys/flatpak-signing.json $(DYN64_APP27)
	@mkdir -p $(dir $@)
	python3 scripts/mkflatpak64.py hello-ed
OSTREE_REAL_STAMP = $(BUILD_DIR)/flatpak/ostree-real.stamp
$(OSTREE_REAL_STAMP): scripts/mkostree64.py tests/keys/flatpak-signing.json
	@mkdir -p $(dir $@)
	python3 scripts/mkostree64.py
	@touch $@
$(BUILD_DIR)/flatpak/ostree-real.commit $(BUILD_DIR)/flatpak/ostree-real.commitmeta $(BUILD_DIR)/flatpak/ostree-real-bad.commitmeta $(BUILD_DIR)/flatpak/ostree-real.sig: $(OSTREE_REAL_STAMP)
	@test -f $@ || (python3 scripts/mkostree64.py && touch $(OSTREE_REAL_STAMP))
$(DYN64_CACHE): Makefile
	@mkdir -p $(dir $@)
	printf 'libhttps64.so /boot/apps/libhttps64.so\nlibflat64.so /boot/apps/libflat64.so\nlibutil64.so /boot/apps/libutil64.so\nlibc.so /boot/apps/libc.so\nlibdl.so /boot/apps/libdl.so\nlibextra.so /boot/apps/libextra.so\nlibtls64.so /boot/apps/libtls64.so\nlibm.so /boot/apps/libm.so\nlibcopy64.so /boot/apps/libcopy64.so\nliblazy64.so /boot/apps/liblazy64.so\nlibenv64.so /boot/apps/libenv64.so\nlibver64.so /boot/apps/libver64.so\nlibpthread.so /boot/apps/libpthread.so\nlibrt.so /boot/apps/librt.so\n' > $@
$(GUI_BUILD)/wptytest64.elf: $(GUI_WPTY_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_WPTY_OBJS)
$(GUI_BUILD)/wshtest64.elf: $(GUI_WSHTEST_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_WSHTEST_OBJS)
$(GUI_BUILD)/wjobtest64.elf: $(GUI_WJOBTEST_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_WJOBTEST_OBJS)
$(GUI_COREUTIL_ELFS): $(GUI_BUILD)/%.elf: $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/%.o $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(ULIB64_BUILD)/ulib64.o $(GUI_BUILD)/$*.o
$(GUI_BUILD)/wltray64.elf: $(GUI_TRAY_OBJS) $(GUI_DIR)/gui64.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T $(GUI_DIR)/gui64.ld -nostdlib -o $@ $(GUI_TRAY_OBJS)
$(GUI_BUILD)/wlcomp64.blob: $(GUI_BUILD)/wlcomp64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/i3comp64.blob: $(GUI_BUILD)/i3comp64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/wldemo64.blob: $(GUI_BUILD)/wldemo64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/wlterm64.blob: $(GUI_BUILD)/wlterm64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/i3msg64.blob: $(GUI_BUILD)/i3msg64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/i3event64.blob: $(GUI_BUILD)/i3event64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/wsh64.blob: $(GUI_BUILD)/wsh64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/wecho64.blob: $(GUI_BUILD)/wecho64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/wcat64.blob: $(GUI_BUILD)/wcat64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/wptytest64.blob: $(GUI_BUILD)/wptytest64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/wshtest64.blob: $(GUI_BUILD)/wshtest64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/wjobtest64.blob: $(GUI_BUILD)/wjobtest64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(GUI_BUILD)/wltray64.blob: $(GUI_BUILD)/wltray64.elf scripts/mkblob64.py
	python3 scripts/mkblob64.py $< $@
$(BUILD_DIR)/k64/gui64_blob.o: $(K64L_DIR)/gui64_blob.S $(GUI_BLOBS)
	@mkdir -p $(dir $@)
	$(AS) --64 $< -o $@

$(K64L_C_OBJS): $(BUILD_DIR)/k64/%.o: $(K64L_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(K64L_CFLAGS) -c $< -o $@
$(BUILD_DIR)/k64/seccomp_proc.o: kernel/process/seccomp.c include/process/seccomp.h include/core/verify.h
	@mkdir -p $(dir $@)
	$(CC) $(K64L_CFLAGS) -c $< -o $@

$(BUILD_DIR)/kernel64.elf: $(K64L_OBJS) linker64.ld
	$(LD) -m elf_x86_64 -pie --no-dynamic-linker -Bsymbolic -z notext -T linker64.ld -nostdlib -o $@ $(K64L_OBJS)
	@echo "64-bit kernel built: $@"
	@$(NM) $@ | grep -E " (_start64|kernel64_main|kernel64_end)$$" || true

# UEFI loader64 (MS ABI uygulaması) -> PE32+
UEFI64_BUILD  = $(BUILD_DIR)/uefi64
UEFI64_CFLAGS = $(UEFI_CFLAGS) -Iinclude -MMD -MP
$(UEFI64_BUILD)/loader64.o: boot/uefi/loader64.c boot/uefi/uefi.h include/arch/x86_64/k64boot.h
	@mkdir -p $(UEFI64_BUILD)
	$(CC) $(UEFI64_CFLAGS) -c $< -o $@
$(UEFI64_BUILD)/loader64_entry.o: boot/uefi/loader64_entry.S
	@mkdir -p $(UEFI64_BUILD)
	$(CC) -m64 -c $< -o $@
$(UEFI64_BUILD)/BOOTX64.EFI: $(UEFI64_BUILD)/loader64.o $(UEFI64_BUILD)/loader64_entry.o boot/uefi/link-pe.ld
	$(LD) -m i386pep -T boot/uefi/link-pe.ld --subsystem 10 --image-base 0 --nxcompat \
		-e efi_main -o $@ $(UEFI64_BUILD)/loader64.o $(UEFI64_BUILD)/loader64_entry.o
	@echo "64-bit UEFI loader: $@"

UEFI64_EFIBOOT = $(UEFI64_BUILD)/efiboot.img
UEFI64_CD      = $(BUILD_DIR)/charos64-uefi.iso
$(UEFI64_EFIBOOT): $(UEFI64_BUILD)/BOOTX64.EFI $(BUILD_DIR)/kernel64.elf
	@rm -f $@
	dd if=/dev/zero of=$@ bs=1024 count=2880 status=none
	export LC_ALL=C; set -e; \
	mformat -i $@ -t 80 -h 2 -s 36 ::; \
	mmd -i $@ ::/EFI; \
	mmd -i $@ ::/EFI/BOOT; \
	mmd -i $@ ::/boot; \
	mcopy -i $@ $(UEFI64_BUILD)/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI; \
	mcopy -i $@ $(BUILD_DIR)/kernel64.elf ::/boot/kernel64.elf
	@echo "EFIBOOT64 image: $@"
$(UEFI64_CD): $(UEFI64_EFIBOOT)
	xorriso -as mkisofs -o $@ -e efiboot.img -no-emul-boot \
		-V CHAROS64_UEFI $(UEFI64_BUILD) 2>/dev/null
	@echo "64-bit UEFI CD: $@"

uefi64-cd: $(UEFI64_CD)

# M3 takip: etkilesimli GUI modu (\boot\gui.mode iceren ayri ISO)
UEFI64_GUI_EFIBOOT = $(UEFI64_BUILD)/efiboot-gui.img
UEFI64_GUI_CD      = $(BUILD_DIR)/charos64-gui.iso
$(UEFI64_GUI_EFIBOOT): $(UEFI64_BUILD)/BOOTX64.EFI $(BUILD_DIR)/kernel64.elf $(GUI_DIR)/i3.conf $(GUI_DIR)/i3.d/10-charos.conf $(GUI_BOOT_APP_ELFS) $(DYN64_ASSETS) $(SDK_HELLO_ELF) $(SDK_CPP_ELF) $(SDK_DEP_ELF) $(SDK_HELLO_PKG) $(SDK_DEP_PKG) $(SDK_BAD_PKG) $(FLATPAK_FIXTURES) etc/flatpak/trusted-keys etc/ssl/certs/ca.pem tests/certs/ec-ca.crt tests/certs/p384-ca.crt tests/certs/crl-server.pem tests/certs/p521-ca.crt tests/certs/ed448-ca.crt tests/certs/crl-delta.pem tests/certs/crl-delta-bundle.pem
	@rm -f $@
	dd if=/dev/zero of=$@ bs=1024 count=2880 status=none
	export LC_ALL=C; set -e; \
	mformat -i $@ -t 80 -h 2 -s 36 ::; \
	mmd -i $@ ::/EFI; \
	mmd -i $@ ::/EFI/BOOT; \
	mmd -i $@ ::/boot; \
	mmd -i $@ ::/boot/i3.d; \
	mmd -i $@ ::/boot/apps; \
	mcopy -i $@ $(UEFI64_BUILD)/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI; \
	mcopy -i $@ $(BUILD_DIR)/kernel64.elf ::/boot/kernel64.elf; \
	mcopy -i $@ $(GUI_DIR)/i3.conf ::/boot/i3.conf; \
	mcopy -i $@ $(GUI_DIR)/i3.d/10-charos.conf ::/boot/i3.d/10-charos.conf; \
	for a in $(GUI_BOOT_APPS); do mcopy -i $@ $(GUI_BUILD)/$$a.elf ::/boot/apps/$$a; done; \
	for f in $(DYN64_LIBS) $(DYN64_APP) $(DYN64_APP2) $(DYN64_APP3) $(DYN64_APP4) $(DYN64_APP5) $(DYN64_APP6) $(DYN64_APP7) $(DYN64_APP8) $(DYN64_APP9) $(DYN64_APP10) $(DYN64_APP11) $(DYN64_APP12) $(DYN64_APP13) $(DYN64_APP14) $(DYN64_APP15) $(DYN64_APP16) $(DYN64_APP17) $(DYN64_APP18) $(DYN64_APP19) $(DYN64_APP20) $(DYN64_APP21) $(DYN64_APP22) $(DYN64_APP23) $(DYN64_APP24) $(DYN64_APP25) $(DYN64_APP26) $(DYN64_APP27) $(DYN64_APP28) $(DYN64_CORE_ELFS) $(DYN64_CACHE); do mcopy -i $@ $$f ::/boot/apps/$$(basename $$f); done; \
	mcopy -i $@ $(SDK_HELLO_ELF) ::/boot/apps/$(notdir $(SDK_HELLO_ELF)); \
	mcopy -i $@ $(SDK_CPP_ELF) ::/boot/apps/$(notdir $(SDK_CPP_ELF)); \
	mcopy -i $@ $(SDK_HELLO_PKG) ::/boot/apps/$(notdir $(SDK_HELLO_PKG)); \
	mcopy -i $@ $(SDK_DEP_ELF) ::/boot/apps/$(notdir $(SDK_DEP_ELF)); \
	mcopy -i $@ $(SDK_DEP_PKG) ::/boot/apps/$(notdir $(SDK_DEP_PKG)); \
	mcopy -i $@ $(SDK_BAD_PKG) ::/boot/apps/$(notdir $(SDK_BAD_PKG)); \
	mcopy -i $@ etc/ssl/certs/ca.pem ::/boot/apps/ca.pem; \
	mcopy -i $@ tests/certs/ec-ca.crt ::/boot/apps/ec-ca.pem; \
	mcopy -i $@ tests/certs/p384-ca.crt ::/boot/apps/p384-ca.pem; \
	mcopy -i $@ tests/certs/crl-server.pem ::/boot/apps/test-crl.pem; \
	mcopy -i $@ tests/certs/crl-delta.pem ::/boot/apps/test-crl-delta.pem; \
	mcopy -i $@ tests/certs/crl-delta-bundle.pem ::/boot/apps/test-crl-delta-bundle.pem; \
	mcopy -i $@ tests/certs/p521-ca.crt ::/boot/apps/p521-ca.pem; \
	mcopy -i $@ tests/certs/ed448-ca.crt ::/boot/apps/ed448-ca.pem; \
	mcopy -i $@ etc/flatpak/trusted-keys ::/boot/apps/trusted-keys; \
	for f in $(FLATPAK_FIXTURES); do mcopy -i $@ $$f ::/boot/apps/$$(basename $$f); done; \
	printf 'interactive\n' > $(UEFI64_BUILD)/gui.mode; \
	mcopy -i $@ $(UEFI64_BUILD)/gui.mode ::/boot/gui.mode
	@echo "EFIBOOT64 GUI image: $@"
$(UEFI64_GUI_CD): $(UEFI64_GUI_EFIBOOT)
	xorriso -as mkisofs -o $@ -e efiboot-gui.img -no-emul-boot \
		-V CHAROS64_GUI $(UEFI64_BUILD) 2>/dev/null
	@echo "64-bit UEFI GUI CD: $@"

uefi64-gui-cd: $(UEFI64_GUI_CD)

# 64-bit erken çekirdek UEFI boot testi (loader64 + kernel64.elf, OVMF)
OVMF64_CODE ?= /usr/share/edk2/x64/OVMF_CODE_4M.fd
OVMF64_VARS ?= /usr/share/edk2/x64/OVMF_VARS_4M.fd
QEMU64 ?= qemu-system-x86_64
run-uefi64: $(UEFI64_CD)
	@cp -f $(OVMF64_VARS) /tmp/OVMF_VARS64.fd
	@rm -f uefi64.log
	@timeout 30 $(QEMU64) -enable-kvm -cpu host -m 512M -smp 2 \
		-drive if=pflash,format=raw,readonly=on,file=$(OVMF64_CODE) \
		-drive if=pflash,format=raw,file=/tmp/OVMF_VARS64.fd \
		-cdrom $(UEFI64_CD) -serial file:uefi64.log -display none -no-reboot 2>/dev/null; true
	@echo "K64 PASS: $$(grep -c '\[PASS\]' uefi64.log)"
	@grep -q 'ALL TESTS PASS' uefi64.log && echo "64-bit kernel boot: OK" || (echo "64-bit kernel boot: FAIL"; exit 1)

# M3 takip: etkilesimli 64-bit GUI (grafik pencere; kapatmak icin QEMU penceresini kapat)
QEMU64_DISPLAY ?= gtk
run-uefi64-gui: $(UEFI64_GUI_CD)
	@cp -f $(OVMF64_VARS) /tmp/OVMF_VARS64-gui.fd
	@rm -f uefi64-gui.log
	@echo "charOS-64 i3 masaustu baslatiliyor (display=$(QEMU64_DISPLAY)); Super+Return terminal, Super+d launcher, Super+1..0 workspace, Super+j/k/l/; focus, Super+Shift+q kapat"
	@$(QEMU64) -enable-kvm -cpu host -m 512M -smp 2 \
		-drive if=pflash,format=raw,readonly=on,file=$(OVMF64_CODE) \
		-drive if=pflash,format=raw,file=/tmp/OVMF_VARS64-gui.fd \
		-cdrom $(UEFI64_GUI_CD) -serial file:uefi64-gui.log \
		-display $(QEMU64_DISPLAY) -no-reboot

# i3 4.25-charOS masaustu testleri (VirtualBox + QEMU/QMP)
vbox-i3-test:
	python3 scripts/vbox_i3_test.py

qmp-i3-test:
	python3 scripts/i3_qmp_test.py

i3cfg-qmp-test:
	python3 scripts/i3_config_qmp_test.py

# M3 takip: fiziksel USB GUI imaji (gui.mode) + QEMU USB boot QMP dogrulamasi
run-usb-gui:
	./scripts/build_and_vm64.sh --gui

# UEFI boot testi (OVMF, IDE uefi.img): ~60sn, seri loga bak
# 26A: -cpu max (x2APIC testi için), e1000 + virtio-blk test diski
run-uefi: $(UEFI_CD) $(HD_IMG)
	@rm -f uefi.log
	@timeout 120 qemu-system-x86_64 -no-reboot -cpu max -bios /usr/share/edk2/x64/OVMF.4m.fd -cdrom $(UEFI_CD) -smp 2 -m 128M -device e1000 $(QEMU_DRIVE) -serial file:uefi.log -display none 2>/dev/null; true
	@echo "PASS: $$(grep -c '\[PASS\]' uefi.log)"
	@grep '\[FAIL\]' uefi.log || echo "FAIL: none"

# 27A: UEFI + USB-HID + NVMe tam testi (~200sn)
run-uefi-nvme: $(UEFI_CD) $(HD_IMG) $(NVME_IMG)
	@rm -f uefi-nvme.log
	@timeout 200 qemu-system-x86_64 -no-reboot -cpu max -bios /usr/share/edk2/x64/OVMF.4m.fd -cdrom $(UEFI_CD) -smp 2 -m 512M -device qemu-xhci -device usb-kbd -device usb-mouse -device e1000 $(QEMU_DRIVE) $(QEMU_NVME) -serial file:uefi-nvme.log -display none 2>/dev/null; true
	@echo "PASS: $$(grep -c '\[PASS\]' uefi-nvme.log)"
	@grep '\[FAIL\]' uefi-nvme.log || echo "FAIL: none"

# 13G: virtio-blk test diski (32MB, BİR KEZ oluşur; kökte durur,
# make clean yalnızca build/'i siler, bu disk korunur -> kalıcılık için)
HD_IMG = hd.img
# 27A: NVMe test diski (64MB). QEMU legacy `drive=` tek NS (nsid 1) kurar.
# 27C: sfdisk GPT damgası (LBA2048'den charOS bölümü; yedek GPT sondadır).
# 27B selftest son-100 LBA'yı kullanır (yedek GPT'yi ezmez).
NVME_IMG = nvme.img
CHAROS_GUID = A1B2C3D4-E5F6-4A7B-8C9D-E0F1A2B3C4D5
$(NVME_IMG):
	@if [ ! -f $@ ]; then qemu-img create -f raw $@ 64M; printf 'label: gpt\nstart=2048, type=$(CHAROS_GUID), name="charOS"\n' | sfdisk $@; fi
# GPT damgasını yenile (mevcut imajı SİLER + yeniden kurar)
nvme-gpt:
	@rm -f $(NVME_IMG)
	@$(MAKE) $(NVME_IMG)
QEMU_NVME = -drive file=$(NVME_IMG),format=raw,if=none,id=nvm -device nvme,serial=deadbeef,drive=nvm
# 21B: x2APIC, default qemu32 CPU'da kapalıdır; -cpu max ile açılır.
QEMU_CPU = max
QEMU_CFLAGS = -cpu $(QEMU_CPU)
$(HD_IMG):
	@if [ ! -f $@ ]; then qemu-img create -f raw $@ 32M; fi

# Tam test paketi (headless, diskli): ~220sn koşar, PASS/FAIL özeti basar
test-full: $(ISO_FILE) $(HD_IMG)
	@rm -f /tmp/charos_test.log
	@timeout 300 qemu-system-i386 $(QEMU_CFLAGS) -cdrom $(ISO_FILE) -smp 2 -m 128M -device e1000 $(QEMU_DRIVE) -serial file:/tmp/charos_test.log -display none >/dev/null 2>&1; true
	@echo "PASS: $$(grep -c '\[PASS\]' /tmp/charos_test.log)"
	@grep '\[FAIL\]' /tmp/charos_test.log || echo "FAIL: none"

# Run in QEMU - direkt çalıştır (spec ile aynı)
# QEMU default display'i kullanır (Arch'ta gtk/sdl, container'da none)
# Pencere açılır ve kernel banner'da halt'ta kalır - kapatana kadar bekler (donma değil)
QEMU_DRIVE = -drive file=$(HD_IMG),format=raw,if=none,id=hd0 -device virtio-blk-pci-transitional,drive=hd0
run-iso: $(ISO_FILE) $(HD_IMG)
	qemu-system-i386 $(QEMU_CFLAGS) -cdrom $(ISO_FILE) -smp 2 -m 128M -device e1000 $(QEMU_DRIVE) -serial file:serial.log

# Headless test (CI) - otomatik 6sn sonra kapat ve serial.log göster (klavye timeout için)
run-iso-headless: $(ISO_FILE) $(HD_IMG)
	@rm -f serial.log
	@timeout 7 qemu-system-i386 $(QEMU_CFLAGS) -cdrom $(ISO_FILE) -smp 2 -m 128M -device e1000 $(QEMU_DRIVE) -serial file:serial.log -display none 2>&1 & pid=$$!; sleep 6; kill $$pid 2>/dev/null; wait $$pid 2>/dev/null; echo "=== serial.log ==="; cat serial.log || echo "(empty)"

# Direct kernel boot test (without GRUB)
run-kernel: $(KERNEL_ELF)
	@rm -f serial.log
	@timeout 4 qemu-system-i386 -kernel $(KERNEL_ELF) -smp 2 -m 128M -serial file:serial.log -display none 2>&1 & pid=$$!; sleep 3; kill $$pid 2>/dev/null; wait $$pid 2>/dev/null; echo "=== serial.log ==="; cat serial.log || echo "(empty)"

# Debug with GDB
debug: $(ISO_FILE) $(HD_IMG)
	qemu-system-i386 -cdrom $(ISO_FILE) -smp 2 -m 128M -device e1000 $(QEMU_DRIVE) -serial file:serial.log -s -S

# Üretilen header bağımlılıkları (.d): ilk derlemede yoktur, sessiz geçilir.
-include $(KERNEL_OBJS:.o=.d)
-include $(BUILD_DIR)/userprog.d $(BUILD_DIR)/exec_test.d $(BUILD_DIR)/sh.d
# 64-bit, lib64/GUI ve UEFI64 nesneleri icin otomatik header bagimliliklari
-include $(wildcard $(K64L_C_OBJS:.o=.d) $(ULIB64_OBJS:.o=.d) $(GUI_BUILD)/*.d $(UEFI64_BUILD)/loader64.d)

# Tüm host testleri (tek giriş noktası). Bir test başarısızsa make durur.
HOST_TESTS = test-chfs test-diskfs test-pipe test-string test-vfscore test-signal test-eintr test-chfsvfs test-swap32 \
             test-cap22 test-sandbox23 test-verify24 test-trace25 test-prof26 \
             test-version27 test-selftest28 test-doc29 test-abi30 test-power31 \
             test-thermal32 test-usbdesc33 test-pcibar34 test-raster35 \
             test-audio36 test-auth37 \
             test-mem64 test-smp64 test-uefi64 test-swap64 test-heap64 \
             test-sec64 test-auth64 test-vfs64 test-fs64 test-pkg64 test-init64 \
             test-net64 test-wifi64 test-usb64 test-audio64 test-gpu64 \
             test-power64 test-sensor64 test-fsadv64 test-libc64 test-elf64 \
             test-link64 test-user64 test-wserver64 test-de64 test-lsm test-seccomp test-krand test-aslr test-diskfsvfs test-socket test-pae test-wlcomp64 test-gpucomp64 test-dyn64 test-i3core test-i3config test-wshparse test-x11proto

check-all: $(HOST_TESTS)
	@echo "check-all: TUM host testleri gecti"

# Tek doğrulama girişi: çekirdek derleme + 64-bit derleme kontrolü + tüm host
# testleri. ISO/disk imajı paketleme (grub/xorriso) bu hedefin dışındadır.
check: $(KERNEL_BIN)
	@$(MAKE) check64
	@$(MAKE) check-all

# Clean
clean:
	rm -rf $(BUILD_DIR)

# Kaynaktan tam doğrulamalı derleme (bayat artifakt şüphesinde kullan)
rebuild: clean all

# 32A-32J: 64-bit bellek agaci derleme kontrolu (32-bit kurallara dokunmaz)
K64_DIR = kernel/arch/x86_64
K64_SRCS = $(K64_DIR)/paging64.c \
           $(K64_DIR)/longmode.c \
           $(K64_DIR)/kernel64.c \
           $(K64_DIR)/idt64.c \
           $(K64_DIR)/gdt64.c \
           $(K64_DIR)/apic64.c \
           $(K64_DIR)/protect64.c \
           $(K64_DIR)/pmm64.c \
           $(K64_DIR)/slab64.c \
           $(K64_DIR)/demand64.c \
           $(K64_DIR)/cow64.c \
           $(K64_DIR)/kaslr64.c \
           $(K64_DIR)/percpu_pt.c \
           $(K64_DIR)/huge64.c \
           $(K64_DIR)/swap64.c \
           $(K64_DIR)/pressure64.c \
           $(K64_DIR)/smp64.c \
           $(K64_DIR)/aptramp64.c \
           $(K64_DIR)/lapic_timer64.c \
           $(K64_DIR)/tlb64.c \
           $(K64_DIR)/workqueue64.c \
           $(K64_DIR)/affinity64.c \
           $(K64_DIR)/numa64.c \
           $(K64_DIR)/rcu64.c \
           $(K64_DIR)/lfalloc64.c \
           $(K64_DIR)/acpi64.c \
           $(K64_DIR)/gop64.c \
           $(K64_DIR)/nvram64.c \
           $(K64_DIR)/shim64.c \
           $(K64_DIR)/runtime64.c \
           $(K64_DIR)/var64.c \
           $(K64_DIR)/zone64.c \
           $(K64_DIR)/buddy64.c \
           $(K64_DIR)/reclaim64.c \
           $(K64_DIR)/oom64.c \
           $(K64_DIR)/notify64.c \
           $(K64_DIR)/balloon64.c \
           $(K64_DIR)/ksm64.c \
           $(K64_DIR)/hugeswap64.c \
           $(K64_DIR)/memtest64.c \
           $(K64_DIR)/cachecolor64.c \
           $(K64_DIR)/profile64.c \
           $(K64_DIR)/leak64.c \
           $(K64_DIR)/kasan64.c \
           $(K64_DIR)/guard64.c \
           $(K64_DIR)/align64.c \
           $(K64_DIR)/arena64.c \
           $(K64_DIR)/jem64.c \
           $(K64_DIR)/aslr64.c \
           $(K64_DIR)/nx64.c \
           $(K64_DIR)/scanary64.c \
           $(K64_DIR)/seccomp64.c \
           $(K64_DIR)/capaudit64.c \
           $(K64_DIR)/selinux64.c \
           $(K64_DIR)/apparmor64.c \
           $(K64_DIR)/userns64.c \
           $(K64_DIR)/modsign64.c \
           $(K64_DIR)/passwd64.c \
           $(K64_DIR)/pam64.c \
           $(K64_DIR)/pammod64.c \
           $(K64_DIR)/sudo64.c \
           $(K64_DIR)/capv364.c \
           $(K64_DIR)/auditlog64.c \
           $(K64_DIR)/group64.c \
           $(K64_DIR)/selinuxctx64.c \
           $(K64_DIR)/privdrop64.c \
           $(K64_DIR)/vfsops64.c \
           $(K64_DIR)/dentry64.c \
           $(K64_DIR)/mountns64.c \
           $(K64_DIR)/symhard64.c \
           $(K64_DIR)/flock64.c \
           $(K64_DIR)/inotify64.c \
           $(K64_DIR)/poll64.c \
           $(K64_DIR)/ioctl64.c \
           $(K64_DIR)/tmpfs64.c \
           $(K64_DIR)/ext2_64.c \
           $(K64_DIR)/journal64.c \
           $(K64_DIR)/fsync64.c \
           $(K64_DIR)/xattr64.c \
           $(K64_DIR)/acl64.c \
           $(K64_DIR)/quota64.c \
           $(K64_DIR)/fsck64.c \
           $(K64_DIR)/snap64.c \
           $(K64_DIR)/fuse64.c \
           $(K64_DIR)/charpkg64.c \
           $(K64_DIR)/repo64.c \
           $(K64_DIR)/depsolve64.c \
           $(K64_DIR)/sign64.c \
           $(K64_DIR)/txn64.c \
           $(K64_DIR)/upgrade64.c \
           $(K64_DIR)/mirror64.c \
           $(K64_DIR)/flatpak64.c \
           $(K64_DIR)/manifest64.c \
           $(K64_DIR)/ipstack64.c \
           $(K64_DIR)/arpndp64.c \
           $(K64_DIR)/cubic64.c \
           $(K64_DIR)/udp64.c \
           $(K64_DIR)/dhcp64.c \
           $(K64_DIR)/dns64.c \
           $(K64_DIR)/tls64.c \
           $(K64_DIR)/slaac64.c \
           $(K64_DIR)/netfilter64.c \
           $(K64_DIR)/uas64.c \
           $(K64_DIR)/usbaudio64.c \
           $(K64_DIR)/uvc64.c \
           $(K64_DIR)/hubpower64.c \
           $(K64_DIR)/msi64.c \
           $(K64_DIR)/usbip64.c \
           $(K64_DIR)/hidparse64.c \
           $(K64_DIR)/virthid64.c \
           $(K64_DIR)/usbdevfs64.c \
           $(K64_DIR)/hdacodec64.c \
           $(K64_DIR)/alsa64.c \
           $(K64_DIR)/mixer64.c \
           $(K64_DIR)/pulse64.c \
           $(K64_DIR)/jack64.c \
           $(K64_DIR)/btaudio64.c \
           $(K64_DIR)/src64.c \
           $(K64_DIR)/lowlat64.c \
           $(K64_DIR)/sndtest64.c \
           $(K64_DIR)/media64.c \
           $(K64_DIR)/prelink64.c \
           $(K64_DIR)/ldpath64.c \
           $(K64_DIR)/nss64.c \
           $(K64_DIR)/iconvprov64.c \
           $(K64_DIR)/cryptoprov64.c \
           $(K64_DIR)/plugin64.c \
           $(K64_DIR)/hotplug64.c \
           $(K64_DIR)/selftest64.c \
           $(K64_DIR)/linktest64.c \
           $(K64_DIR)/shell64.c \
           $(K64_DIR)/coreutils64.c \
           $(K64_DIR)/busybox64.c \
           $(K64_DIR)/textutils64.c \
           $(K64_DIR)/sshclient64.c \
           $(K64_DIR)/gitclient64.c \
           $(K64_DIR)/make64.c \
           $(K64_DIR)/python64.c \
           $(K64_DIR)/node64.c \
           $(K64_DIR)/wayland64.c \
           $(K64_DIR)/xcompat64.c \
           $(K64_DIR)/inputv264.c \
           $(K64_DIR)/outputv264.c \
           $(K64_DIR)/virtkey64.c \
           $(K64_DIR)/screenshare64.c \
           $(K64_DIR)/remote64.c \
           $(K64_DIR)/secctx64.c \
           $(K64_DIR)/lowlatpath64.c \
           $(K64_DIR)/panel64.c \
           $(K64_DIR)/wmde64.c \
           $(K64_DIR)/settings64.c \
           $(K64_DIR)/theme64.c \
           $(K64_DIR)/fileman64.c \
           $(K64_DIR)/launcher64.c \
           $(K64_DIR)/notifyd64.c \
           $(K64_DIR)/taskbar64.c \
           $(K64_DIR)/ctxmenu64.c \
           $(K64_DIR)/elfparse64.c \
           $(K64_DIR)/progheader64.c \
           $(K64_DIR)/dynlink64.c \
           $(K64_DIR)/soload64.c \
           $(K64_DIR)/aslruser64.c \
           $(K64_DIR)/rpath64.c \
           $(K64_DIR)/delayload64.c \
           $(K64_DIR)/symver64.c \
           $(K64_DIR)/dlopen64.c \
           $(K64_DIR)/gallium64.c \
           $(K64_DIR)/kms64.c \
           $(K64_DIR)/vk64.c \
           $(K64_DIR)/gles64.c \
           $(K64_DIR)/vram64.c \
           $(K64_DIR)/glcomp64.c \
           $(K64_DIR)/sched64.c \
           $(K64_DIR)/compute64.c \
           $(K64_DIR)/vaapi64.c \
           $(K64_DIR)/btrfs64.c \
           $(K64_DIR)/zfs64.c \
           $(K64_DIR)/sshfs64.c \
           $(K64_DIR)/nfsclient64.c \
           $(K64_DIR)/nfsserver64.c \
           $(K64_DIR)/smb64.c \
           $(K64_DIR)/luks64.c \
           $(K64_DIR)/overlay64.c \
           $(K64_DIR)/encfs64.c \
           $(K64_DIR)/acpiparse64.c \
           $(K64_DIR)/s364.c \
           $(K64_DIR)/s464.c \
           $(K64_DIR)/cpufreq64.c \
           $(K64_DIR)/cpuidle64.c \
           $(K64_DIR)/powerbtn64.c \
           $(K64_DIR)/battery64.c \
           $(K64_DIR)/thermal64.c \
           $(K64_DIR)/wol64.c \
           $(K64_DIR)/hwmon64.c \
           $(K64_DIR)/cputemp64.c \
           $(K64_DIR)/fan64.c \
           $(K64_DIR)/battstat64.c \
           $(K64_DIR)/sysmon64.c \
           $(K64_DIR)/prom64.c \
           $(K64_DIR)/smart64.c \
           $(K64_DIR)/logrotate64.c \
           $(K64_DIR)/health64.c \
           $(K64_DIR)/musl64.c \
           $(K64_DIR)/pthread64.c \
           $(K64_DIR)/dnsresolv64.c \
           $(K64_DIR)/stdio64.c \
           $(K64_DIR)/locale64.c \
           $(K64_DIR)/tz64.c \
           $(K64_DIR)/iconv64.c \
           $(K64_DIR)/regex64.c \
           $(K64_DIR)/math64.c \
           $(K64_DIR)/rtlprobe64.c \
           $(K64_DIR)/fwload64.c \
           $(K64_DIR)/mac11_64.c \
           $(K64_DIR)/wpa364.c \
           $(K64_DIR)/scan64.c \
           $(K64_DIR)/powersave64.c \
           $(K64_DIR)/apmode64.c \
           $(K64_DIR)/mesh64.c \
           $(K64_DIR)/drvtest64.c \
           $(K64_DIR)/init64.c \
           $(K64_DIR)/unit64.c \
           $(K64_DIR)/sockact64.c \
           $(K64_DIR)/journald64.c \
           $(K64_DIR)/loginctl64.c \
           $(K64_DIR)/cgroup64.c \
           $(K64_DIR)/timer64.c \
           $(K64_DIR)/boottarget64.c \
           $(K64_DIR)/rescue64.c
K64_CFLAGS = -m64 -ffreestanding -O2 -Wall -Wextra -Iinclude \
             -iquote boot/uefi -fno-stack-protector -fno-pic -fno-pie
check64:
	@for f in $(K64_SRCS); do \
		$(CC) $(K64_CFLAGS) -c $$f -o /tmp/check64_$$(basename $$f .c).o || exit 1; \
	done
	@$(AS) --64 boot/x86_64/boot64.s -o /tmp/check64_boot64.o
	@$(AS) --64 boot/x86_64/aptramp64.s -o /tmp/check64_aptramp64.o
	@$(CC) -m64 -c boot/uefi/elf64.c -o /tmp/check64_elf64.o -Iboot/uefi
	@$(CC) -m64 -ffreestanding -O2 -Wall -Wextra -c boot/uefi/elf64load.c -o /tmp/check64_elf64load.o -Iboot/uefi
	@$(CC) -m64 -ffreestanding -O2 -Wall -Wextra -c boot/uefi/cleanup64.c -o /tmp/check64_cleanup64.o -Iboot/uefi
	@echo "check64: OK ($$(echo $(K64_SRCS) | wc -w) C + boot64.s + aptramp64.s + elf64.c + elf64load.c + cleanup64.c)"

# 32J: host bellek testi (-iquote sart; duz -I kernel string.h'i gölgeler)
test-mem64:
	$(CC) -iquote include $(K64_DIR)/pmm64.c $(K64_DIR)/slab64.c \
		$(K64_DIR)/demand64.c $(K64_DIR)/cow64.c $(K64_DIR)/kaslr64.c \
		$(K64_DIR)/percpu_pt.c $(K64_DIR)/huge64.c $(K64_DIR)/swap64.c \
		$(K64_DIR)/pressure64.c tests/host/test_mem64.c -o /tmp/test_mem64
	/tmp/test_mem64

# 33J: host SMP testi (AP blob linklenir, yalniz okunur)
test-smp64:
	$(AS) --64 boot/x86_64/aptramp64.s -o /tmp/aptramp64_test.o
	$(CC) -iquote include $(K64_DIR)/smp64.c $(K64_DIR)/aptramp64.c \
		$(K64_DIR)/lapic_timer64.c $(K64_DIR)/tlb64.c \
		$(K64_DIR)/workqueue64.c $(K64_DIR)/affinity64.c \
		$(K64_DIR)/numa64.c $(K64_DIR)/rcu64.c $(K64_DIR)/lfalloc64.c \
		tests/host/test_smp64.c /tmp/aptramp64_test.o -no-pie -o /tmp/test_smp64
	/tmp/test_smp64

# 34J: host UEFI testi
test-uefi64:
	$(CC) -iquote include -iquote boot/uefi $(K64_DIR)/acpi64.c \
		$(K64_DIR)/gop64.c $(K64_DIR)/nvram64.c $(K64_DIR)/shim64.c \
		$(K64_DIR)/runtime64.c $(K64_DIR)/var64.c boot/uefi/elf64.c \
		boot/uefi/elf64load.c boot/uefi/cleanup64.c \
		tests/host/test_uefi64.c -o /tmp/test_uefi64
	/tmp/test_uefi64

# 34H: 64-bit ISO UEFI boot dogrulama (El Torito icerigi + boyutlar)
iso64-check: $(UEFI_CD)
	export LC_ALL=C; \
	mdir -i $(UEFI_EFIBOOT) ::/EFI/BOOT/BOOTX64.EFI; \
	mdir -i $(UEFI_EFIBOOT) ::/boot/kernel.bin
	@echo "iso64-check: OK ($$(stat -c%s $(UEFI_CD)) bayt ISO)"

# 35J: host swap/PMM testi
test-swap64:
	$(CC) -iquote include $(K64_DIR)/pmm64.c $(K64_DIR)/swap64.c \
		$(K64_DIR)/cow64.c $(K64_DIR)/pressure64.c $(K64_DIR)/zone64.c \
		$(K64_DIR)/buddy64.c $(K64_DIR)/reclaim64.c $(K64_DIR)/oom64.c \
		$(K64_DIR)/notify64.c $(K64_DIR)/balloon64.c $(K64_DIR)/ksm64.c \
		$(K64_DIR)/hugeswap64.c $(K64_DIR)/memtest64.c \
		tests/host/test_swap64.c -o /tmp/test_swap64
	/tmp/test_swap64

# 36J: host heap testi
test-heap64:
	$(CC) -iquote include $(K64_DIR)/pmm64.c $(K64_DIR)/slab64.c \
		$(K64_DIR)/cachecolor64.c $(K64_DIR)/profile64.c \
		$(K64_DIR)/leak64.c $(K64_DIR)/kasan64.c $(K64_DIR)/guard64.c \
		$(K64_DIR)/align64.c $(K64_DIR)/arena64.c $(K64_DIR)/jem64.c \
		tests/host/test_heap64.c -o /tmp/test_heap64
	/tmp/test_heap64

# 37J: host guvenlik testi
test-sec64:
	$(CC) -iquote include $(K64_DIR)/aslr64.c $(K64_DIR)/nx64.c \
		$(K64_DIR)/scanary64.c $(K64_DIR)/seccomp64.c \
		$(K64_DIR)/capaudit64.c $(K64_DIR)/selinux64.c \
		$(K64_DIR)/apparmor64.c $(K64_DIR)/userns64.c \
		$(K64_DIR)/modsign64.c tests/host/test_sec64.c -o /tmp/test_sec64
	/tmp/test_sec64

# 38J: host yetki testi
test-auth64:
	$(CC) -iquote include $(K64_DIR)/passwd64.c $(K64_DIR)/pam64.c \
		$(K64_DIR)/pammod64.c $(K64_DIR)/sudo64.c $(K64_DIR)/capv364.c \
		$(K64_DIR)/auditlog64.c $(K64_DIR)/group64.c \
		$(K64_DIR)/selinuxctx64.c $(K64_DIR)/privdrop64.c \
		tests/host/test_auth64.c -o /tmp/test_auth64
	/tmp/test_auth64

# 39J: host VFS testi
test-vfs64:
	$(CC) -iquote include $(K64_DIR)/pmm64.c $(K64_DIR)/vfsops64.c \
		$(K64_DIR)/dentry64.c $(K64_DIR)/mountns64.c \
		$(K64_DIR)/symhard64.c $(K64_DIR)/flock64.c \
		$(K64_DIR)/inotify64.c $(K64_DIR)/poll64.c $(K64_DIR)/ioctl64.c \
		$(K64_DIR)/tmpfs64.c tests/host/test_vfs64.c -o /tmp/test_vfs64
	/tmp/test_vfs64

# 40J: host FS testi
test-fs64:
	$(CC) -iquote include $(K64_DIR)/ext2_64.c $(K64_DIR)/journal64.c \
		$(K64_DIR)/fsync64.c $(K64_DIR)/xattr64.c $(K64_DIR)/acl64.c \
		$(K64_DIR)/quota64.c $(K64_DIR)/fsck64.c $(K64_DIR)/snap64.c \
		$(K64_DIR)/fuse64.c tests/host/test_fs64.c -o /tmp/test_fs64
	/tmp/test_fs64

# 41J: host paket testi
test-pkg64:
	$(CC) -iquote include $(K64_DIR)/charpkg64.c $(K64_DIR)/repo64.c \
		$(K64_DIR)/depsolve64.c $(K64_DIR)/sign64.c $(K64_DIR)/txn64.c \
		$(K64_DIR)/upgrade64.c $(K64_DIR)/mirror64.c \
		$(K64_DIR)/flatpak64.c $(K64_DIR)/manifest64.c \
		tests/host/test_pkg64.c -o /tmp/test_pkg64
	/tmp/test_pkg64

# 42J: host init testi
test-init64:
	$(CC) -iquote include $(K64_DIR)/init64.c $(K64_DIR)/unit64.c \
		$(K64_DIR)/sockact64.c $(K64_DIR)/journald64.c \
		$(K64_DIR)/loginctl64.c $(K64_DIR)/cgroup64.c \
		$(K64_DIR)/timer64.c $(K64_DIR)/boottarget64.c \
		$(K64_DIR)/rescue64.c tests/host/test_init64.c -o /tmp/test_init64
	/tmp/test_init64

# 43J: host ag testi
test-net64:
	$(CC) -iquote include $(K64_DIR)/ipstack64.c $(K64_DIR)/arpndp64.c \
		$(K64_DIR)/cubic64.c $(K64_DIR)/udp64.c $(K64_DIR)/dhcp64.c \
		$(K64_DIR)/dns64.c $(K64_DIR)/tls64.c $(K64_DIR)/slaac64.c \
		$(K64_DIR)/netfilter64.c tests/host/test_net64.c -o /tmp/test_net64
	/tmp/test_net64

# 44J: host WiFi testi
test-wifi64:
	$(CC) -iquote include $(K64_DIR)/rtlprobe64.c $(K64_DIR)/fwload64.c \
		$(K64_DIR)/mac11_64.c $(K64_DIR)/wpa364.c $(K64_DIR)/scan64.c \
		$(K64_DIR)/powersave64.c $(K64_DIR)/apmode64.c \
		$(K64_DIR)/mesh64.c $(K64_DIR)/drvtest64.c \
		tests/host/test_wifi64.c -o /tmp/test_wifi64
	/tmp/test_wifi64

# 45J: host USB testi
test-usb64:
	$(CC) -iquote include $(K64_DIR)/uas64.c $(K64_DIR)/usbaudio64.c \
		$(K64_DIR)/uvc64.c $(K64_DIR)/hubpower64.c $(K64_DIR)/msi64.c \
		$(K64_DIR)/usbip64.c $(K64_DIR)/hidparse64.c \
		$(K64_DIR)/virthid64.c $(K64_DIR)/usbdevfs64.c \
		tests/host/test_usb64.c -o /tmp/test_usb64
	/tmp/test_usb64

# 46J: host ses testi
test-audio64:
	$(CC) -iquote include $(K64_DIR)/hdacodec64.c $(K64_DIR)/alsa64.c \
		$(K64_DIR)/mixer64.c $(K64_DIR)/pulse64.c $(K64_DIR)/jack64.c \
		$(K64_DIR)/btaudio64.c $(K64_DIR)/src64.c $(K64_DIR)/lowlat64.c \
		$(K64_DIR)/sndtest64.c $(K64_DIR)/media64.c \
		tests/host/test_audio64.c -o /tmp/test_audio64
	/tmp/test_audio64

# 47J: host GPU testi
test-gpu64:
	$(CC) -iquote include $(K64_DIR)/gallium64.c $(K64_DIR)/kms64.c \
		$(K64_DIR)/vk64.c $(K64_DIR)/gles64.c $(K64_DIR)/vram64.c \
		$(K64_DIR)/glcomp64.c $(K64_DIR)/sched64.c $(K64_DIR)/compute64.c \
		$(K64_DIR)/vaapi64.c tests/host/test_gpu64.c -o /tmp/test_gpu64
	/tmp/test_gpu64

# 48J: host guc testi
test-power64:
	$(CC) -iquote include $(K64_DIR)/acpi64.c $(K64_DIR)/acpiparse64.c \
		$(K64_DIR)/s364.c $(K64_DIR)/s464.c $(K64_DIR)/cpufreq64.c \
		$(K64_DIR)/cpuidle64.c $(K64_DIR)/powerbtn64.c \
		$(K64_DIR)/battery64.c $(K64_DIR)/thermal64.c $(K64_DIR)/wol64.c \
		tests/host/test_power64.c -o /tmp/test_power64
	/tmp/test_power64

# 49J: host sensor testi
test-sensor64:
	$(CC) -iquote include $(K64_DIR)/hwmon64.c $(K64_DIR)/cputemp64.c \
		$(K64_DIR)/fan64.c $(K64_DIR)/battstat64.c $(K64_DIR)/sysmon64.c \
		$(K64_DIR)/prom64.c $(K64_DIR)/smart64.c $(K64_DIR)/logrotate64.c \
		$(K64_DIR)/health64.c tests/host/test_sensor64.c \
		-o /tmp/test_sensor64
	/tmp/test_sensor64

# 50J: host gelismis-FS testi
test-fsadv64:
	$(CC) -iquote include $(K64_DIR)/btrfs64.c $(K64_DIR)/zfs64.c \
		$(K64_DIR)/sshfs64.c $(K64_DIR)/nfsclient64.c \
		$(K64_DIR)/nfsserver64.c $(K64_DIR)/smb64.c $(K64_DIR)/luks64.c \
		$(K64_DIR)/overlay64.c $(K64_DIR)/encfs64.c \
		tests/host/test_fsadv64.c -o /tmp/test_fsadv64
	/tmp/test_fsadv64

# 51J: host libc testi (dnsresolv64 -> dns64/ipstack64 bagimliligi)
test-libc64:
	$(CC) -iquote include $(K64_DIR)/musl64.c $(K64_DIR)/pthread64.c \
		$(K64_DIR)/dnsresolv64.c $(K64_DIR)/dns64.c \
		$(K64_DIR)/ipstack64.c $(K64_DIR)/stdio64.c \
		$(K64_DIR)/locale64.c $(K64_DIR)/tz64.c $(K64_DIR)/iconv64.c \
		$(K64_DIR)/regex64.c $(K64_DIR)/math64.c \
		tests/host/test_libc64.c -o /tmp/test_libc64
	/tmp/test_libc64

# 52J: host ELF testi (aslruser->aslr/kaslr, symver->repo bagimliligi)
test-elf64:
	$(CC) -iquote include -iquote boot/uefi $(K64_DIR)/elfparse64.c \
		$(K64_DIR)/progheader64.c $(K64_DIR)/dynlink64.c \
		$(K64_DIR)/soload64.c $(K64_DIR)/aslr64.c $(K64_DIR)/kaslr64.c \
		$(K64_DIR)/aslruser64.c $(K64_DIR)/rpath64.c \
		$(K64_DIR)/delayload64.c $(K64_DIR)/repo64.c \
		$(K64_DIR)/symver64.c $(K64_DIR)/dlopen64.c \
		boot/uefi/elf64.c tests/host/test_elf64.c -o /tmp/test_elf64
	/tmp/test_elf64

# 53J: host baglanti testi (linktest->delayload bagimliligi)
test-link64:
	$(CC) -iquote include $(K64_DIR)/prelink64.c $(K64_DIR)/ldpath64.c \
		$(K64_DIR)/rpath64.c $(K64_DIR)/nss64.c \
		$(K64_DIR)/iconvprov64.c $(K64_DIR)/cryptoprov64.c \
		$(K64_DIR)/plugin64.c $(K64_DIR)/hotplug64.c \
		$(K64_DIR)/selftest64.c $(K64_DIR)/delayload64.c \
		$(K64_DIR)/linktest64.c tests/host/test_link64.c \
		-o /tmp/test_link64
	/tmp/test_link64

# 54J: host kullanici-alani testi (textutils->regex bagimliligi)
test-user64:
	$(CC) -iquote include $(K64_DIR)/shell64.c $(K64_DIR)/coreutils64.c \
		$(K64_DIR)/busybox64.c $(K64_DIR)/regex64.c \
		$(K64_DIR)/textutils64.c $(K64_DIR)/sshclient64.c \
		$(K64_DIR)/gitclient64.c $(K64_DIR)/make64.c \
		$(K64_DIR)/python64.c $(K64_DIR)/node64.c \
		tests/host/test_user64.c -o /tmp/test_user64
	/tmp/test_user64

# 55J: host pencere-sunucusu testi
test-wserver64:
	$(CC) -iquote include $(K64_DIR)/wayland64.c $(K64_DIR)/xcompat64.c \
		$(K64_DIR)/inputv264.c $(K64_DIR)/outputv264.c \
		$(K64_DIR)/virtkey64.c $(K64_DIR)/screenshare64.c \
		$(K64_DIR)/remote64.c $(K64_DIR)/secctx64.c \
		$(K64_DIR)/lowlatpath64.c tests/host/test_wserver64.c \
		-o /tmp/test_wserver64
	/tmp/test_wserver64

# 1.2: diskfs <-> VFS adaptoru host testi (gercek diskfs.c + vfs_core.c + diskfs_vfs.c)
test-diskfsvfs:
	$(CC) -idirafter include kernel/fs/diskfs.c kernel/fs/vfs_core.c kernel/fs/diskfs_vfs.c \
		tests/host/test_diskfsvfs.c -o /tmp/test_diskfsvfs
	/tmp/test_diskfsvfs

# 3G: kullanici ASLR aralik/hizalama host testi
test-aslr:
	$(CC) -idirafter include kernel/core/aslr.c tests/host/test_aslr.c -o /tmp/test_aslr
	/tmp/test_aslr

# 3F: seccomp-BPF benzeri program filtresi host testi
test-seccomp:
	$(CC) -idirafter include kernel/process/seccomp.c tests/host/test_seccomp.c -o /tmp/test_seccomp
	/tmp/test_seccomp

# 3E: PAE adres bolme + NX/W^X PTE yardimcilari host testi
test-pae:
	$(CC) -idirafter include kernel/memory/pae_math.c tests/host/test_pae.c -o /tmp/test_pae
	/tmp/test_pae

# 5.2: soket katmani host testi (gercek socket.c + tcp.c + loopback/TCP enjeksiyon)
test-socket:
	$(CC) -idirafter include kernel/net/socket.c kernel/net/tcp.c tests/host/test_socket.c -o /tmp/test_socket
	/tmp/test_socket

# 3B/3D: krand + LSM host testleri
test-lsm:
	$(CC) -idirafter include kernel/security/lsm.c tests/host/test_lsm.c -o /tmp/test_lsm
	/tmp/test_lsm

test-krand:
	$(CC) -idirafter include kernel/core/krand.c tests/host/test_krand.c -o /tmp/test_krand
	/tmp/test_krand

# chFS host testi (gercek chfs.c + sahte task/donanım; uzun yol adları dahil)
test-chfs:
	$(CC) -idirafter include kernel/fs/chfs.c tests/host/test_chfs.c -o /tmp/test_chfs
	/tmp/test_chfs

# diskfs host testi (RAM disk + gercek diskfs.c: kalıcılık, fsck, bozulma)
test-diskfs:
	$(CC) -idirafter include kernel/fs/diskfs.c tests/host/test_diskfs.c -o /tmp/test_diskfs
	/tmp/test_diskfs

# pipe host testi (gercek pipe.c + sahte kheap/task: sarma, FIFO, EPIPE, EOF)
test-pipe:
	$(CC) -idirafter include kernel/process/pipe.c tests/host/test_pipe.c -o /tmp/test_pipe
	/tmp/test_pipe

# string host testi (strlcpy/strlcat sınır davranışı + temel fonksiyonlar)
test-string:
	$(CC) -idirafter include kernel/lib/string.c tests/host/test_string.c -o /tmp/test_string
	/tmp/test_string

# VFS çekirdeği host testi (gerçek vfs_core.c + bellek-içi test dosya sistemi)
test-vfscore:
	$(CC) -idirafter include kernel/fs/vfs_core.c tests/host/test_vfscore.c -o /tmp/test_vfscore
	/tmp/test_vfscore

# sinyal teslimi host testi (gerçek signal.c + sahte task/bellek)
test-signal:
	$(CC) -Wno-int-to-pointer-cast -idirafter include kernel/process/signal.c tests/host/test_signal.c -o /tmp/test_signal
	/tmp/test_signal

# EINTR host testi (gerçek semaphore/futex/signal: bloklamadan önce sinyal)
test-eintr:
	$(CC) -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast -idirafter include \
		kernel/process/semaphore.c kernel/process/futex.c kernel/process/signal.c \
		tests/host/test_eintr.c -o /tmp/test_eintr
	/tmp/test_eintr

# chFS <-> VFS adaptörü host testi (gerçek chfs.c + vfs_core.c + chfs_vfs.c)
test-chfsvfs:
	$(CC) -idirafter include kernel/fs/chfs.c kernel/fs/vfs_core.c kernel/fs/chfs_vfs.c \
		tests/host/test_chfsvfs.c -o /tmp/test_chfsvfs
	/tmp/test_chfsvfs

# 32-bit swap + sayfa geri kazanım host testi (gerçek swap.c + sahte donanım)
test-swap32:
	$(CC) -idirafter include kernel/memory/swap.c tests/host/test_swap32.c -o /tmp/test_swap32
	/tmp/test_swap32

# 22.6: gercek cap.c host testi (stub yok; 24.4'ten beri verify.c gerekli)
test-cap22:
	$(CC) -iquote include kernel/core/verify.c kernel/process/cap.c tests/host/test_cap22.c -o /tmp/test_cap22
	/tmp/test_cap22

# 23.6: gercek sandbox.c host testi (stub yok; 24.4'ten beri verify.c gerekli)
test-sandbox23:
	$(CC) -iquote include kernel/core/verify.c kernel/process/sandbox.c tests/host/test_sandbox23.c -o /tmp/test_sandbox23
	/tmp/test_sandbox23

# 24.5: gercek verify.c (+cap.c/sandbox.c sozlesmeleri) host testi
test-verify24:
	$(CC) -iquote include kernel/core/verify.c kernel/process/cap.c kernel/process/sandbox.c tests/host/test_verify24.c -o /tmp/test_verify24
	/tmp/test_verify24

# 25.5: gercek trace.c host testi (stub yok)
test-trace25:
	$(CC) -iquote include kernel/core/trace.c tests/host/test_trace25.c -o /tmp/test_trace25
	/tmp/test_trace25

# 26.5: gercek prof.c host testi (sahte tick ile deterministik)
test-prof26:
	$(CC) -iquote include kernel/core/verify.c kernel/core/prof.c tests/host/test_prof26.c -o /tmp/test_prof26
	/tmp/test_prof26

# 27.5: gercek version.c host testi (-D degerleri birebir)
test-version27:
	$(CC) -iquote include -DCHAROS_VERSION_STR='"test-27"' -DCHAROS_VERSION_COMMIT='"abc1234"' kernel/core/version.c tests/host/test_version27.c -o /tmp/test_version27
	/tmp/test_version27

# 28.5: gercek selftest.c host testi (stub yok)
test-selftest28:
	$(CC) -iquote include kernel/core/verify.c kernel/test/selftest.c tests/host/test_selftest28.c -o /tmp/test_selftest28
	/tmp/test_selftest28

# 29.5: gercek doc.c host testi (stub yok)
test-doc29:
	$(CC) -iquote include kernel/core/verify.c kernel/core/doc.c tests/host/test_doc29.c -o /tmp/test_doc29
	/tmp/test_doc29

# 30.5: gercek abi.c host testi (stub yok)
test-abi30:
	$(CC) -iquote include kernel/core/verify.c kernel/core/doc.c kernel/core/abi.c tests/host/test_abi30.c -o /tmp/test_abi30
	/tmp/test_abi30

# 31.5: gercek power.c host testi (stub yok)
test-power31:
	$(CC) -iquote include kernel/core/verify.c kernel/core/power.c tests/host/test_power31.c -o /tmp/test_power31
	/tmp/test_power31

# 32.5: gercek thermal.c host testi (donanim stub, mantik gercek)
test-thermal32:
	$(CC) -iquote include kernel/core/verify.c kernel/core/power.c kernel/drivers/thermal.c tests/host/test_thermal32.c -o /tmp/test_thermal32
	/tmp/test_thermal32

# 33.5: gercek usbdesc.c host testi (dusman tanimlayicilar dahil)
test-usbdesc33:
	$(CC) -iquote include kernel/core/verify.c kernel/drivers/usbdesc.c tests/host/test_usbdesc33.c -o /tmp/test_usbdesc33
	/tmp/test_usbdesc33

# 34.5: gercek pcibar.c host testi (stub yok)
test-pcibar34:
	$(CC) -iquote include kernel/core/verify.c kernel/drivers/pcibar.c tests/host/test_pcibar34.c -o /tmp/test_pcibar34
	/tmp/test_pcibar34

# 35.5: gercek raster.c host testi (dusman girdiler dahil)
test-raster35:
	$(CC) -iquote include kernel/core/verify.c kernel/drivers/raster.c tests/host/test_raster35.c -o /tmp/test_raster35
	/tmp/test_raster35

# 36.5: gercek pcm.c + hdaverb.c host testi (stub yok)
test-audio36:
	$(CC) -iquote include kernel/core/verify.c kernel/drivers/pcm.c kernel/drivers/hdaverb.c tests/host/test_audio36.c -o /tmp/test_audio36
	/tmp/test_audio36

# 37.5: gercek auth.c host testi (stub yok; 37.6: QEMU dahil değil)
test-auth37:
	$(CC) -iquote include kernel/core/verify.c kernel/core/auth.c kernel/process/cap.c kernel/core/abi.c kernel/core/doc.c tests/host/test_auth37.c -o /tmp/test_auth37
	/tmp/test_auth37

# M2A: wl64 protokol + wm_core host testi
test-wlcomp64:
	$(CC) -iquote include -Iuser/gui user/gui/wl64_proto.c \
		user/gui/wm_core.c tests/host/test_wlcomp64.c -o /tmp/test_wlcomp64
	/tmp/test_wlcomp64

# Faz 3.2: dinamik ELF64 cekirdegi host testi
test-dyn64:
	$(CC) -iquote include user/dyn64/dyn64_core.c tests/host/test_dyn64.c -o /tmp/test_dyn64
	/tmp/test_dyn64

# GPU 2D/3D kompozit motoru host testi
test-gpucomp64:
	$(CC) -iquote include user/gui/gpucomp64.c tests/host/test_gpucomp64.c -o /tmp/test_gpucomp64
	/tmp/test_gpucomp64

# i3 uyarlamasi: i3_core agac/calisma-alani/düzen host testi
test-i3core:
	$(CC) -iquote include -Iuser/gui user/gui/i3_core.c \
		tests/host/test_i3core.c -o /tmp/test_i3core
	/tmp/test_i3core

# i3 config + i3-msg komut ayristirici host testi
test-i3config:
	$(CC) -iquote include -Iuser/gui user/gui/i3_core.c \
		user/gui/i3_config.c tests/host/test_i3config.c -o /tmp/test_i3config
	/tmp/test_i3config

# wsh64 kabuk sozdizimi ayristirici host testi
test-wshparse:
	$(CC) -iquote include -Iuser/gui user/gui/wsh_parse.c \
		tests/host/test_wshparse.c -o /tmp/test_wshparse
	/tmp/test_wshparse

# Faz 1: X11 protokol cekirdegi host testi (setup/pencere/ozellik/redirect/olay)
test-x11proto:
	$(CC) -iquote include -Iuser/gui -Wall -Wextra user/gui/x11_proto.c \
		tests/host/test_x11proto.c -o /tmp/test_x11proto
	/tmp/test_x11proto

# 38.5: gercek watchdog64.c host testi (stub yok; tam DE setiyle birlikte)
test-watchdog38: test-de64
	@echo "watchdog64 38: tumu pass"

test-de64:
	$(CC) -iquote include $(K64_DIR)/panel64.c $(K64_DIR)/wmde64.c \
		$(K64_DIR)/settings64.c $(K64_DIR)/theme64.c \
		$(K64_DIR)/fileman64.c $(K64_DIR)/launcher64.c \
		$(K64_DIR)/notifyd64.c $(K64_DIR)/taskbar64.c \
		$(K64_DIR)/ctxmenu64.c $(K64_DIR)/gamed64.c $(K64_DIR)/controller64.c $(K64_DIR)/fps64.c $(K64_DIR)/perfhud64.c $(K64_DIR)/replay64.c $(K64_DIR)/achievement64.c $(K64_DIR)/mod64.c $(K64_DIR)/cloudsave64.c $(K64_DIR)/anticheat64.c $(K64_DIR)/userns64.c $(K64_DIR)/seccomp64.c $(K64_DIR)/mountns64.c $(K64_DIR)/pidns64.c $(K64_DIR)/netns64.c $(K64_DIR)/cgroup64.c $(K64_DIR)/apparmor64.c $(K64_DIR)/flatpak64.c $(K64_DIR)/runtime64.c $(K64_DIR)/liveiso64.c $(K64_DIR)/installer64.c $(K64_DIR)/partition64.c $(K64_DIR)/luks64.c $(K64_DIR)/bootloader64.c $(K64_DIR)/netinstall64.c $(K64_DIR)/pxe64.c $(K64_DIR)/autoinstall64.c $(K64_DIR)/release64.c $(K64_DIR)/changelog64.c $(K64_DIR)/manpages64.c $(K64_DIR)/apidocs64.c $(K64_DIR)/website64.c $(K64_DIR)/cicd64.c $(K64_DIR)/paketdepo64.c $(K64_DIR)/security64.c $(K64_DIR)/lts64.c $(K64_DIR)/releasev1_64.c $(K64_DIR)/secureboot64.c $(K64_DIR)/tpm64.c $(K64_DIR)/advmem64.c $(K64_DIR)/proc64.c $(K64_DIR)/sched64.c $(K64_DIR)/ipc64.c $(K64_DIR)/sync64.c $(K64_DIR)/drvhal64.c $(K64_DIR)/pcihal64.c $(K64_DIR)/blk64.c $(K64_DIR)/part64.c $(K64_DIR)/vfs64.c $(K64_DIR)/jrnl64.c $(K64_DIR)/fscrypt64.c $(K64_DIR)/virt64.c $(K64_DIR)/net64.c $(K64_DIR)/tcp64.c $(K64_DIR)/netsec64.c $(K64_DIR)/netadv64.c $(K64_DIR)/secfw64.c $(K64_DIR)/recovery64.c $(K64_DIR)/watchdog64.c $(K64_DIR)/crash64.c $(K64_DIR)/update64.c $(K64_DIR)/pkgmgr64.c $(K64_DIR)/repo64.c $(K64_DIR)/secupd64.c $(K64_DIR)/isoimg64.c $(K64_DIR)/installfw64.c $(K64_DIR)/parttool64.c $(K64_DIR)/luksop64.c $(K64_DIR)/blcfg64.c $(K64_DIR)/nbp64.c $(K64_DIR)/recenv64.c $(K64_DIR)/ctr64.c $(K64_DIR)/fpsb64.c $(K64_DIR)/landlk64.c $(K64_DIR)/secpol64.c $(K64_DIR)/kprot64.c $(K64_DIR)/mitig64.c $(K64_DIR)/fuzz64.c $(K64_DIR)/sana64.c $(K64_DIR)/dyna64.c $(K64_DIR)/comp64.c $(K64_DIR)/ent64.c $(K64_DIR)/ha64.c tests/host/test_de64.c -o /tmp/test_de64
	/tmp/test_de64

# Phony targets
.PHONY: all check check-all clean rebuild run-iso run-iso-headless run-kernel debug check64 test-mem64 test-smp64 test-uefi64 iso64-check test-swap64 test-heap64 test-sec64 test-auth64 test-vfs64 test-fs64 test-pkg64 test-init64 test-net64 test-wifi64 test-usb64 test-audio64 test-gpu64 test-power64 test-sensor64 test-fsadv64 test-libc64 test-elf64 test-link64 test-user64 test-wserver64 test-de64 test-wlcomp64 test-gpucomp64 test-dyn64 test-i3core test-i3config test-lsm test-seccomp test-krand test-aslr test-diskfsvfs test-socket test-pae test-seccomp test-chfs test-diskfs test-pipe test-string test-vfscore test-signal test-eintr test-chfsvfs test-swap32 test-cap22 test-sandbox23 test-verify24 test-trace25 test-prof26 test-version27 test-selftest28 test-doc29 test-abi30 test-power31 test-thermal32 test-usbdesc33 test-pcibar34 test-raster35 test-audio36 test-auth37 test-watchdog38 run-uefi64 run-uefi64-gui uefi64-gui-cd run-usb-gui vbox-i3-test qmp-i3-test i3cfg-qmp-test test-x11proto
