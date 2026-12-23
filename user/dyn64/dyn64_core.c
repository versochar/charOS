/* Faz 3.2: dinamik ELF64 çekirdeği (syscall içermeyen, host-test edilebilir).
 * Bounds/taşma denetimli header/segment/dynamic/symtab/RELA yardımcıları.
 * W^X: PF_W ve PF_X aynı PT_LOAD segmentinde reddedilir. */
#include "user64/charos64.h"
#include "user64/dyn64.h"

u16 dyn64_rd16(const u8 *p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}
u32 dyn64_rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
u64 dyn64_rd64(const u8 *p) {
    u64 v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | (u64)p[i];
    return v;
}
static void dyn64_wr64(u64 addr, u64 v) {
    volatile u8 *p = (volatile u8 *)addr;
    for (int i = 0; i < 8; i++) p[i] = (u8)(v >> (i * 8));
}
static void dyn64_wr32(u64 addr, u32 v) {
    volatile u8 *p = (volatile u8 *)addr;
    for (int i = 0; i < 4; i++) p[i] = (u8)(v >> (i * 8));
}
static u64 dyn64_ld_mem64(u64 addr) {
    const u8 *p = (const u8 *)addr;
    u64 v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | (u64)p[i];
    return v;
}
static u32 dyn64_ld_mem32(u64 addr) {
    const u8 *p = (const u8 *)addr;
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

int dyn64_check_ehdr(const u8 *buf, u64 len, u16 *out_type, u64 *out_entry) {
    if (!buf || len < 64) return -1;
    if (buf[0] != 0x7f || buf[1] != 'E' || buf[2] != 'L' || buf[3] != 'F')
        return -2;
    if (buf[4] != 2 || buf[5] != 1) return -3; /* ELF64, little-endian */
    u16 type = dyn64_rd16(buf + 16);
    if (type != DYN64_ET_EXEC && type != DYN64_ET_DYN) return -4;
    if (dyn64_rd16(buf + 18) != 62) return -5; /* EM_X86_64 */
    if (out_type) *out_type = type;
    if (out_entry) *out_entry = dyn64_rd64(buf + 24);
    return 0;
}

int dyn64_get_phdr(const u8 *buf, u64 len, u16 idx, u32 *type, u32 *flags,
                   u64 *off, u64 *vaddr, u64 *filesz, u64 *memsz) {
    if (!buf || len < 64) return -1;
    u64 phoff = dyn64_rd64(buf + 32);
    u16 phentsize = dyn64_rd16(buf + 54);
    u16 phnum = dyn64_rd16(buf + 56);
    if (phentsize < 56 || phnum == 0 || phnum > 32) return -2;
    if (idx >= phnum) return -3;
    if (phoff > len || (u64)phentsize * (u64)phnum > len - phoff) return -4;
    const u8 *ph = buf + phoff + (u64)idx * (u64)phentsize;
    if (type) *type = dyn64_rd32(ph + 0);
    if (flags) *flags = dyn64_rd32(ph + 4);
    if (off) *off = dyn64_rd64(ph + 8);
    if (vaddr) *vaddr = dyn64_rd64(ph + 16);
    if (filesz) *filesz = dyn64_rd64(ph + 32);
    if (memsz) *memsz = dyn64_rd64(ph + 40);
    return 0;
}

int dyn64_validate_image(const u8 *buf, u64 len, u64 *load_span, u16 *phnum) {
    if (dyn64_check_ehdr(buf, len, 0, 0) != 0) return -1;
    u16 phentsize = dyn64_rd16(buf + 54);
    u16 n = dyn64_rd16(buf + 56);
    if (phentsize < 56 || n == 0 || n > 32) return -2;
    u64 phoff = dyn64_rd64(buf + 32);
    if (phoff > len || (u64)phentsize * (u64)n > len - phoff) return -3;
    u64 hi = 0;
    int loads = 0;
    for (u16 i = 0; i < n; i++) {
        u32 type = 0, flags = 0;
        u64 off = 0, vaddr = 0, filesz = 0, memsz = 0;
        if (dyn64_get_phdr(buf, len, i, &type, &flags, &off, &vaddr,
                           &filesz, &memsz) != 0) return -4;
        if (type != DYN64_PT_LOAD) continue;
        loads++;
        if (filesz > memsz) return -5;
        if (off > len || filesz > len - off) return -6;
        if (vaddr > (~0ULL) - memsz) return -7;
        if ((flags & (DYN64_PF_W | DYN64_PF_X)) == (DYN64_PF_W | DYN64_PF_X))
            return -8; /* W^X ihlali */
        u64 end = vaddr + memsz;
        if (end > hi) hi = end;
    }
    if (loads == 0 || hi == 0) return -9;
    if (hi > DYN64_MAX_LOAD_SPAN) return -10;
    u64 span = (hi + 4095ULL) & ~4095ULL;
    if (span < hi) return -11;
    if (load_span) *load_span = span;
    if (phnum) *phnum = n;
    return 0;
}

int dyn64_find_dyn(const u8 *dyn, u64 dynsz, i64 tag, u64 *out_val) {
    if (!dyn) return -1;
    for (u64 off = 0; off + 16 <= dynsz; off += 16) {
        i64 t = (i64)dyn64_rd64(dyn + off);
        if (t == 0) break;
        if (t == tag) {
            if (out_val) *out_val = dyn64_rd64(dyn + off + 8);
            return 0;
        }
    }
    return -2;
}

int dyn64_copy_str(const char *strtab, u64 strsz, u64 off, char *out, u32 max) {
    if (!strtab || !out || max == 0 || off >= strsz) return -1;
    u32 i = 0;
    while (i + 1 < max && off + i < strsz && strtab[off + i]) {
        out[i] = strtab[off + i];
        i++;
    }
    if (off + i >= strsz || strtab[off + i] != 0) return -2;
    out[i] = 0;
    return 0;
}

int dyn64_hash_nsym(const u8 *hash, u64 len, u32 *out_nsym) {
    if (!hash || len < 8) return -1;
    u32 nbucket = dyn64_rd32(hash);
    u32 nchain = dyn64_rd32(hash + 4);
    if (nbucket == 0 || nchain == 0 || nchain > 65535u) return -2;
    u64 need = 8ULL + (u64)nbucket * 4ULL + (u64)nchain * 4ULL;
    if (need < 8 || need > len) return -3;
    if (out_nsym) *out_nsym = nchain;
    return 0;
}

int dyn64_gnu_hash_nsym(const u8 *hash, u64 len, u32 *out_nsym) {
    if (!hash || len < 16) return -1;
    u32 nbuckets = dyn64_rd32(hash);
    u32 symoffset = dyn64_rd32(hash + 4);
    u32 bloom_size = dyn64_rd32(hash + 8);
    if (nbuckets == 0 || bloom_size == 0) return -2;
    u64 bloom_bytes = (u64)bloom_size * 8ULL;
    u64 bucket_off = 16ULL + bloom_bytes;
    if (bucket_off < bloom_bytes) return -3;
    u64 buckets_bytes = (u64)nbuckets * 4ULL;
    u64 chains_off = bucket_off + buckets_bytes;
    if (chains_off < bucket_off || chains_off > len) return -4;
    u32 nsym = symoffset;
    for (u32 b = 0; b < nbuckets; b++) {
        u32 first = dyn64_rd32(hash + bucket_off + (u64)b * 4ULL);
        if (first == 0) continue;
        if (first < symoffset) return -5;
        u32 idx = first - symoffset;
        for (;;) {
            u64 coff = chains_off + (u64)idx * 4ULL;
            if (coff + 4 > len) return -6;
            u32 val = dyn64_rd32(hash + coff);
            u32 cur = symoffset + idx + 1u;
            if (cur > nsym) nsym = cur;
            if (val & 1u) break;
            idx++;
        }
    }
    if (out_nsym) *out_nsym = nsym;
    return 0;
}

int dyn64_symbol_name(const u8 *symtab, u64 syment, u32 idx,
                      const u8 *strtab, u64 strsz, char *out, u32 max) {
    if (!symtab || !strtab || !out || max == 0 || syment < 24) return -1;
    const u8 *sym = symtab + (u64)idx * syment;
    u32 nameoff = dyn64_rd32(sym);
    if (nameoff == 0) return -2;
    return dyn64_copy_str((const char *)strtab, strsz, nameoff, out, max);
}

int dyn64_find_symbol(const u8 *symtab, u64 syment, u32 nsym,
                      const u8 *strtab, u64 strsz, const char *name,
                      u64 *out_value, u8 *out_bind, u8 *out_type,
                      u16 *out_shndx) {
    if (!symtab || !strtab || !name || syment < 24 || nsym == 0) return -1;
    char cur[128];
    for (u32 i = 1; i < nsym; i++) {
        const u8 *sym = symtab + (u64)i * syment;
        u8 info = sym[4];
        u8 bind = (u8)(info >> 4);
        u8 type = (u8)(info & 0x0Fu);
        u16 shndx = dyn64_rd16(sym + 6);
        if (shndx == 0) continue; /* tanimsiz */
        if (bind != 1 && bind != 2) continue; /* GLOBAL/WEAK */
        if (dyn64_symbol_name(symtab, syment, i, strtab, strsz,
                              cur, sizeof(cur)) != 0) continue;
        int j = 0;
        while (cur[j] && cur[j] == name[j]) j++;
        if (!cur[j] && !name[j]) {
            if (out_value) *out_value = dyn64_rd64(sym + 8);
            if (out_bind) *out_bind = bind;
            if (out_type) *out_type = type;
            if (out_shndx) *out_shndx = shndx;
            return 0;
        }
    }
    return -2;
}

static int dyn64_apply_one(u64 where, u64 base, u32 type, u32 symidx,
                           i64 addend, u32 nsym, const u8 *symtab, u64 syment,
                           const u8 *strtab, u64 strsz,
                           dyn64_resolve_fn resolve,
                           dyn64_resolve_ver_fn resolve_ver,
                           void *ctx, dyn64_ifunc_fn ifunc, int *skipped_out)
{
    if (type == DYN64_R_NONE) { (*skipped_out)++; return 0; }
    if (type == DYN64_R_RELATIVE) {
        dyn64_wr64(where, base + (u64)addend);
        return 0;
    }
    if (type == DYN64_R_IRELATIVE) {
        if (!ifunc) return -7;
        u64 resaddr = base + (u64)addend;
        u64 res = ifunc(ctx, resaddr);
        dyn64_wr64(where, res);
        return 0;
    }
    if (type == DYN64_R_GLOB_DAT || type == DYN64_R_JUMP_SLOT ||
        type == DYN64_R_64 || type == DYN64_R_PC32) {
        if ((!resolve && !resolve_ver) || !symtab || !strtab ||
            symidx == 0 || symidx >= nsym)
            return -4;
        char name[128];
        if (dyn64_symbol_name(symtab, syment, symidx, strtab, strsz,
                              name, sizeof(name)) != 0) return -5;
        u64 sval = 0;
        if (resolve_ver) {
            if (resolve_ver(ctx, name, symidx, &sval) != 0) return -6;
        } else {
            if (resolve(ctx, name, &sval) != 0) return -6;
        }
        if (type == DYN64_R_PC32) {
            u64 val = sval + (u64)addend - where;
            dyn64_wr32(where, (u32)val);
        } else {
            u64 val = sval + (u64)addend;
            dyn64_wr64(where, val);
        }
        return 0;
    }
    return -7;
}

int dyn64_apply_rela_exv(const u8 *rela, u64 relasz, u64 relaent,
                         u64 base, u64 map_size, u32 nsym,
                         const u8 *symtab, u64 syment,
                         const u8 *strtab, u64 strsz,
                         dyn64_resolve_fn resolve,
                         dyn64_resolve_ver_fn resolve_ver,
                         void *ctx, dyn64_ifunc_fn ifunc,
                         u64 *applied_out, u64 *skipped_out) {
    if (!rela || relaent < 24 || relasz == 0) return -1;
    u64 applied = 0, skipped = 0;
    for (u64 off = 0; off + relaent <= relasz; off += relaent) {
        const u8 *r = rela + off;
        u64 roff = dyn64_rd64(r);
        u64 rinfo = dyn64_rd64(r + 8);
        i64 addend = (i64)dyn64_rd64(r + 16);
        u32 type = (u32)(rinfo & 0xFFFFFFFFULL);
        u32 symidx = (u32)(rinfo >> 32);
        u64 width = (type == DYN64_R_PC32) ? 4ULL : 8ULL;
        if (roff > map_size || map_size - roff < width) return -2;
        u64 where = base + roff;
        if (where < base) return -3;
        int rc = dyn64_apply_one(where, base, type, symidx, addend, nsym,
                                 symtab, syment, strtab, strsz, resolve,
                                 resolve_ver, ctx, ifunc, (int *)&skipped);
        if (rc != 0) return rc;
        if (type != DYN64_R_NONE) applied++;
    }
    if (applied_out) *applied_out = applied;
    if (skipped_out) *skipped_out = skipped;
    return 0;
}

int dyn64_apply_rela_ex(const u8 *rela, u64 relasz, u64 relaent,
                        u64 base, u64 map_size, u32 nsym,
                        const u8 *symtab, u64 syment,
                        const u8 *strtab, u64 strsz,
                        dyn64_resolve_fn resolve, void *ctx,
                        dyn64_ifunc_fn ifunc,
                        u64 *applied_out, u64 *skipped_out) {
    return dyn64_apply_rela_exv(rela, relasz, relaent, base, map_size, nsym,
                                symtab, syment, strtab, strsz, resolve, 0,
                                ctx, ifunc, applied_out, skipped_out);
}

int dyn64_apply_rela(const u8 *rela, u64 relasz, u64 relaent,
                     u64 base, u64 map_size, u32 nsym,
                     const u8 *symtab, u64 syment,
                     const u8 *strtab, u64 strsz,
                     dyn64_resolve_fn resolve, void *ctx,
                     u64 *applied_out, u64 *skipped_out) {
    return dyn64_apply_rela_ex(rela, relasz, relaent, base, map_size, nsym,
                               symtab, syment, strtab, strsz, resolve, ctx,
                               0, applied_out, skipped_out);
}

int dyn64_apply_relv(const u8 *rel, u64 relsz, u64 relent,
                     u64 base, u64 map_size, u32 nsym,
                     const u8 *symtab, u64 syment,
                     const u8 *strtab, u64 strsz,
                     dyn64_resolve_fn resolve,
                     dyn64_resolve_ver_fn resolve_ver,
                     void *ctx, dyn64_ifunc_fn ifunc,
                     u64 *applied_out, u64 *skipped_out) {
    if (!rel || relent < 16 || relsz == 0) return -1;
    u64 applied = 0, skipped = 0;
    for (u64 off = 0; off + relent <= relsz; off += relent) {
        const u8 *r = rel + off;
        u64 roff = dyn64_rd64(r);
        u64 rinfo = dyn64_rd64(r + 8);
        u32 type = (u32)(rinfo & 0xFFFFFFFFULL);
        u32 symidx = (u32)(rinfo >> 32);
        if (type == DYN64_R_NONE) { skipped++; continue; }
        u64 width = (type == DYN64_R_PC32) ? 4ULL : 8ULL;
        if (roff > map_size || map_size - roff < width) return -2;
        u64 where = base + roff;
        if (where < base) return -3;
        i64 addend;
        if (type == DYN64_R_PC32)
            addend = (i64)(int)(u32)dyn64_ld_mem32(where);
        else
            addend = (i64)dyn64_ld_mem64(where);
        int rc = dyn64_apply_one(where, base, type, symidx, addend, nsym,
                                 symtab, syment, strtab, strsz, resolve,
                                 resolve_ver, ctx, ifunc, (int *)&skipped);
        if (rc != 0) return rc;
        applied++;
    }
    if (applied_out) *applied_out = applied;
    if (skipped_out) *skipped_out = skipped;
    return 0;
}

int dyn64_apply_rel(const u8 *rel, u64 relsz, u64 relent,
                    u64 base, u64 map_size, u32 nsym,
                    const u8 *symtab, u64 syment,
                    const u8 *strtab, u64 strsz,
                    dyn64_resolve_fn resolve, void *ctx,
                    dyn64_ifunc_fn ifunc,
                    u64 *applied_out, u64 *skipped_out) {
    return dyn64_apply_relv(rel, relsz, relent, base, map_size, nsym,
                            symtab, syment, strtab, strsz, resolve, 0,
                            ctx, ifunc, applied_out, skipped_out);
}
