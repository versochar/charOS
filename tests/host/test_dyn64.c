/* Faz 3.2: dinamik ELF64 çekirdeği host testi.
 * ELF başlık/segment doğrulama, W^X/taşma reddi, SysV/GNU hash sembol
 * sayımı, sembol arama, RELA relokasyon uygulama ve güvenlik hataları.
 * Çalıştırma: make test-dyn64 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "user64/dyn64.h"

static int fails = 0;
#define CHECK(c, msg) do { \
    if (!(c)) { printf("FAIL %s\n", msg); fails++; } \
    else { printf("PASS %s\n", msg); } \
} while (0)

static void w16(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
}
static void w32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}
static void w64(unsigned char *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (unsigned char)(v >> (i * 8));
}

static void build_elf(unsigned char *e, uint32_t ph0_flags, uint64_t ph0_vaddr,
                      uint64_t ph0_memsz, int w_x) {
    memset(e, 0, 0x400);
    e[0] = 0x7f; e[1] = 'E'; e[2] = 'L'; e[3] = 'F';
    e[4] = 2; /* ELF64 */ e[5] = 1; /* LE */ e[6] = 1;
    w16(e + 16, 3);          /* ET_DYN */
    w16(e + 18, 62);         /* x86-64 */
    w32(e + 20, 1);
    w64(e + 24, 0x1000);     /* entry */
    w64(e + 32, 64);         /* phoff */
    w16(e + 52, 64);         /* ehsize */
    w16(e + 54, 56);         /* phentsize */
    w16(e + 56, 2);          /* phnum */
    /* PT_LOAD 0 */
    unsigned char *ph = e + 64;
    w32(ph + 0, 1);
    w32(ph + 4, w_x ? 7u : ph0_flags); /* R W X gerekiyorsa */
    w64(ph + 8, 0);
    w64(ph + 16, ph0_vaddr);
    w64(ph + 24, ph0_vaddr);
    w64(ph + 32, 0x200);
    w64(ph + 40, ph0_memsz);
    w64(ph + 48, 0x1000);
    /* PT_LOAD 1: RX kucuk segment */
    ph = e + 120;
    w32(ph + 0, 1);
    w32(ph + 4, 5);
    w64(ph + 8, 0x200);
    w64(ph + 16, 0x1000);
    w64(ph + 24, 0x1000);
    w64(ph + 32, 0x100);
    w64(ph + 40, 0x100);
    w64(ph + 48, 0x1000);
}

static void build_dyn(unsigned char *dyn, int n) {
    memset(dyn, 0, 16 * 16);
    long tags[8] = { 1, 14, 5, 6, 10, 11, 0, 0 };
    uint64_t vals[8] = { 1, 1, 0x2000, 0x2100, 0x40, 24, 0, 0 };
    for (int i = 0; i < n; i++) {
        w64(dyn + i * 16, (uint64_t)tags[i]);
        w64(dyn + i * 16 + 8, vals[i]);
    }
}

/* Symtab: 4 sembol x 24B, strtab */
static void build_syms(unsigned char *sym, unsigned char *str) {
    memset(sym, 0, 4 * 24);
    memset(str, 0, 64);
    memcpy(str, "\0local_abs\0ext_puts\0app_fn\0", 27);
    /* sym[0] null */
    w32(sym + 24 + 0, 1);        /* st_name: "local_abs" */
    sym[24 + 4] = 0x00;          /* STB_LOCAL, STT_NOTYPE */
    w16(sym + 24 + 6, 0xFFF1);   /* SHN_ABS */
    w64(sym + 24 + 8, 0x1111);
    w32(sym + 48 + 0, 11);       /* "ext_puts" */
    sym[48 + 4] = 0x10;          /* STB_GLOBAL, STT_OBJECT */
    w16(sym + 48 + 6, 1);
    w64(sym + 48 + 8, 0x2222);
    w32(sym + 72 + 0, 20);       /* "app_fn" */
    sym[72 + 4] = 0x12;          /* STB_GLOBAL, STT_FUNC */
    w16(sym + 72 + 6, 2);
    w64(sym + 72 + 8, 0x3333);
}

