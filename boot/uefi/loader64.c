/* charOS 64-bit UEFI loader (BOOTX64.EFI) — KASLR destekli.
 * UEFI zaten long mode'dadır: \boot\kernel64.elf (ELF64 PIE/ET_DYN)
 * dosyasını PT_LOAD segmentlerine rastgele 2MB hizalı bir fiziksel tabana
 * yerleştirir, R_X86_64_RELATIVE relokasyonlarını uygular, UEFI bellek
 * haritasını k64_bootinfo'ya yazar, ExitBootServices sonrası _start64'e atlar.
 * 32-bit loader.c/GRUB yolu ile karışmaz (ayrı EFI ikilisi).
 */
#include "uefi.h"
#include "arch/x86_64/k64boot.h"
#include "../../kernel/arch/x86_64/k64font.h"

#ifndef EFI_BUFFER_TOO_SMALL
#define EFI_BUFFER_TOO_SMALL (EFI_ERROR_MASK | 5)
#endif
#ifndef EFI_OUT_OF_RESOURCES
#define EFI_OUT_OF_RESOURCES (EFI_ERROR_MASK | 9)
#endif

static EFI_SYSTEM_TABLE *ST;
static EFI_BOOT_SERVICES *BS;
static EFI_HANDLE IM;

static void mem_copy(void *d, const void *s, UINTN n) {
    UINT8 *dd = (UINT8 *)d; const UINT8 *ss = (const UINT8 *)s;
    for (UINTN i = 0; i < n; i++) dd[i] = ss[i];
}
static void mem_zero(void *d, UINTN n) {
    UINT8 *dd = (UINT8 *)d;
    for (UINTN i = 0; i < n; i++) dd[i] = 0;
}
static int g_bs_active = 1;
static volatile UINT8 *g_fb = 0;
static UINT32 g_fb_w, g_fb_h, g_fb_pitch, g_fb_cols, g_fb_rows, g_fb_cx, g_fb_cy;
static int g_fb_ready = 0;
static void fb_putc(char c) {
    if (!g_fb_ready || !g_fb) return;
    if (c == '\r') { g_fb_cx = 0; return; }
    if (c == '\n') { g_fb_cx = 0; g_fb_cy++; }
    else {
        if (g_fb_cx >= g_fb_cols) { g_fb_cx = 0; g_fb_cy++; }
        UINT32 idx = (c >= 32 && c <= 126) ? (UINT32)(c - 32) : (UINT32)('?' - 32);
        const unsigned char *rows = k64_font8x16[idx];
        for (UINT32 yy = 0; yy < 16; yy++) {
            volatile UINT8 *row = g_fb + (UINT64)(g_fb_cy * 16 + yy) * g_fb_pitch + g_fb_cx * 8 * 4;
            unsigned char bits = rows[yy];
            for (UINT32 xx = 0; xx < 8; xx++) {
                UINT8 on = (bits & (0x80u >> xx)) ? 0xFF : 0;
                row[xx*4] = on; row[xx*4+1] = on; row[xx*4+2] = on; row[xx*4+3] = 0;
            }
        }
        g_fb_cx++;
    }
    if (g_fb_cy >= g_fb_rows) {
        UINT64 rowb = (UINT64)g_fb_pitch * 16;
        UINT64 total = rowb * (g_fb_rows - 1);
        for (UINT64 i = 0; i < total; i++) g_fb[i] = g_fb[i + rowb];
        for (UINT64 i = total; i < total + rowb; i++) g_fb[i] = 0;
        g_fb_cy = g_fb_rows - 1;
    }
}
static void fb_puts(const char *s) { while (*s) fb_putc(*s++); }
static void fb_clear(void) {
    if (!g_fb) return;
    UINT64 sz = (UINT64)g_fb_pitch * g_fb_h;
    for (UINT64 i = 0; i < sz; i++) g_fb[i] = 0;
    g_fb_cx = 0; g_fb_cy = 0;
}
static void puts(const char *s) {
    if (g_fb_ready) fb_puts(s);
    if (!g_bs_active || !ST || !ST->ConOut) return;
    CHAR16 buf[256];
    UINTN i = 0;
    while (*s && i < 255) buf[i++] = (CHAR16)(UINT8)*s++;
    buf[i] = 0;
    ST->ConOut->OutputString(ST->ConOut, buf);
}
static void puthex(UINT64 v) {
    static const char hx[] = "0123456789abcdef";
    char b[19]; b[0] = '0'; b[1] = 'x';
    for (int i = 0; i < 16; i++) b[2 + i] = hx[(v >> (60 - i * 4)) & 0xF];
    b[18] = 0;
    puts(b);
}
static void putdec(UINT64 v) {
    char tmp[24]; int n = 0;
    if (!v) tmp[n++] = '0';
    while (v && n < 23) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    char b[24];
    for (int i = 0; i < n; i++) b[i] = tmp[n - 1 - i];
    b[n] = 0;
    puts(b);
}

/* ---- ELF64 ---- */
typedef struct {
    UINT8 e_ident[16];
    UINT16 e_type, e_machine;
    UINT32 e_version;
    UINT64 e_entry, e_phoff, e_shoff;
    UINT32 e_flags;
    UINT16 e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
} Elf64_Ehdr;
typedef struct {
    UINT32 p_type, p_flags;
    UINT64 p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align;
} Elf64_Phdr;
typedef struct {
    UINT64 d_tag, d_val;
} Elf64_Dyn;
typedef struct {
    UINT64 r_offset, r_info, r_addend;
} Elf64_Rela;

#define PT_LOAD 1
#define PT_DYNAMIC 2
#define ET_EXEC 2
#define ET_DYN  3
#define R_X86_64_RELATIVE 8
#define DT_NULL 0
#define DT_RELA 7
#define DT_RELASZ 8
#define DT_RELAENT 9

/* SysV ABI'ye geçiş (loader64_entry.S) */
extern void uefi_call64(void (*entry)(void *), void *arg, void *stack_top);

static UINT64 rdtsc64(void) {
    UINT32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((UINT64)hi << 32) | lo;
}

/* Basit 64-bit LCG: KASLR tabanı adayları */
static UINT64 next_rand(UINT64 *s) {
    *s = (*s) * 6364136223846793005ULL + 1442695040888963407ULL;
    return *s >> 16;
}

static EFI_STATUS read_open_file(EFI_FILE_PROTOCOL *f, void **out_buf, UINTN *out_size) {
    UINT8 info_buf[512];
    UINTN info_sz = sizeof(info_buf);
    EFI_STATUS st = f->GetInfo(f, (EFI_GUID *)&gEfiFileInfoGuid, &info_sz, info_buf);
    if (EFI_ERROR(st)) { f->Close(f); return st; }
    UINT64 fsize = *(UINT64 *)(info_buf + 8);
    void *buf = 0;
    if (fsize > 0) {
        st = BS->AllocatePool(EfiLoaderData, (UINTN)fsize, &buf);
        if (EFI_ERROR(st)) { f->Close(f); return st; }
        UINTN left = (UINTN)fsize;
        st = f->Read(f, &left, buf);
        if (EFI_ERROR(st) || left != (UINTN)fsize) {
            f->Close(f);
            return (EFI_STATUS)(EFI_ERROR_MASK | 1);
        }
    }
    f->Close(f);
    *out_buf = buf; *out_size = (UINTN)fsize;
    return EFI_SUCCESS;
}

static EFI_STATUS read_file(EFI_FILE_PROTOCOL *root, const CHAR16 *path,
                            void **out_buf, UINTN *out_size) {
    EFI_FILE_PROTOCOL *f = 0;
    EFI_STATUS st = root->Open(root, &f, (CHAR16 *)path, 1, 0);
    if (EFI_ERROR(st)) return st;
    return read_open_file(f, out_buf, out_size);
}