static int resolver(void *ctx, const char *name, u64 *out) {
    int *calls = (int *)ctx;
    (*calls)++;
    if (!strcmp(name, "ext_puts")) { *out = 0x7788000ULL; return 0; }
    if (!strcmp(name, "puts")) { *out = 0x9900000ULL; return 0; }
    if (!strcmp(name, "app_fn")) { *out = 0x3344000ULL; return 0; }
    return -1;
}
static int resolver_ver(void *ctx, const char *name, u32 symidx, u64 *out) {
    int *calls = (int *)ctx;
    (*calls)++;
    if (symidx == 2 && !strcmp(name, "ext_puts")) {
        *out = 0x7788001ULL;
        return 0;
    }
    return -1;
}

static u64 ifunc_cb(void *ctx, u64 resolver_addr) {
    int *calls = (int *)ctx;
    (*calls)++;
    return resolver_addr + 0xABC0000ULL;
}

int main(void) {
    unsigned char e[0x400];
    u64 span = 0;
    u16 phnum = 0;

    build_elf(e, 6, 0, 0x400, 0);
    CHECK(dyn64_validate_image(e, sizeof(e), &span, &phnum) == 0 &&
          phnum == 2 && span == 0x2000, "ELF64 ET_DYN dogrulama");
    u64 ent = 0; u16 etype = 0;
    CHECK(dyn64_check_ehdr(e, sizeof(e), &etype, &ent) == 0 &&
          etype == 3 && ent == 0x1000, "ehdr alanlari");

    e[0] = 'X';
    CHECK(dyn64_validate_image(e, sizeof(e), &span, &phnum) != 0,
          "bozuk magic red");
    build_elf(e, 6, 0, 0x400, 0);
    e[4] = 1;
    CHECK(dyn64_validate_image(e, sizeof(e), &span, &phnum) != 0,
          "ELF32 sinifi red");
    build_elf(e, 6, 0, 0x400, 0);
    w16(e + 18, 3);
    CHECK(dyn64_validate_image(e, sizeof(e), &span, &phnum) != 0,
          "yanlis makine red");
    build_elf(e, 6, 0, 0x400, 0);
    CHECK(dyn64_validate_image(e, 80, &span, &phnum) != 0,
          "kesik program basliklari red");
    build_elf(e, 6, 0, 0x400, 0);
    w64(e + 64 + 16, 0xFFFFFFFFFFFFF000ULL);
    w64(e + 64 + 40, 0x2000);
    CHECK(dyn64_validate_image(e, sizeof(e), &span, &phnum) != 0,
          "vaddr+memsz tasmasi red");
    build_elf(e, 6, 0, 0x400, 1);
    CHECK(dyn64_validate_image(e, sizeof(e), &span, &phnum) != 0,
          "W+X segment red");
    build_elf(e, 6, 0, 0x400, 0);
    w64(e + 64 + 32, 0x500); /* filesz > memsz */
    CHECK(dyn64_validate_image(e, sizeof(e), &span, &phnum) != 0,
          "filesz>memsz red");

    unsigned char dyn[16 * 16];
    build_dyn(dyn, 7);
    u64 v = 0;
    CHECK(dyn64_find_dyn(dyn, sizeof(dyn), DYN64_DT_STRTAB, &v) == 0 &&
          v == 0x2000, "DT_STRTAB oku");
    CHECK(dyn64_find_dyn(dyn, sizeof(dyn), DYN64_DT_SONAME, &v) == 0 &&
          v == 1, "DT_SONAME oku");
    CHECK(dyn64_find_dyn(dyn, sizeof(dyn), DYN64_DT_RUNPATH, &v) != 0,
          "olmayan DT red");
    char sbuf[32];
    CHECK(dyn64_copy_str("abcdef", 7, 2, sbuf, sizeof(sbuf)) == 0 &&
          !strcmp(sbuf, "cdef"), "strtab kopya");
    CHECK(dyn64_copy_str("abc", 3, 2, sbuf, sizeof(sbuf)) != 0,
          "NUL'suz strtab red");

    /* SysV hash: nbucket=1, nchain=4, bucket[0]=1, chain dizisi */
    unsigned char hash[32];
    memset(hash, 0, sizeof(hash));
    w32(hash + 0, 1); w32(hash + 4, 4);
    w32(hash + 8 + 0, 1);   /* bucket */
    w32(hash + 12 + 0, 0); w32(hash + 12 + 4, 0);
    w32(hash + 12 + 8, 0); w32(hash + 12 + 12, 0);
    u32 nsym = 0;
    CHECK(dyn64_hash_nsym(hash, sizeof(hash), &nsym) == 0 && nsym == 4,
          "SysV hash nsym");

    /* GNU hash: nbucket=1, symoffset=1, bloom=1, bloom_shift=0 */
    unsigned char ghash[64];
    memset(ghash, 0, sizeof(ghash));
    w32(ghash + 0, 1); w32(ghash + 4, 1);
    w32(ghash + 8, 1); w32(ghash + 12, 0);
    w64(ghash + 16, 0); /* bloom */
    w32(ghash + 24, 1); /* bucket[0]=1 */
    /* chain[0] index 1: 0x00000001 => next=0, end bit 0? son eleman end=1 */
    w32(ghash + 28, 3u); /* end bit=1, index=1 */
    CHECK(dyn64_gnu_hash_nsym(ghash, sizeof(ghash), &nsym) == 0 && nsym == 2,
          "GNU hash nsym");

    unsigned char sym[4 * 24], str[64];
    build_syms(sym, str);
    u64 sv = 0; u8 bind = 0, type = 0; u16 shndx = 0;
    CHECK(dyn64_find_symbol(sym, 24, 4, str, 64, "app_fn", &sv, &bind,
                            &type, &shndx) == 0 && sv == 0x3333 &&
          bind == 1 && type == 2 && shndx == 2, "dynsym app_fn");
    CHECK(dyn64_find_symbol(sym, 24, 4, str, 64, "ext_puts", &sv, 0, 0, 0) == 0 &&
          sv == 0x2222, "dynsym ext_puts");
    CHECK(dyn64_find_symbol(sym, 24, 4, str, 64, "yok", &sv, 0, 0, 0) != 0,
          "dynsym olmayan red");

    /* RELA: RELATIVE, GLOB_DAT, JUMP_SLOT, 64, NONE */
    unsigned char image[0x4000];
    memset(image, 0xCC, sizeof(image));
    unsigned char rela[7 * 24];
    memset(rela, 0, sizeof(rela));
    /* 0: RELATIVE off 0x1000 addend 0x123 */
    w64(rela + 0, 0x1000); w64(rela + 8, 8); w64(rela + 16, 0x123);
    /* 1: GLOB_DAT off 0x1008 sym 2 addend 0 */
    w64(rela + 24, 0x1008); w64(rela + 32, (2ULL << 32) | 6); w64(rela + 40, 0);
    /* 2: JUMP_SLOT off 0x1010 sym 3 addend 0 */
    w64(rela + 48, 0x1010); w64(rela + 56, (3ULL << 32) | 7); w64(rela + 64, 0);
    /* 3: R_X86_64_64 off 0x1018 sym 3 addend 5 */
    w64(rela + 72, 0x1018); w64(rela + 80, (3ULL << 32) | 1); w64(rela + 88, 5);
    /* 4: NONE */
    w64(rela + 96, 0x1020); w64(rela + 104, 0); w64(rela + 112, 0);
    /* 5: RELATIVE 0x1028 addend -0x10 */
    w64(rela + 120, 0x1028); w64(rela + 128, 8); w64(rela + 136, (uint64_t)-16);
    u64 base = (u64)(uintptr_t)image;
    int calls = 0;
    u64 applied = 0, skipped = 0;
    int rr = dyn64_apply_rela(rela, 6 * 24, 24, base, sizeof(image),
                              4, sym, 24, str, 64, resolver, &calls,
                              &applied, &skipped);
    CHECK(rr == 0 && applied == 5 && skipped == 1 && calls == 3,
          "RELA temel turler uygulandi");
    CHECK(*(u64 *)(image + 0x1000) == base + 0x123, "RELATIVE degeri");
    CHECK(*(u64 *)(image + 0x1008) == 0x7788000ULL, "GLOB_DAT cozumu");
    CHECK(*(u64 *)(image + 0x1010) == 0x3344000ULL, "JUMP_SLOT cozumu");
    CHECK(*(u64 *)(image + 0x1018) == 0x3344005ULL, "R_X86_64_64 + addend");
    CHECK(*(u64 *)(image + 0x1028) == base - 16, "negatif addend");

    memset(image, 0, sizeof(image));
    /* desteklenmeyen reloc tipi */
    w64(rela + 0, 0x1000); w64(rela + 8, 2); w64(rela + 16, 0);
    CHECK(dyn64_apply_rela(rela, 24, 24, base, sizeof(image), 4, sym, 24,
                           str, 64, resolver, &calls, 0, 0) != 0,
          "desteklenmeyen reloc red");
    /* hedef araligi disi */
    w64(rela + 0, 0x5000); w64(rela + 8, 8); w64(rela + 16, 0);
    CHECK(dyn64_apply_rela(rela, 24, 24, base, sizeof(image), 4, sym, 24,
                           str, 64, resolver, &calls, 0, 0) != 0,
          "reloc offset tasmasi red");
    /* bilinmeyen sembol */
    w64(rela + 0, 0x1000); w64(rela + 8, (2ULL << 32) | 6);
    w64(rela + 16, 0);
    sym[48 + 0] = 11; /* ext_puts -> bilinmeyen ad degil; 0'a cevir */
    w32(sym + 48 + 0, 0);
    CHECK(dyn64_apply_rela(rela, 24, 24, base, sizeof(image), 4, sym, 24,
                           str, 64, resolver, &calls, 0, 0) != 0,
          "bos sembol adi red");

    /* PC32, IRELATIVE ve REL testleri */
    w32(sym + 48, 11); /* ext_puts adini geri yukle (onceki red testi sifirlamisti) */
    memset(image, 0, sizeof(image));
    memset(rela, 0, sizeof(rela));
    w64(rela + 0, 0x1000); w64(rela + 8, (2ULL << 32) | 2); w64(rela + 16, 0);
    /* ext_puts (0x7788000) + 0 - (base + 0x1000) */
    CHECK(dyn64_apply_rela(rela, 24, 24, base, sizeof(image), 4, sym, 24,
                           str, 64, resolver, &calls, 0, 0) == 0 &&
          (u32)(*(u32 *)(image + 0x1000)) == (u32)(0x7788000ULL - (base + 0x1000)),
          "R_X86_64_PC32");
    memset(image, 0, sizeof(image));
    w64(rela + 0, 0x1000); w64(rela + 8, 37); w64(rela + 16, 0x200);
    calls = 0;
    CHECK(dyn64_apply_rela_ex(rela, 24, 24, base, sizeof(image), 4, sym, 24,
                              str, 64, resolver, &calls, ifunc_cb, 0, 0) == 0 &&
          *(u64 *)(image + 0x1000) == base + 0x200 + 0xABC0000ULL &&
          calls == 1, "R_X86_64_IRELATIVE ifunc");
    /* REL: ndx tablosu, addend hedefte */
    unsigned char rel[32];
    memset(rel, 0, sizeof(rel));
    memset(image, 0, sizeof(image));
    w64(rel + 0, 0x1000); w64(rel + 8, 8); /* RELATIVE, A=0x20 hedefte */
    *(u64 *)(image + 0x1000) = 0x20;
    w64(rel + 16, 0x1020); w64(rel + 24, (2ULL << 32) | 6); /* GLOB_DAT, A=0 */
    CHECK(dyn64_apply_rel(rel, 32, 16, base, sizeof(image), 4, sym, 24,
                          str, 64, resolver, &calls, ifunc_cb, 0, 0) == 0 &&
          *(u64 *)(image + 0x1000) == base + 0x20 &&
          *(u64 *)(image + 0x1020) == 0x7788000ULL,
          "DT_REL RELATIVE + GLOB_DAT");

    /* versiyonlu cozucu: symidx cagriya aktarilir */
    memset(image, 0, sizeof(image));
    memset(rela, 0, sizeof(rela));
    w64(rela + 0, 0x1000); w64(rela + 8, (2ULL << 32) | 7);
    w64(rela + 16, 0);
    calls = 0;
    CHECK(dyn64_apply_rela_exv(rela, 24, 24, base, sizeof(image), 4,
                               sym, 24, str, 64, resolver, resolver_ver,
                               &calls, 0, 0, 0) == 0 &&
          *(u64 *)(image + 0x1000) == 0x7788001ULL && calls == 1,
          "versiyonlu cozucu symidx aktarimi");
    if (fails) { printf("SONUC: %d FAIL\n", fails); return 1; }
    printf("SONUC: TUMU PASS\n");
    return 0;
}