/* Bir FAT dizinindeki dosyalari TLV paketine ekle (ad: prefix+dosya). */
#define LOADER_BUNDLE_BYTES 2097152
static int pack_dir_entries(EFI_FILE_PROTOCOL *root, const CHAR16 *dpath,
                            const char *prefix, UINT8 *pack, UINTN *off_io,
                            int *count_io, int max_entries) {
    EFI_FILE_PROTOCOL *dir = 0;
    if (EFI_ERROR(root->Open(root, &dir, (CHAR16 *)dpath, 1, 0))) return 0;
    UINT8 dbuf[8192];
    UINTN off = *off_io;
    int count = *count_io;
    int guard = 0;
    int empty_retries = 0;
    while (guard < 4096 && count < max_entries) {
        UINTN dsz = sizeof(dbuf);
        mem_zero(dbuf, sizeof(dbuf));
        if (EFI_ERROR(dir->Read(dir, &dsz, dbuf)) || dsz == 0) {
            /* FAT surucusu cluster sinirinda gecici bos/hata dondurebilir; tekrar dene */
            if (++empty_retries > 8) break;
            continue;
        }
        empty_retries = 0;
        /* Bir Read cagrisi birden cok FILE_INFO girdisi dondurebilir;
         * her girdiyi Size alaniyla ilerleyerek ayri ayri isle. */
        UINTN eoff = 0;
        while (eoff + 80 <= dsz && count < max_entries && guard < 4096) {
            UINT64 esz = *(UINT64 *)(dbuf + eoff);
            if (esz < 80 || eoff + esz > dsz) break;
            guard++;
            UINT64 attr = *(UINT64 *)(dbuf + eoff + 72);
            CHAR16 *fn = (CHAR16 *)(dbuf + eoff + 80);
            UINTN maxch = (esz - 80) / 2;
            if (!(attr & 0x10ULL)) {
                char an[48]; int al = 0;
                while ((UINTN)al < maxch && fn[al] && al < 40) { an[al] = (char)(fn[al] & 0xFF); al++; }
                an[al] = 0;
                if (al && !(al == 1 && an[0] == '.') &&
                    !(al == 2 && an[0] == '.' && an[1] == '.')) {
                    EFI_FILE_PROTOCOL *f = 0;
                    if (!EFI_ERROR(dir->Open(dir, &f, fn, 1, 0))) {
                        void *fb = 0; UINTN fs = 0;
                        if (!EFI_ERROR(read_open_file(f, &fb, &fs))) {
                            /* Faz 4.19: 64KiB kesme kaldirildi; libhttps64.so gibi
                             * buyuk ELF'ler TLV paketine tam boyutla eklenir
                             * (paket toplami 2MiB ile sinirli). */
                            char name[64]; int ni = 0;
                            while (prefix[ni] && ni < 62) { name[ni] = prefix[ni]; ni++; }
                            for (int k = 0; k < al && ni < 62; k++) name[ni++] = an[k];
                            name[ni] = 0;
                            UINT32 nl = (UINT32)(ni + 1);
                            if (fs > 0 && off + 8 + nl + fs < LOADER_BUNDLE_BYTES) {
                                *(UINT32 *)(pack + off) = nl; off += 4;
                                *(UINT32 *)(pack + off) = (UINT32)fs; off += 4;
                                mem_copy(pack + off, name, nl); off += nl;
                                mem_copy(pack + off, fb, fs); off += fs;
                                count++;
                            }
                        }
                        if (fb) BS->FreePool(fb);
                    }
                }
            }
            eoff += (UINTN)esz;
        }
    }
    dir->Close(dir);
    *off_io = off; *count_io = count;
    return count;
}

static void bi_add_range(struct k64_bootinfo *bi, UINT64 base, UINT64 len, UINT32 type) {
    if (len == 0) return;
    /* bitişik aynı tür girişleri birleştir */
    if (bi->mmap_count > 0) {
        struct k64_mmap_entry *last = &bi->mmap[bi->mmap_count - 1];
        if (last->type == type && last->base + last->length == base) {
            last->length += len;
            return;
        }
    }
    if (bi->mmap_count >= K64_MMAP_MAX) return;
    bi->mmap[bi->mmap_count].base = base;
    bi->mmap[bi->mmap_count].length = len;
    bi->mmap[bi->mmap_count].type = type;
    bi->mmap[bi->mmap_count].pad = 0;
    bi->mmap_count++;
}

/* Bir PT_LOAD kümesini load_base hizasına yükle; başarısızsa ayrılanları bırak. */
static EFI_STATUS load_image(Elf64_Phdr *ph, UINT16 phnum, UINT8 *kbuf, UINTN ksize,
                             UINT64 load_base, int use_vaddr,
                             UINT64 *lo_out, UINT64 *hi_out) {
    UINT64 alloc_base[8];
    UINTN alloc_pages[8];
    int nalloc = 0;
    UINT64 lo = ~0ULL, hi = 0;
    for (UINT16 i = 0; i < phnum; i++) {
        if (ph[i].p_type != PT_LOAD || !ph[i].p_memsz) continue;
        if (ph[i].p_offset > ksize || ph[i].p_filesz > ksize - ph[i].p_offset)
            return (EFI_STATUS)(EFI_ERROR_MASK | 3);
        UINT64 addr = use_vaddr ? (load_base + ph[i].p_vaddr) : ph[i].p_paddr;
        UINT64 seg_base = addr & ~0xFFFULL;
        UINT64 seg_end = (addr + ph[i].p_memsz + 0xFFFULL) & ~0xFFFULL;
        UINTN pages = (UINTN)((seg_end - seg_base) >> 12);
        if (pages == 0) continue;
        if (nalloc >= 8) goto fail;
        UINT64 got = seg_base;
        EFI_STATUS st = BS->AllocatePages(AllocateAddress, EfiLoaderData, pages, &got);
        if (EFI_ERROR(st)) goto fail;
        alloc_base[nalloc] = seg_base;
        alloc_pages[nalloc] = pages;
        nalloc++;
        mem_copy((void *)(UINTN)addr, (UINT8 *)kbuf + ph[i].p_offset,
                 (UINTN)ph[i].p_filesz);
        mem_zero((void *)(UINTN)(addr + ph[i].p_filesz),
                 (UINTN)(ph[i].p_memsz - ph[i].p_filesz));
        if (seg_base < lo) lo = seg_base;
        if (seg_end > hi) hi = seg_end;
    }
    *lo_out = lo == ~0ULL ? 0 : lo;
    *hi_out = hi;
    return EFI_SUCCESS;
fail:
    {
        EFI_STATUS (*freep)(UINT64, UINTN) =
            (EFI_STATUS (*)(UINT64, UINTN))BS->FreePages;
        if (freep)
            for (int i = 0; i < nalloc; i++)
                freep(alloc_base[i], alloc_pages[i]);
    }
    return (EFI_STATUS)(EFI_ERROR_MASK | 5);
}


/* 31V: ACPI RSDP/RSDT/XSDT -> MADT (APIC) CPU listesi */
static int k64_guid_eq(const EFI_GUID *a, const EFI_GUID *b) {
    if (a->Data1 != b->Data1 || a->Data2 != b->Data2 || a->Data3 != b->Data3) return 0;
    for (int i = 0; i < 8; i++) if (a->Data4[i] != b->Data4[i]) return 0;
    return 1;
}
static UINT32 k64_rd32(const UINT8 *p) {
    return (UINT32)p[0] | ((UINT32)p[1] << 8) | ((UINT32)p[2] << 16) | ((UINT32)p[3] << 24);
}
static UINT64 k64_rd64(const UINT8 *p) {
    return (UINT64)k64_rd32(p) | ((UINT64)k64_rd32(p + 4) << 32);
}
static void k64_parse_madt(struct k64_bootinfo *bi, EFI_SYSTEM_TABLE *st) {
    bi->lapic_count = 0;
    if (!st || !st->ConfigurationTable || !st->NumberOfTableEntries) return;
    EFI_CONFIGURATION_TABLE *ct = (EFI_CONFIGURATION_TABLE *)st->ConfigurationTable;
    UINT8 *rsdp = 0;
    for (UINTN i = 0; i < st->NumberOfTableEntries; i++) {
        if (k64_guid_eq(&ct[i].VendorGuid, &gEfiAcpi20TableGuid) ||
            k64_guid_eq(&ct[i].VendorGuid, &gEfiAcpi10TableGuid)) {
            rsdp = (UINT8 *)ct[i].VendorTable;
            if (rsdp) break;
        }
    }
    if (!rsdp) return;
    if (!(rsdp[0]=='R'&&rsdp[1]=='S'&&rsdp[2]=='D'&&rsdp[3]==' ') &&
        !(rsdp[0]=='R'&&rsdp[1]=='S'&&rsdp[2]=='D'&&rsdp[3]=='P')) return;
    bi->rsdp = (UINT64)(UINTN)rsdp;
    UINT64 xsdt = (rsdp[15] >= 2) ? k64_rd64(rsdp + 24) : 0;
    UINT8 *sdt = (UINT8 *)(UINTN)(xsdt ? xsdt : (UINT64)k64_rd32(rsdp + 16));
    if (!sdt) return;
    int is64 = xsdt != 0;
    UINT32 len = k64_rd32(sdt + 4);
    if (len > 0x20000) len = 0x20000;
    int ents = (int)((len - 36) / (is64 ? 8 : 4));
    if (ents < 0) return;
    for (int j = 0; j < ents; j++) {
        UINT64 addr = is64 ? k64_rd64(sdt + 36 + j * 8)
                           : (UINT64)k64_rd32(sdt + 36 + j * 4);
        UINT8 *t = (UINT8 *)(UINTN)addr;
        if (!t) continue;
        if (t[0]=='A' && t[1]=='P' && t[2]=='I' && t[3]=='C') {
            UINT32 mlen = k64_rd32(t + 4);
            if (mlen > 0x2000) mlen = 0x2000;
            int off = 44;
            while (off + 2 <= (int)mlen) {
                UINT8 type = t[off], elen = t[off + 1];
                if (elen < 2 || off + elen > (int)mlen) break;
                if (type == 0 && elen >= 8) {
                    UINT8 apic = t[off + 3];
                    UINT32 flags = k64_rd32(t + off + 4);
                    if ((flags & 1u) && bi->lapic_count < 8)
                        bi->lapic_ids[bi->lapic_count++] = apic;
                }
                off += elen;
            }
            return;
        }
    }
}

static UINT64 alloc_low_pages(UINTN pages) {
    for (UINT64 a = 0x3C000000ULL; a >= 0x02000000ULL; a -= 0x04000000ULL) {
        UINT64 got = a;
        EFI_STATUS st = BS->AllocatePages(AllocateAddress, EfiLoaderData, pages, &got);
        if (!EFI_ERROR(st)) return got;
    }
    return 0;
}

EFI_STATUS efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    ST = SystemTable; BS = SystemTable->BootServices; IM = ImageHandle;
    puts("charOS 64-bit UEFI loader (PIE+KASLR)\r\n");

    EFI_LOADED_IMAGE_PROTOCOL *li = 0;
    EFI_STATUS st = BS->HandleProtocol(ImageHandle, (EFI_GUID *)&gEfiLoadedImageProtocolGuid,
                                       (void **)&li);
    if (EFI_ERROR(st)) { puts("LoadedImage yok\r\n"); return st; }
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = 0;
    st = BS->HandleProtocol(li->DeviceHandle,
                            (EFI_GUID *)&gEfiSimpleFileSystemProtocolGuid, (void **)&sfs);
    if (EFI_ERROR(st)) { puts("SFS yok\r\n"); return st; }
    EFI_FILE_PROTOCOL *root = 0;
    st = sfs->OpenVolume(sfs, &root);
    if (EFI_ERROR(st)) { puts("OpenVolume yok\r\n"); return st; }

    static const CHAR16 kpath[] = {'\\','b','o','o','t','\\','k','e','r','n','e','l','6','4','.','e','l','f',0};
    static const CHAR16 hwpath[] = {'\\','b','o','o','t','\\','h','w','t','e','s','t',0};
    static const CHAR16 guipath[] = {'\\','b','o','o','t','\\','g','u','i','.','m','o','d','e',0};
    static const CHAR16 confpath[] = {'\\','b','o','o','t','\\','i','3','.','c','o','n','f',0};
    void *kbuf = 0; UINTN ksize = 0;
    st = read_file(root, kpath, &kbuf, &ksize);
    if (EFI_ERROR(st)) { puts("kernel64.elf okunamadi\r\n"); return st; }
    puts("kernel64.elf ok="); putdec(ksize); puts("B\r\n");
    int hwflag = 0;
    {
        void *hb = 0; UINTN hs = 0;
        if (!EFI_ERROR(read_file(root, hwpath, &hb, &hs))) {
            hwflag = 1;
            if (hb) BS->FreePool(hb);
            puts("hwtest bayragi=1\r\n");
        }
    }
    int guiflag = 0;
    {
        void *gb = 0; UINTN gs = 0;
        if (!EFI_ERROR(read_file(root, guipath, &gb, &gs))) {
            guiflag = 1;
            if (gb) BS->FreePool(gb);
            puts("gui.mode bayragi=1 (etkilesimli)\r\n");
        }
    }
    UINT64 conf_page = 0;
    UINTN conf_size = 0;
    {
        /* /boot/i3.conf + /boot/i3.d + /boot/apps dizini -> tek TLV paketi (256KB'a kadar).
         * Paket formati: magic, count, ardindan her girdi:
         * u32 name_len, u32 data_len, name (NUL dahil), data. */
        void *cb = 0; UINTN cs = 0;
        if (!EFI_ERROR(read_file(root, confpath, &cb, &cs))) {
            conf_page = alloc_low_pages(512);
            if (conf_page) {
                UINT8 *pack = (UINT8 *)(UINTN)conf_page;
                mem_zero(pack, LOADER_BUNDLE_BYTES);
                UINT32 *hdr = (UINT32 *)pack;
                hdr[0] = 0x49334342u; /* "BC3I" */
                hdr[1] = 0;
                hdr[2] = 16;
                UINTN off = 16;
                int count = 0;
                if (cs > 32768) cs = 32768;
                if (cs > 0 && off + 8 + 8 + cs < LOADER_BUNDLE_BYTES) {
                    const char *nm = "i3.conf";
                    UINT32 nl = 8;
                    *(UINT32 *)(pack + off) = nl; off += 4;
                    *(UINT32 *)(pack + off) = (UINT32)cs; off += 4;
                    mem_copy(pack + off, nm, nl); off += nl;
                    mem_copy(pack + off, cb, cs); off += cs;
                    count++;
                }
                if (cb) BS->FreePool(cb);
                cb = 0;
                /* i3.d dizinini tara */
                static const CHAR16 dpath[] = {'\\','b','o','o','t','\\','i','3','.','d',0};
                EFI_FILE_PROTOCOL *dir = 0;
                if (!EFI_ERROR(root->Open(root, &dir, (CHAR16 *)dpath, 1, 0))) {
                    UINT8 dbuf[1024];
                    for (int guard = 0; guard < 32 && count < 16; guard++) {
                        UINTN dsz = sizeof(dbuf);
                        mem_zero(dbuf, sizeof(dbuf));
                        if (EFI_ERROR(dir->Read(dir, &dsz, dbuf)) || dsz == 0) break;
                        UINT64 attr = *(UINT64 *)(dbuf + 72);
                        if (attr & 0x10ULL) continue; /* dizin */
                        CHAR16 *fn = (CHAR16 *)(dbuf + 80);
                        char an[48]; int al = 0;
                        while (fn[al] && al < 40) { an[al] = (char)(fn[al] & 0xFF); al++; }
                        an[al] = 0;
                        if (!al || (al == 1 && an[0] == '.') ||
                            (al == 2 && an[0] == '.' && an[1] == '.')) continue;
                        EFI_FILE_PROTOCOL *f = 0;
                        if (EFI_ERROR(dir->Open(dir, &f, fn, 1, 0))) continue;
                        void *fb = 0; UINTN fs = 0;
                        if (EFI_ERROR(read_open_file(f, &fb, &fs))) continue;
                        if (fs > 16384) fs = 16384;
                        char name[64]; int ni = 0;
                        const char *pre = "i3.d/";
                        while (pre[ni]) { name[ni] = pre[ni]; ni++; }
                        for (int k = 0; k < al && ni < 62; k++) name[ni++] = an[k];
                        name[ni] = 0;
                        UINT32 nl = (UINT32)(ni + 1);
                        if (fs > 0 && off + 8 + nl + fs < LOADER_BUNDLE_BYTES) {
                            *(UINT32 *)(pack + off) = nl; off += 4;
                            *(UINT32 *)(pack + off) = (UINT32)fs; off += 4;
                            mem_copy(pack + off, name, nl); off += nl;
                            mem_copy(pack + off, fb, fs); off += fs;
                            count++;
                        }
                        if (fb) BS->FreePool(fb);
                    }
                    dir->Close(dir);
                }
                /* /boot/apps dizinini de pakete ekle (disk ELF/blob uygulamalari) */
                {
                    static const CHAR16 apath[] = {'\\','b','o','o','t','\\','a','p','p','s',0};
                    (void)pack_dir_entries(root, apath, "apps/", pack, &off, &count, 192);
                }
                hdr[1] = (UINT32)count;
                hdr[3] = (UINT32)off;
                conf_size = off;
                puts("i3.conf bundle entries="); putdec(count);
                puts(" bytes="); putdec(off); puts("\r\n");
            }
            if (cb) BS->FreePool(cb);
        }
    }
    root->Close(root);

    Elf64_Ehdr *eh = (Elf64_Ehdr *)kbuf;
    if (ksize < sizeof(Elf64_Ehdr) || eh->e_ident[0] != 0x7F || eh->e_ident[1] != 'E' ||
        eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F' || eh->e_ident[4] != 2 ||
        eh->e_machine != 62 || (eh->e_type != ET_DYN && eh->e_type != ET_EXEC) ||
        eh->e_phnum == 0) {
        puts("ELF64 x86_64 PIE/EXEC degil\r\n");
        return (EFI_STATUS)(EFI_ERROR_MASK | 2);
    }
    Elf64_Phdr *ph = (Elf64_Phdr *)((UINT8 *)kbuf + eh->e_phoff);
    UINT64 lo = 0, hi = 0, load_base = 0;
    if (eh->e_type == ET_DYN) {
        /* KASLR: 16MB..270MB aralığında rastgele 2MB hizalı taban. Aday
         * UEFI'de kullanılıyorsa AllocatePages(AllocateAddress) başarısız
         * olur ve yeni aday denenir. */
        UINT64 seed = rdtsc64() ^ ((UINT64)(UINTN)ImageHandle * 0x9E3779B97F4A7C15ULL)
                      ^ ((UINT64)(UINTN)SystemTable);
        int loaded = 0;
        for (int tries = 0; tries < 24 && !loaded; tries++) {
            UINT64 r = next_rand(&seed);
            UINT64 cand = 0x01000000ULL + ((r & 0x7FULL) << 21); /* 2MB hizalı */
            st = load_image(ph, eh->e_phnum, (UINT8 *)kbuf, ksize, cand, 1, &lo, &hi);
            if (!EFI_ERROR(st)) { load_base = cand; loaded = 1; }
        }
        if (!loaded) {
            /* fallback: eski sabit taban */
            st = load_image(ph, eh->e_phnum, (UINT8 *)kbuf, ksize, 0x200000ULL, 1, &lo, &hi);
            if (EFI_ERROR(st)) { puts("LOAD yerlesmedi\r\n"); return st; }
            load_base = 0x200000ULL;
            puts("KASLR fallback base="); puthex(load_base); puts("\r\n");
        } else {
            puts("KASLR base="); puthex(load_base); puts("\r\n");
        }
    } else {
        /* ET_EXEC: eski davranış (p_paddr) */
        st = load_image(ph, eh->e_phnum, (UINT8 *)kbuf, ksize, 0, 0, &lo, &hi);
        if (EFI_ERROR(st)) { puts("LOAD yerlesmedi\r\n"); return st; }
        load_base = lo;
    }

    /* PIE relokasyonları: DT_RELA / R_X86_64_RELATIVE */
    UINT64 rela_va = 0, relasz = 0, relaent = sizeof(Elf64_Rela);
    if (eh->e_type == ET_DYN) {
        for (UINT16 i = 0; i < eh->e_phnum; i++) {
            if (ph[i].p_type != PT_DYNAMIC || !ph[i].p_filesz) continue;
            Elf64_Dyn *dyn = (Elf64_Dyn *)((UINT8 *)kbuf + ph[i].p_offset);
            UINTN nd = (UINTN)(ph[i].p_filesz / sizeof(Elf64_Dyn));
            for (UINTN k = 0; k < nd; k++) {
                if (dyn[k].d_tag == DT_NULL) break;
                if (dyn[k].d_tag == DT_RELA) rela_va = dyn[k].d_val;
                else if (dyn[k].d_tag == DT_RELASZ) relasz = dyn[k].d_val;
                else if (dyn[k].d_tag == DT_RELAENT) relaent = dyn[k].d_val;
            }
        }
        if (rela_va && relasz) {
            if (relaent != sizeof(Elf64_Rela)) {
                puts("RELAENT beklenmedik\r\n");
                return (EFI_STATUS)(EFI_ERROR_MASK | 6);
            }
            UINT64 nrel = 0;
            UINT8 *rp = (UINT8 *)(UINTN)(load_base + rela_va);
            for (UINT64 off = 0; off + sizeof(Elf64_Rela) <= relasz; off += relaent) {
                Elf64_Rela *r = (Elf64_Rela *)(rp + off);
                UINT32 type = (UINT32)(r->r_info & 0xFFFFFFFFULL);
                if (type != R_X86_64_RELATIVE) {
                    puts("desteklenmeyen reloc tipi\r\n");
                    return (EFI_STATUS)(EFI_ERROR_MASK | 7);
                }
                *(UINT64 *)(UINTN)(load_base + r->r_offset) = load_base + r->r_addend;
                nrel++;
            }
            puts("relocs="); putdec(nrel); puts("\r\n");
        }
    }
    UINT64 entry = load_base + eh->e_entry;
    puts("kernel64 yerlesti "); puthex(lo); puts(".."); puthex(hi);
    puts(" entry="); puthex(entry); puts("\r\n");

    UINT64 stack_base = alloc_low_pages(16); /* 64KB, <1GB identity mapped */
    if (!stack_base) { puts("low stack yok\r\n"); return (EFI_STATUS)(EFI_ERROR_MASK | 8); }
    UINT64 stack_top = (stack_base + 65536ULL) & ~0xFULL;

    UINT64 bi_base = alloc_low_pages(1); /* bir sayfa <1GB */
    if (!bi_base) { puts("low bootinfo yok\r\n"); return (EFI_STATUS)(EFI_ERROR_MASK | 9); }
    struct k64_bootinfo *bi = (struct k64_bootinfo *)(UINTN)bi_base;
    mem_zero(bi, sizeof(*bi));
    bi->magic = K64_BOOT_MAGIC;
    bi->kernel_load_base = lo;
    bi->kernel_size = hi - lo;
    bi->stack_top = stack_top;
    bi->hw_mode = hwflag ? 1u : 0u;
    bi->gui_mode = guiflag ? 1u : 0u;
    bi->i3conf_addr = conf_page;
    bi->i3conf_size = (UINT32)conf_size;
    k64_parse_madt(bi, SystemTable);
    puts("SMP MADT lapic_count="); putdec(bi->lapic_count); puts("\r\n");
    {
        EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = 0;
        if (EFI_ERROR(BS->LocateProtocol((EFI_GUID *)&gEfiGraphicsOutputProtocolGuid,
                                          0, (void **)&gop))) gop = 0;
        /* 1080p hedef: GOP mod listesinde 1920x1080x32 varsa sec; yoksa
         * mevcut (OVMF varsayilan) modu koru. SetMode bootinfo'dan once. */
        if (gop && gop->Mode && gop->Mode->MaxMode) {
            UINT32 want = 0xFFFFFFFFu;
            UINT32 fallback = gop->Mode->Mode;
            for (UINT32 i = 0; i < gop->Mode->MaxMode; i++) {
                UINTN msz = 0; EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *mi = 0;
                if (EFI_ERROR(gop->QueryMode(gop, i, &msz, &mi)) || !mi) continue;
                if (mi->HorizontalResolution == 1920 &&
                    mi->VerticalResolution == 1080 && mi->PixelFormat < 2) {
                    want = i; break;
                }
            }
            if (want != 0xFFFFFFFFu && want != fallback) {
                if (EFI_ERROR(gop->SetMode(gop, want))) {
                    puts("GOP SetMode(1920x1080) basarisiz, mevcut mod\r\n");
                } else {
                    puts("GOP 1920x1080 modu secildi\r\n");
                }
            } else if (want == 0xFFFFFFFFu) {
                puts("GOP 1920x1080 modu yok, mevcut mod\r\n");
            }
        }
        if (!gop || !gop->Mode || !gop->Mode->Info || !gop->Mode->FrameBufferBase) {
            puts("GOP yok (seri/VGA fallback)\r\n");
        } else {
            bi->fb_base = gop->Mode->FrameBufferBase;
            bi->fb_width = gop->Mode->Info->HorizontalResolution;
            bi->fb_height = gop->Mode->Info->VerticalResolution;
            bi->fb_pitch = gop->Mode->Info->PixelsPerScanLine * 4u;
            bi->fb_bpp = 32;
            g_fb = (volatile UINT8 *)(UINTN)bi->fb_base;
            g_fb_w = bi->fb_width; g_fb_h = bi->fb_height; g_fb_pitch = bi->fb_pitch;
            g_fb_cols = g_fb_w / 8; g_fb_rows = g_fb_h / 16;
            g_fb_cx = 0; g_fb_cy = 0; g_fb_ready = 1;
            fb_clear();
            puts("charOS64 UEFI loader + kernel64\r\n");
            puts("KASLR="); puthex(load_base); puts("\r\n");
            puts("GOP fb="); puthex(bi->fb_base); puts(" ");
            putdec(bi->fb_width); puts("x"); putdec(bi->fb_height);
            puts(" pitch="); putdec(bi->fb_pitch); puts("\r\n");
        }
    }

    /* Memory map + ExitBootServices (harita anahtarı tazeleme döngüsü) */
    UINTN mmap_sz = 0, map_key = 0, desc_sz = 0;
    UINT32 desc_ver = 0;
    st = BS->GetMemoryMap(&mmap_sz, 0, &map_key, &desc_sz, &desc_ver);
    mmap_sz += 16 * 64;
    EFI_MEMORY_DESCRIPTOR *mmap = 0;
    st = BS->AllocatePool(EfiLoaderData, mmap_sz, (void **)&mmap);
    if (EFI_ERROR(st)) { puts("mmap pool yok\r\n"); return st; }

    int exited = 0;
    puts("ExitBootServices + long mode'a gecis...\r\n");
    for (int tries = 0; tries < 8; tries++) {
        st = BS->GetMemoryMap(&mmap_sz, mmap, &map_key, &desc_sz, &desc_ver);
        if (st == EFI_BUFFER_TOO_SMALL) {
            BS->FreePool(mmap);
            mmap_sz += 32 * 64;
            st = BS->AllocatePool(EfiLoaderData, mmap_sz, (void **)&mmap);
            if (EFI_ERROR(st)) break;
            continue;
        }
        if (EFI_ERROR(st)) break;
        bi->mmap_count = 0;
        if (desc_sz && mmap) {
            UINTN n = mmap_sz / desc_sz;
            for (UINTN i = 0; i < n; i++) {
                EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)mmap + i * desc_sz);
                UINT64 b = d->PhysicalStart;
                UINT64 l = d->NumberOfPages * 4096ULL;
                if (b >= (1ULL << 32)) continue;
                if (b + l > (1ULL << 32)) l = (1ULL << 32) - b;
                bi_add_range(bi, b, l, (d->Type == EfiConventionalMemory) ? 1u : 2u);
            }
        }
        st = BS->ExitBootServices(ImageHandle, map_key);
        if (!EFI_ERROR(st)) { exited = 1; break; }
    }
    if (!exited) { puts("ExitBootServices hata\r\n"); return (EFI_STATUS)(EFI_ERROR_MASK | 4); }
    g_bs_active = 0; /* ConOut boot service artik cagrilmaz; fb dogrudan */
    puts("ExitBootServices OK -> kernel64 entry\r\n");
    uefi_call64((void (*)(void *))entry, bi, (void *)stack_top);
    for (;;) { __asm__ volatile("hlt"); }
}
