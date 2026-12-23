/* Faz 3.2: charOS userland dinamik ELF64 yükleyicisi (ldso64).
 * Statik GUI blob olarak çalışır; /boot/apps altındaki ET_DYN uygulama ve
 * paylaşımlı kütüphaneleri yükler, DT_NEEDED zincirini çözer, RELA
 * relokasyonlarını uygular, segmentleri W^X mprotect ile korur ve uygulama
 * girişine gerçek argc/argv/envp düzeniyle atlar. */
#include "user64/charos64.h"
#include "user64/dyn64.h"

#define LD_MAX_MODS 12
#define LD_MAX_SEGS 12
#define LD_MAX_RELRO 4
#define LD_MAX_NEEDED 8

struct ld_seg { u64 vaddr, memsz; u32 flags; };
struct ld_mod {
    int used;
    int relocated;
    int init_called;
    int refcount;
    char path[96];
    char name[64];
    u64 base;
    u64 span;
    u64 entry;
    const u8 *dyn;
    u64 dynsz;
    const u8 *strtab;
    u64 strsz;
    const u8 *symtab;
    u64 syment;
    u32 nsym;
    u64 rela, relasz, relaent;
    u64 rel, relsz, relent;
    u64 jmprel, pltrelsz;
    u64 pltgot;
    int bind_now;
    const u8 *versym;
    u64 verneed, verdef;
    u32 verneednum, verdefnum;
    u64 init, init_array, init_arraysz;
    u64 tls_block;
    i64 tls_offset;
    u64 tls_img;
    u64 tls_filesz, tls_memsz;
    char rpath[160];
    int rpath_run;
    int nseg;
    struct ld_seg seg[LD_MAX_SEGS];
    int nrelro;
    struct ld_seg relro[LD_MAX_RELRO];
    int ndeps;
    int deps[LD_MAX_NEEDED];
};

static struct ld_mod g_mods[LD_MAX_MODS];
static int g_nmods;
static char g_libpath[240] = "/boot/apps:/lib:/usr/lib";
static char g_env_libpath[240];
static char g_env_store[512];
static int g_env_store_used;
static char *g_extra_env[8];
static int g_extra_env_count;
static char g_err[160];
static int g_inited;
static const char *g_envp[64];
static char g_env_ld[280];
static int g_exec_mode; /* Faz 3.11: kernel execve yapilandirilmis argv/envp */

struct ld_builtin { const char *name; u64 addr; };
static struct ld_builtin g_builtins[8];
static u8 *g_tls_arena;
static u64 g_tls_fs_base;
static u64 g_tls_top;
static u64 g_tls_mod_base[LD_MAX_MODS];
static int ld64_tls_init(void);
static int ld64_tls_alloc(int slot, u64 img, u64 filesz, u64 memsz,
                          u64 align, u64 *block_out, i64 *off_out);
static int ld64_search_dir_list(const char *dirs, const char *name,
                                const char *origin, char *out, int max);
static int ld64_in_image(u64 base, u64 span, u64 addr, u64 len);
extern void ld64_plt_resolve(void);
u64 ld64_plt_resolve_c(u64 slot, u64 reloc_index);
static void *ldso_dlopen_builtin(const char *path, int flags);
static void *ldso_dlsym_builtin(void *h, const char *name);
static int ldso_dlclose_builtin(void *h);
static char *ldso_dlerror_builtin(void);

static void *ldso_dlopen_builtin(const char *path, int flags)
{
    (void)flags;
    if (!path || !path[0]) {
        u_puts("[LD] dlopen: bos yol\n");
        return 0;
    }
    char full[160];
    if (path[0] == '/') {
        int i = 0;
        while (path[i] && i < 159) { full[i] = path[i]; i++; }
        full[i] = 0;
    } else {
        /* Arama: LD_LIBRARY_PATH -> g_libpath -> /boot/apps */
        int found = 0;
        if (g_env_libpath[0])
            found = ld64_search_dir_list(g_env_libpath, path, "/boot/apps",
                                         full, sizeof(full)) == 0;
        if (!found)
            found = ld64_search_dir_list(g_libpath, path, "/boot/apps",
                                         full, sizeof(full)) == 0;
        if (!found)
            found = ld64_search_dir_list("/boot/apps", path, "/boot/apps",
                                         full, sizeof(full)) == 0;
        if (!found) {
            u_puts("[LD] dlopen bulunamadi: ");
            u_puts(path);
            u_puts("\n");
            return 0;
        }
    }
    int slot = -1;
    for (int i = 0; i < g_nmods; i++) {
        if (!g_mods[i].used) continue;
        int j = 0;
        while (g_mods[i].path[j] && g_mods[i].path[j] == full[j]) j++;
        if (!g_mods[i].path[j] && !full[j]) {
            g_mods[i].refcount++;
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        u_puts("[LD] dlopen yukleniyor: ");
        u_puts(full);
        u_puts("\n");
        /* forward declaration asagida */
        extern int ld64_load_dynamic(const char *path);
        slot = ld64_load_dynamic(full);
    }
    if (slot < 0) {
        u_puts("[LD] dlopen basarisiz: ");
        u_puts(full);
        u_puts("\n");
        return 0;
    }
    if (!g_mods[slot].init_called) {
        g_mods[slot].init_called = 1;
        if (g_mods[slot].init) {
            void (*fn)(void) = (void (*)(void))g_mods[slot].init;
            fn();
        }
        if (g_mods[slot].init_array && g_mods[slot].init_arraysz >= 8) {
            u64 *arr = (u64 *)(unsigned long)g_mods[slot].init_array;
            u64 n = g_mods[slot].init_arraysz / 8;
            for (u64 i = 0; i < n; i++)
                if (arr[i]) { void (*fn)(void) = (void (*)(void))(unsigned long)arr[i]; fn(); }
        }
    }
    return (void *)(u64)(slot + 1);
}

static int ld64_find_sym_in_mod(int slot, const char *name, u64 *addr)
{
    struct ld_mod *m = &g_mods[slot];
    u64 val = 0;
    if (dyn64_find_symbol(m->symtab, m->syment, m->nsym, m->strtab, m->strsz,
                          name, &val, 0, 0, 0) == 0) {
        *addr = m->base + val;
        return 0;
    }
    return -1;
}

static int ld64_str_eq(const char *a, const char *b)
{
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}

static int ld64_builtin_sym(const char *name, u64 *addr)
{
    for (int i = 0; i < 8; i++) {
        if (!g_builtins[i].name) continue;
        if (ld64_str_eq(g_builtins[i].name, name)) {
            *addr = g_builtins[i].addr;
            return 0;
        }
    }
    return -1;
}

static int ld64_global_sym(const char *name, u64 *addr)
{
    if (ld64_builtin_sym(name, addr) == 0) return 0;
    for (int i = 0; i < g_nmods; i++) {
        if (!g_mods[i].used) continue;
        if (ld64_find_sym_in_mod(i, name, addr) == 0) return 0;
    }
    return -1;
}

static int ld64_ver_lookup_def(const struct ld_mod *m, u16 ndx,
                               char *out, u32 max)
{
    if (!m->verdef || !m->verdefnum || !m->strtab) return -1;
    u64 off = m->verdef;
    for (u32 i = 0; i < m->verdefnum && i < 1024; i++) {
        if (!ld64_in_image(m->base, m->span, off, 20)) return -1;
        const u8 *e = (const u8 *)(unsigned long)off;
        u16 vdx = dyn64_rd16(e + 4);
        u32 aux = dyn64_rd32(e + 12);
        u32 next = dyn64_rd32(e + 16);
        if ((vdx & 0x7fffu) == (ndx & 0x7fffu)) {
            u64 rel = off - m->base;
            if (aux > m->span - rel) return -1;
            u64 aoff = off + aux;
            if (!ld64_in_image(m->base, m->span, aoff, 8)) return -1;
            const u8 *a = (const u8 *)(unsigned long)aoff;
            u32 nameoff = dyn64_rd32(a);
            if (dyn64_copy_str((const char *)m->strtab, m->strsz,
                               nameoff, out, max) != 0) return -1;
            return 0;
        }
        if (!next) break;
        u64 rel = off - m->base;
        if (next > m->span - rel) return -1;
        off += next;
    }
    return -1;
}

static int ld64_ver_lookup_need(const struct ld_mod *m, u16 ndx,
                                char *out, u32 max)
{
    if (!m->verneed || !m->verneednum || !m->strtab) return -1;
    u64 off = m->verneed;
    for (u32 i = 0; i < m->verneednum && i < 1024; i++) {
        if (!ld64_in_image(m->base, m->span, off, 16)) return -1;
        const u8 *e = (const u8 *)(unsigned long)off;
        u16 cnt = dyn64_rd16(e + 2);
        u32 aux = dyn64_rd32(e + 8);
        u32 next = dyn64_rd32(e + 12);
        u64 rel = off - m->base;
        if (aux > m->span - rel) return -1;
        u64 aoff = off + aux;
        for (u32 j = 0; j < cnt && j < 1024; j++) {
            if (!ld64_in_image(m->base, m->span, aoff, 16)) return -1;
            const u8 *a = (const u8 *)(unsigned long)aoff;
            u16 other = dyn64_rd16(a + 6);
            u32 nameoff = dyn64_rd32(a + 8);
            u32 vnext = dyn64_rd32(a + 12);
            if ((other & 0x7fffu) == (ndx & 0x7fffu)) {
                if (dyn64_copy_str((const char *)m->strtab, m->strsz,
                                   nameoff, out, max) != 0) return -1;
                return 0;
            }
            if (!vnext) break;
            u64 arel = aoff - m->base;
            if (vnext > m->span - arel) return -1;
            aoff += vnext;
        }
        if (!next) break;
        rel = off - m->base;
        if (next > m->span - rel) return -1;
        off += next;
    }
    return -1;
}

/* 0=versiyon adi, 1=versiyonsuz/global, -1=bozuk tablo */
static int ld64_ver_from_versym(const struct ld_mod *m, u32 idx,
                                char *out, u32 max)
{
    if (!m->versym) return 1;
    if (idx >= m->nsym) return -1;
    u16 vi = (u16)(dyn64_rd16(m->versym + (u64)idx * 2ULL) & 0x7fffu);
    if (vi <= 1) return 1;
    if (ld64_ver_lookup_need(m, vi, out, max) == 0) return 0;
    if (ld64_ver_lookup_def(m, vi, out, max) == 0) return 0;
    return -1;
}

static int ld64_find_sym_ver(int slot, const char *name, const char *req_ver,
                             u64 *addr)
{
    const struct ld_mod *m = &g_mods[slot];
    if (!m->used || !m->symtab || !m->strtab) return -1;
    char cur[128];
    for (u32 idx = 1; idx < m->nsym; idx++) {
        const u8 *sp = m->symtab + (u64)idx * m->syment;
        u8 bind = (u8)(sp[4] >> 4);
        u16 shndx = dyn64_rd16(sp + 6);
        if (shndx == 0 || (bind != 1 && bind != 2)) continue;
        if (dyn64_symbol_name(m->symtab, m->syment, idx, m->strtab,
                              m->strsz, cur, sizeof(cur)) != 0) continue;
        if (!ld64_str_eq(cur, name)) continue;
        if (!req_ver || !req_ver[0]) {
            *addr = m->base + dyn64_rd64(sp + 8);
            return 0;
        }
        char pv[96];
        if (ld64_ver_from_versym(m, idx, pv, sizeof(pv)) != 0) continue;
        if (!ld64_str_eq(pv, req_ver)) continue;
        *addr = m->base + dyn64_rd64(sp + 8);
        return 0;
    }
    return -1;
}

static int ld64_find_sym_unver(int slot, const char *name, u64 *addr)
{
    const struct ld_mod *m = &g_mods[slot];
    if (!m->used || !m->symtab || !m->strtab) return -1;
    char cur[128];
    for (u32 idx = 1; idx < m->nsym; idx++) {
        const u8 *sp = m->symtab + (u64)idx * m->syment;
        u8 bind = (u8)(sp[4] >> 4);
        u16 shndx = dyn64_rd16(sp + 6);
        if (shndx == 0 || (bind != 1 && bind != 2)) continue;
        if (m->versym) {
            u16 vi = (u16)(dyn64_rd16(m->versym + (u64)idx * 2ULL) & 0x7fffu);
            if (vi > 1) continue;
        }
        if (dyn64_symbol_name(m->symtab, m->syment, idx, m->strtab,
                              m->strsz, cur, sizeof(cur)) != 0) continue;
        if (!ld64_str_eq(cur, name)) continue;
        *addr = m->base + dyn64_rd64(sp + 8);
        return 0;
    }
    return -1;
}

static int ld64_resolve_for_slot(int slot, const char *name, u32 symidx,
                                 u64 *addr)
{
    char req[96];
    req[0] = 0;
    int vr = 1;
    if (slot >= 0 && slot < g_nmods && g_mods[slot].used)
        vr = ld64_ver_from_versym(&g_mods[slot], symidx, req, sizeof(req));
    if (vr < 0) return -1;
    if (vr == 1) return ld64_global_sym(name, addr);
    for (int i = 0; i < g_nmods; i++) {
        if (!g_mods[i].used) continue;
        if (ld64_find_sym_ver(i, name, req, addr) == 0) return 0;
    }
    /* geriye uyumluluk: surumsuz saglayici (builtin veya eski DSO) */
    if (ld64_builtin_sym(name, addr) == 0) return 0;
    for (int i = 0; i < g_nmods; i++) {
        if (!g_mods[i].used) continue;
        if (ld64_find_sym_unver(i, name, addr) == 0) return 0;
    }
    return -1;
}

static int ld64_resolve_ver_cb(void *ctx, const char *name, u32 symidx,
                               u64 *addr)
{
    int slot = (int)(long)ctx - 1;
    if (slot < 0 || slot >= g_nmods) return -1;
    return ld64_resolve_for_slot(slot, name, symidx, addr);
}

static int ld64_resolve_cb(void *ctx, const char *name, u64 *addr)
{
    (void)ctx;
    return ld64_global_sym(name, addr);
}

static void *ldso_dlsym_builtin(void *h, const char *name)
{
    if (!h || !name || !name[0]) return 0;
    int slot = (int)(u64)h - 1;
    if (slot < 0 || slot >= g_nmods || !g_mods[slot].used) return 0;
    u64 addr = 0;
    if (ld64_find_sym_in_mod(slot, name, &addr) == 0)
        return (void *)(unsigned long)addr;
    if (ld64_global_sym(name, &addr) == 0)
        return (void *)(unsigned long)addr;
    return 0;
}

static int ld64_release_module(int slot);

static int ld64_unload_module(int slot)
{
    if (slot < 0 || slot >= g_nmods || !g_mods[slot].used) return 0;
    struct ld_mod *m = &g_mods[slot];
    int nd = m->ndeps;
    int deps[LD_MAX_NEEDED];
    if (nd > LD_MAX_NEEDED) nd = LD_MAX_NEEDED;
    for (int i = 0; i < nd; i++) deps[i] = m->deps[i];
    u64 base = m->base, span = m->span;
    char nm[64];
    int ni = 0;
    while (ni < 63 && m->name[ni]) { nm[ni] = m->name[ni]; ni++; }
    nm[ni] = 0;
    m->used = 0;
    m->refcount = 0;
    for (int i = 0; i < nd; i++)
        if (deps[i] >= 0 && deps[i] != slot) (void)ld64_release_module(deps[i]);
    if (span) (void)u_munmap((void *)(unsigned long)base, span);
    for (int i = 0; i < (int)sizeof(g_mods[slot]); i++)
        ((u8 *)&g_mods[slot])[i] = 0;
    while (g_nmods > 0 && !g_mods[g_nmods - 1].used) g_nmods--;
    u_puts("[LD] dlclose unload "); u_puts(nm); u_puts("\n");
    return 0;
}

static int ld64_release_module(int slot)
{
    if (slot < 0 || slot >= g_nmods || !g_mods[slot].used) return 0;
    if (g_mods[slot].refcount > 0) g_mods[slot].refcount--;
    if (g_mods[slot].refcount > 0) return 0;
    return ld64_unload_module(slot);
}

static int ldso_dlclose_builtin(void *h)
{
    if (!h) return -1;
    int slot = (int)(u64)h - 1;
    if (slot < 0 || slot >= g_nmods || !g_mods[slot].used) return -1;
    return ld64_release_module(slot);
}

static char *ldso_dlerror_builtin(void) { return g_err; }

static int ld64_in_image(u64 base, u64 span, u64 addr, u64 len)
{
    if (addr < base) return 0;
    u64 off = addr - base;
    if (off > span || len > span - off) return 0;
    return 1;
}

static int ld64_read_file(const char *path, u8 **out, u64 *outsz)
{
    long fd = u_open(path, O_RDONLY);
    if (fd < 0) { u_puts("[LD] open fail "); u_puts(path); u_puts("\n"); return -1; }
    struct stat st;
    for (int i = 0; i < (int)sizeof(st); i++) ((u8 *)&st)[i] = 0;
    if (u_fstat((int)fd, &st) != 0 || st.st_size == 0 || st.st_size > 512ULL * 1024) {
        u_puts("[LD] fstat fail "); u_puts(path); u_puts(" sz="); u_print_dec(st.st_size); u_puts("\n");
        (void)u_close((int)fd);
        return -2;
    }
    u64 size = st.st_size;
    long va = u_mmap(size);
    if (va < 0) { (void)u_close((int)fd); return -3; }
    u8 *buf = (u8 *)(unsigned long)va;
    u64 done = 0;
    while (done < size) {
        long n = u_pread((int)fd, buf + done, (unsigned long)(size - done));
        if (n <= 0) break;
        done += (u64)n;
    }
    (void)u_close((int)fd);
    if (done != size) {
        u_puts("[LD] read fail "); u_puts(path); u_puts(" done="); u_print_dec(done);
        u_puts(" size="); u_print_dec(size); u_puts("\n");
        (void)u_munmap(buf, size);
        return -4;
    }
    *out = buf;
    *outsz = size;
    return 0;
}

static int ld64_read_small(const char *path, char *buf, u64 max)
{
    long fd = u_open(path, O_RDONLY);
    if (fd < 0) return -1;
    u64 done = 0;
    while (done + 1 < max) {
        long n = u_pread((int)fd, buf + done, (unsigned long)(max - 1 - done));
        if (n <= 0) break;
        done += (u64)n;
    }
    (void)u_close((int)fd);
    buf[done] = 0;
    return done > 0 ? (int)done : -1;
}

static int ld64_cache_lookup(const char *name, char *out, int max)
{
    static char cache[2048];
    static int loaded = 0;
    static int clen = -1;
    if (!loaded) {
        loaded = 1;
        clen = ld64_read_small("/boot/apps/ld.so.cache", cache, sizeof(cache));
    }
    if (clen <= 0) return -1;
    int i = 0;
    while (i < clen) {
        int ls = i;
        while (i < clen && cache[i] != '\n') i++;
        int le = i;
        if (i < clen) i++;
        int k = ls;
        int nl = 0;
        while (k < le && cache[k] != ' ' && cache[k] != '\t') { nl++; k++; }
        if (nl == 0) continue;
        while (k < le && (cache[k] == ' ' || cache[k] == '\t')) k++;
        int pl = le - k;
        if (pl <= 0) continue;
        char *pname = cache + ls;
        int j = 0;
        while (j < nl && pname[j] == name[j]) j++;
        if (j == nl && name[j] == 0) {
            int n = pl < max - 1 ? pl : max - 1;
            for (int z = 0; z < n; z++) out[z] = cache[k + z];
            out[n] = 0;
            return 0;
        }
    }
    return -1;
}

static int ld64_expand_origin(const char *dir, const char *origin,
                              char *out, int max)
{
    int oi = 0;
    for (int i = 0; dir[i] && oi < max - 1; ) {
        if (dir[i] == '$' && dir[i + 1] == 'O' && dir[i + 2] == 'R' &&
            dir[i + 3] == 'I' && dir[i + 4] == 'G' && dir[i + 5] == 'I' &&
            dir[i + 6] == 'N') {
            for (int j = 0; origin[j] && oi < max - 1; j++) out[oi++] = origin[j];
            i += 7;
        } else {
            out[oi++] = dir[i++];
        }
    }
    out[oi] = 0;
    return oi;
}

static int ld64_dir_of(const char *path, char *out, int max)
{
    int last = -1;
    for (int i = 0; path[i]; i++) if (path[i] == '/') last = i;
    if (last < 0) { out[0] = '.'; out[1] = 0; return 0; }
    if (last == 0) { out[0] = '/'; out[1] = 0; return 0; }
    int n = last < max - 1 ? last : max - 1;
    for (int i = 0; i < n; i++) out[i] = path[i];
    out[n] = 0;
    return n;
}

static int ld64_search_dir_list(const char *dirs, const char *name,
                                const char *origin, char *out, int max)
{
    const char *p = dirs;
    while (p && *p) {
        int len = 0;
        while (p[len] && p[len] != ':') len++;
        char raw[128], exp[160], cand[192];
        int rn = len < 127 ? len : 127;
        for (int i = 0; i < rn; i++) raw[i] = p[i];
        raw[rn] = 0;
        ld64_expand_origin(raw, origin, exp, sizeof(exp));
        int oi = 0;
        for (int i = 0; exp[i] && oi < 180; i++) cand[oi++] = exp[i];
        if (oi > 0 && cand[oi - 1] != '/') cand[oi++] = '/';
        for (int i = 0; name[i] && oi < 191; i++) cand[oi++] = name[i];
        cand[oi] = 0;
        long fd = u_open(cand, O_RDONLY);
        if (fd >= 0) {
            (void)u_close((int)fd);
            int n = oi < max - 1 ? oi : max - 1;
            for (int i = 0; i < n; i++) out[i] = cand[i];
            out[n] = 0;
            return 0;
        }
        p += len;
        if (*p == ':') p++;
    }
    return -1;
}

static int ld64_resolve_needed(const struct ld_mod *m, const char *need,
                               char *out, int max)
{
    if (need[0] == '/') {
        int n = 0;
        while (need[n] && n < max - 1) { out[n] = need[n]; n++; }
        out[n] = 0;
        return 0;
    }
    char origin[96];
    ld64_dir_of(m->path, origin, sizeof(origin));
    /* Sirayla: DT_RPATH -> LD_LIBRARY_PATH -> DT_RUNPATH -> cache -> varsayilan */
    if (m->rpath[0] && !m->rpath_run)
        if (ld64_search_dir_list(m->rpath, need, origin, out, max) == 0) return 0;
    if (g_env_libpath[0])
        if (ld64_search_dir_list(g_env_libpath, need, origin, out, max) == 0) return 0;
    if (m->rpath[0] && m->rpath_run)
        if (ld64_search_dir_list(m->rpath, need, origin, out, max) == 0) return 0;
    if (ld64_cache_lookup(need, out, max) == 0) {
        long fd = u_open(out, O_RDONLY);
        if (fd >= 0) { (void)u_close((int)fd); return 0; }
    }
    if (ld64_search_dir_list(g_libpath, need, origin, out, max) == 0) return 0;
    if (ld64_search_dir_list("/boot/apps", need, origin, out, max) == 0) return 0;
    return -1;
}

static int ld64_relocate(int slot);

static int ld64_parse_and_map(const char *path, int slot)
{
    u8 *file = 0;
    u64 fsize = 0;
    if (ld64_read_file(path, &file, &fsize) != 0) return -1;
    u16 etype = 0;
    u64 entry = 0;
    int ehc = dyn64_check_ehdr(file, fsize, &etype, &entry);
    if (ehc != 0 || etype != DYN64_ET_DYN) {
        u_puts("[LD] ehdr fail "); u_puts(path); u_puts(" ehc="); u_print_dec((u64)(-ehc));
        u_puts(" type="); u_print_dec(etype); u_puts(" b0="); u_print_hex(file[0]);
        u_puts("\n");
        (void)u_munmap(file, fsize);
        return -2;
    }
    u64 span = 0;
    u16 phnum = 0;
    int vrc = dyn64_validate_image(file, fsize, &span, &phnum);
    if (vrc != 0) {
        u_puts("[LD] validate fail "); u_puts(path); u_puts(" rc="); u_print_dec((u64)(-vrc)); u_puts("\n");
        (void)u_munmap(file, fsize);
        return -3;
    }
    /* Segment ve dynamic bilgilerini topla */
    struct ld_mod tmp;
    for (int i = 0; i < (int)sizeof(tmp); i++) ((u8 *)&tmp)[i] = 0;
    int nload = 0, nrelro = 0;
    u64 dvaddr = 0, dmemsz = 0;
    int have_dyn = 0, have_interp = 0;
    u64 tls_vaddr = 0, tls_filesz = 0, tls_memsz = 0, tls_align = 0;
    int have_tls = 0;
    for (u16 i = 0; i < phnum; i++) {
        u32 type = 0, flags = 0;
        u64 off = 0, va = 0, fz = 0, mz = 0;
        if (dyn64_get_phdr(file, fsize, i, &type, &flags, &off, &va, &fz, &mz) != 0) {
            (void)u_munmap(file, fsize);
            return -4;
        }
        if (type == DYN64_PT_TLS) {
            if (fz > mz || fz > 65536ULL || mz > 65536ULL) {
                (void)u_munmap(file, fsize);
                return -20;
            }
            have_tls = 1;
            tls_vaddr = va; tls_filesz = fz; tls_memsz = mz;
            u64 phoff = dyn64_rd64(file + 32);
            u16 phes = dyn64_rd16(file + 54);
            tls_align = dyn64_rd64(file + phoff + (u64)i * phes + 48);
        }
        if (type == DYN64_PT_INTERP) {
            if (off > fsize || fz > fsize - off || fz == 0 || fz > 64) {
                (void)u_munmap(file, fsize);
                return -21;
            }
            const char *want = "/lib/ld64.so.1";
            const u8 *ip = file + off;
            int k = 0, ok = 1;
            while (want[k]) {
                if ((u64)k >= fz || ip[k] != (u8)want[k]) { ok = 0; break; }
                k++;
            }
            if (!ok || (u64)k >= fz || ip[k] != 0) {
                (void)u_munmap(file, fsize);
                return -21;
            }
            have_interp = 1;
        }
        if (type == DYN64_PT_LOAD) {
            if (nload >= LD_MAX_SEGS) { (void)u_munmap(file, fsize); return -5; }
            tmp.seg[nload].vaddr = va;
            tmp.seg[nload].memsz = mz;
            tmp.seg[nload].flags = flags;
            nload++;
        } else if (type == DYN64_PT_DYNAMIC) {
            dvaddr = va; dmemsz = mz; have_dyn = 1;
        } else if (type == DYN64_PT_GNU_RELRO) {
            if (nrelro < LD_MAX_RELRO) {
                tmp.relro[nrelro].vaddr = va;
                tmp.relro[nrelro].memsz = mz;
                nrelro++;
            }
        }
    }
    if (have_tls && (tls_vaddr > span || tls_filesz > span - tls_vaddr)) {
        (void)u_munmap(file, fsize);
        return -20;
    }
    if (!have_dyn || dmemsz < 16) { (void)u_munmap(file, fsize); return -6; }
    if (entry != 0 && !have_interp) { (void)u_munmap(file, fsize); return -22; }
    tmp.nseg = nload;
    tmp.nrelro = nrelro;

    /* ASLR: rastgele kucuk bosluk + sayfa hizali taban */
    u8 rnd[8];
    for (int i = 0; i < 8; i++) rnd[i] = 0;
    (void)u_getrandom(rnd, 8);
    u64 rv = 0;
    for (int i = 7; i >= 0; i--) rv = (rv << 8) | rnd[i];
    u64 gap = ((rv >> 12) % 32ULL) * 4096ULL;
    if (gap) {
        long g = u_mmap(gap);
        if (g < 0) { (void)u_munmap(file, fsize); return -7; }
    }
    long b = u_mmap(span);
    if (gap) (void)u_munmap((void *)(unsigned long)(b < 0 ? 0 : (u64)b - gap), gap);
    if (b < 0) { (void)u_munmap(file, fsize); return -8; }
    u64 base = (u64)b;
    /* PT_LOAD kopyala */
    for (int i = 0; i < nload; i++) {
        /* ham phdr'den off/filesz gerek; yeniden tara */
    }
    for (u16 i = 0; i < phnum; i++) {
        u32 type = 0, flags = 0;
        u64 off = 0, va = 0, fz = 0, mz = 0;
        (void)dyn64_get_phdr(file, fsize, i, &type, &flags, &off, &va, &fz, &mz);
        if (type != DYN64_PT_LOAD || mz == 0) continue;
        u8 *dst = (u8 *)(unsigned long)(base + va);
        for (u64 j = 0; j < fz; j++) dst[j] = file[off + j];
        for (u64 j = fz; j < mz; j++) dst[j] = 0;
    }
    /* Dynamic tablo (biasli VA) */
    const u8 *dyn = (const u8 *)(unsigned long)(base + dvaddr);
    u64 strtab_v = 0, strsz = 0, symtab_v = 0, syment = 24;
    u64 hash_v = 0, gnu_v = 0;
    u64 rela_v = 0, relasz = 0, relaent = 24;
    u64 rel_v = 0, relsz = 0, relent = 16;
    u64 jmprel_v = 0, pltrelsz = 0, pltgot_v = 0;
    int bind_now = 0;
    u64 versym_v = 0, verneed_v = 0, verdef_v = 0;
    u32 verneednum = 0, verdefnum = 0;
    u64 init_v = 0, initarr_v = 0, initarrsz = 0;
    u64 need_off[LD_MAX_NEEDED];
    int nneed = 0;
    u64 soname_off = 0, rpath_off = 0, runpath_off = 0;
    int has_soname = 0, has_rpath = 0, has_runpath = 0;
    for (u64 off = 0; off + 16 <= dmemsz; off += 16) {
        i64 tag = (i64)dyn64_rd64(dyn + off);
        u64 val = dyn64_rd64(dyn + off + 8);
        if (tag == 0) break;
        switch (tag) {
        case DYN64_DT_NEEDED:
            if (nneed >= LD_MAX_NEEDED) { (void)u_munmap(file, fsize); return -9; }
            need_off[nneed++] = val;
            break;
        case DYN64_DT_STRTAB: strtab_v = val; break;
        case DYN64_DT_STRSZ: strsz = val; break;
        case DYN64_DT_SYMTAB: symtab_v = val; break;
        case DYN64_DT_SYMENT: syment = val; break;
        case DYN64_DT_HASH: hash_v = val; break;
        case DYN64_DT_GNU_HASH: gnu_v = val; break;
        case DYN64_DT_RELA: rela_v = val; break;
        case DYN64_DT_RELASZ: relasz = val; break;
        case DYN64_DT_RELAENT: relaent = val; break;
        case DYN64_DT_REL: rel_v = val; break;
        case DYN64_DT_RELSZ: relsz = val; break;
        case DYN64_DT_RELENT: relent = val; break;
        case DYN64_DT_JMPREL: jmprel_v = val; break;
        case DYN64_DT_PLTRELSZ: pltrelsz = val; break;
        case DYN64_DT_PLTGOT: pltgot_v = val; break;
        case DYN64_DT_BIND_NOW: bind_now = 1; break;
        case DYN64_DT_FLAGS: if (val & 8ULL) bind_now = 1; break;
        case DYN64_DT_FLAGS_1: if (val & 1ULL) bind_now = 1; break;
        case DYN64_DT_VERSYM: versym_v = val; break;
        case DYN64_DT_VERNEED: verneed_v = val; break;
        case DYN64_DT_VERNEEDNUM: verneednum = (u32)val; break;
        case DYN64_DT_VERDEF: verdef_v = val; break;
        case DYN64_DT_VERDEFNUM: verdefnum = (u32)val; break;
        case DYN64_DT_INIT: init_v = val; break;
        case DYN64_DT_INIT_ARRAY: initarr_v = val; break;
        case DYN64_DT_INIT_ARRAYSZ: initarrsz = val; break;
        case DYN64_DT_SONAME: soname_off = val; has_soname = 1; break;
        case DYN64_DT_RPATH: rpath_off = val; has_rpath = 1; break;
        case DYN64_DT_RUNPATH: runpath_off = val; has_runpath = 1; break;
        default: break;
        }
    }
    const u8 *strtab = (const u8 *)(unsigned long)(base + strtab_v);
    const u8 *symtab = (const u8 *)(unsigned long)(base + symtab_v);
    if (!strtab_v || !strsz || !symtab_v || syment < 24 ||
        !ld64_in_image(base, span, (u64)(unsigned long)strtab, strsz) ||
        !ld64_in_image(base, span, (u64)(unsigned long)symtab, syment)) {
        (void)u_munmap(file, fsize);
        return -10;
    }
    u32 nsym = 0;
    if (hash_v && ld64_in_image(base, span, base + hash_v, 8)) {
        const u8 *h = (const u8 *)(unsigned long)(base + hash_v);
        u64 hlen = base + span - (u64)(unsigned long)h;
        if (dyn64_hash_nsym(h, hlen, &nsym) != 0) nsym = 0;
    }
    if (!nsym && gnu_v && ld64_in_image(base, span, base + gnu_v, 16)) {
        const u8 *h = (const u8 *)(unsigned long)(base + gnu_v);
        u64 hlen = base + span - (u64)(unsigned long)h;
        if (dyn64_gnu_hash_nsym(h, hlen, &nsym) != 0) nsym = 0;
    }
    /* GNU_HASH yalnizca ihrac edilen sembolleri sayar; ihracati olmayan
     * PIE/DSO'da nsym=symoffset kalir. .dynsym -> .dynstr araligi gercek
     * tablo ust sinirini verir; buyuk olani kullan. */
    if (strtab > symtab && syment >= 24) {
        u64 d = (u64)(unsigned long)strtab - (u64)(unsigned long)symtab;
        u64 gap_nsym = d / syment;
        if (gap_nsym > nsym && gap_nsym <= 65535ULL)
            nsym = (u32)gap_nsym;
    }
    if (nsym == 0 ||
        !ld64_in_image(base, span, (u64)(unsigned long)symtab,
                       (u64)nsym * syment)) {
        (void)u_munmap(file, fsize);
        return -11;
    }
    if (versym_v &&
        !ld64_in_image(base, span, base + versym_v, (u64)nsym * 2ULL)) {
        (void)u_munmap(file, fsize);
        return -27;
    }
    if (verneed_v && verneednum &&
        !ld64_in_image(base, span, base + verneed_v, 16)) {
        (void)u_munmap(file, fsize);
        return -28;
    }
    if (verdef_v && verdefnum &&
        !ld64_in_image(base, span, base + verdef_v, 20)) {
        (void)u_munmap(file, fsize);
        return -29;
    }
    if (relasz && (!rela_v || relaent < 24 ||
                   !ld64_in_image(base, span, base + rela_v, relasz))) {
        (void)u_munmap(file, fsize);
        return -12;
    }
    if (pltrelsz && (!jmprel_v ||
                     !ld64_in_image(base, span, base + jmprel_v, pltrelsz))) {
        (void)u_munmap(file, fsize);
        return -13;
    }
    if (pltrelsz && pltgot_v &&
        !ld64_in_image(base, span, base + pltgot_v, 24)) {
        (void)u_munmap(file, fsize);
        return -26;
    }
    if (relsz && (!rel_v || relent < 16 ||
                  !ld64_in_image(base, span, base + rel_v, relsz))) {
        (void)u_munmap(file, fsize);
        return -23;
    }
    if (initarrsz && (!initarr_v ||
                      !ld64_in_image(base, span, base + initarr_v, initarrsz))) {
        (void)u_munmap(file, fsize);
        return -14;
    }
    tmp.used = 1;
    tmp.refcount = 1;
    tmp.base = base;
    tmp.span = span;
    tmp.entry = base + entry;
    tmp.dyn = dyn; tmp.dynsz = dmemsz;
    tmp.strtab = strtab; tmp.strsz = strsz;
    tmp.symtab = symtab; tmp.syment = syment; tmp.nsym = nsym;
    tmp.rela = base + rela_v; tmp.relasz = relasz; tmp.relaent = relaent;
    tmp.rel = base + rel_v; tmp.relsz = relsz; tmp.relent = relent;
    tmp.jmprel = base + jmprel_v; tmp.pltrelsz = pltrelsz;
    tmp.pltgot = pltgot_v ? base + pltgot_v : 0;
    tmp.bind_now = bind_now;
    tmp.versym = versym_v ? (const u8 *)(unsigned long)(base + versym_v) : 0;
    tmp.verneed = verneed_v ? base + verneed_v : 0;
    tmp.verneednum = verneednum;
    tmp.verdef = verdef_v ? base + verdef_v : 0;
    tmp.verdefnum = verdefnum;
    tmp.init = init_v ? base + init_v : 0;
    tmp.init_array = initarr_v ? base + initarr_v : 0;
    tmp.init_arraysz = initarrsz;
    {
        int i = 0;
        while (path[i] && i < 95) { tmp.path[i] = path[i]; i++; }
        tmp.path[i] = 0;
    }
    if (has_soname)
        (void)dyn64_copy_str((const char *)strtab, strsz, soname_off,
                             tmp.name, sizeof(tmp.name));
    if (!tmp.name[0]) {
        const char *bs = path;
        for (int i = 0; path[i]; i++) if (path[i] == '/') bs = path + i + 1;
        int n = 0;
        while (bs[n] && n < 63) { tmp.name[n] = bs[n]; n++; }
        tmp.name[n] = 0;
    }
    if (has_runpath)
        (void)dyn64_copy_str((const char *)strtab, strsz, runpath_off,
                             tmp.rpath, sizeof(tmp.rpath));
    else if (has_rpath)
        (void)dyn64_copy_str((const char *)strtab, strsz, rpath_off,
                             tmp.rpath, sizeof(tmp.rpath));
    tmp.rpath_run = has_runpath ? 1 : 0;

    if (have_tls && tls_memsz) {
        if (ld64_tls_init() != 0) return -24;
        u64 blk = 0; i64 off = 0;
        if (ld64_tls_alloc(slot, base + tls_vaddr, tls_filesz, tls_memsz,
                           tls_align, &blk, &off) != 0) return -25;
        tmp.tls_block = blk;
        tmp.tls_offset = off;
        tmp.tls_img = base + tls_vaddr;
        tmp.tls_filesz = tls_filesz;
        tmp.tls_memsz = tls_memsz;
    }
    /* Modul kaydini dependency yuklemeden once yayinla (dongusel bagimlilik) */
    g_mods[slot] = tmp;
    /* Dosya tamponunu serbest birak */
    (void)u_munmap(file, fsize);
    /* DT_NEEDED zinciri */
    for (int i = 0; i < nneed; i++) {
        char need[96], resolved[160];
        if (dyn64_copy_str((const char *)strtab, strsz, need_off[i],
                           need, sizeof(need)) != 0) return -15;
        if (ld64_resolve_needed(&g_mods[slot], need, resolved,
                                sizeof(resolved)) != 0) {
            u_puts("[LD] bagimlilik bulunamadi: ");
            u_puts(need);
            u_puts("\n");
            return -16;
        }
        int dslot = -1;
        for (int k = 0; k < g_nmods; k++) {
            if (!g_mods[k].used) continue;
            int j = 0;
            while (g_mods[k].path[j] && g_mods[k].path[j] == resolved[j]) j++;
            if (!g_mods[k].path[j] && !resolved[j]) { dslot = k; break; }
        }
        if (dslot < 0) {
            if (g_nmods >= LD_MAX_MODS) return -17;
            dslot = g_nmods++;
            int drc = ld64_parse_and_map(resolved, dslot);
            if (drc < 0) {
                u_puts("[LD] dep fail "); u_puts(need);
                u_puts(" resolved="); u_puts(resolved);
                u_puts(" code="); u_print_dec((u64)(-drc));
                u_puts("\n");
                return -18;
            }
        } else {
            g_mods[dslot].refcount++;
        }
        if (g_mods[slot].ndeps >= LD_MAX_NEEDED) return -21;
        g_mods[slot].deps[g_mods[slot].ndeps++] = dslot;
    }
    if (ld64_relocate(slot) != 0) return -19;
    return slot;
}

static void ld64_mem_wr64(u64 addr, u64 v)
{
    volatile u8 *p = (volatile u8 *)addr;
    for (int i = 0; i < 8; i++) p[i] = (u8)(v >> (i * 8));
}

static int ld64_tls_init(void)
{
    if (g_tls_arena) return 0;
    long va = u_mmap(65536);
    if (va < 0) return -1;
    g_tls_arena = (u8 *)(unsigned long)va;
    /* x86_64 Variant II: FS:0 TCB sayfasi (self pointer) iceride kalmali;
     * TLS bloklari FS tabaninin altinda negatif ofsetlerde buyur. */
    g_tls_fs_base = (u64)va + 65536ULL - 4096ULL;
    g_tls_fs_base &= ~15ULL;
    g_tls_top = g_tls_fs_base;
    *((volatile u64 *)(unsigned long)g_tls_fs_base) = g_tls_fs_base;
    *((volatile u64 *)(unsigned long)(g_tls_fs_base + 8ULL)) = 0;
    return 0;
}

static int ld64_tls_alloc(int slot, u64 img, u64 filesz, u64 memsz,
                          u64 align, u64 *block_out, i64 *off_out)
{
    if (!memsz) { *block_out = 0; *off_out = 0; return 0; }
    if (slot < 0 || slot >= LD_MAX_MODS) return -1;
    if (align == 0) align = 16;
    if ((align & (align - 1)) || align > 4096) align = 16;
    if (g_tls_top < (u64)(unsigned long)g_tls_arena + memsz) return -1;
    u64 top = g_tls_top - memsz;
    top &= ~(align - 1ULL);
    if (top < (u64)(unsigned long)g_tls_arena) return -1;
    for (u64 i = 0; i < filesz; i++) ((u8 *)(unsigned long)top)[i] =
        ((const u8 *)(unsigned long)img)[i];
    for (u64 i = filesz; i < memsz; i++)
        ((u8 *)(unsigned long)top)[i] = 0;
    g_tls_top = top;
    g_tls_mod_base[slot] = top;
    *block_out = top;
    *off_out = (i64)(top - g_tls_fs_base);
    return 0;
}

struct ld_tls_index { u64 ti_module; u64 ti_offset; };
static void *ld64_tls_get_addr_impl(void *p)
{
    struct ld_tls_index *ti = (struct ld_tls_index *)p;
    if (!p || ti->ti_module >= LD_MAX_MODS) return 0;
    u64 fs = 0;
    __asm__ volatile("movq %%fs:0, %0" : "=r"(fs));
    if (!fs) fs = g_tls_fs_base;
    i64 rel = (i64)g_tls_mod_base[ti->ti_module] - (i64)g_tls_fs_base;
    return (void *)(unsigned long)((i64)fs + rel + (i64)ti->ti_offset);
}

/* Faz 3.5: pthread fiber'lari icin ayni TLS yerlesiminde yeni FS alani. */
static u64 ld64_tls_thread_create_impl(void)
{
    long va = u_mmap(65536);
    if (va < 0) return 0;
    u8 *arena = (u8 *)(unsigned long)va;
    for (u64 i = 0; i < 65536; i++) arena[i] = 0;
    u64 fs = ((u64)va + 65536ULL - 4096ULL) & ~15ULL;
    for (int k = 0; k < g_nmods; k++) {
        struct ld_mod *m = &g_mods[k];
        if (!m->used || !m->tls_memsz || !m->tls_img) continue;
        u64 dest = (u64)((i64)fs + m->tls_offset);
        u64 end = dest + m->tls_memsz;
        if (dest < (u64)arena || end > (u64)va + 65536ULL || end < dest) continue;
        for (u64 i = 0; i < m->tls_filesz; i++)
            ((u8 *)dest)[i] = ((const u8 *)m->tls_img)[i];
        for (u64 i = m->tls_filesz; i < m->tls_memsz; i++)
            ((u8 *)dest)[i] = 0;
    }
    *((volatile u64 *)fs) = fs;
    *((volatile u64 *)(fs + 8)) = 0;
    return fs;
}
static void ld64_tls_thread_free_impl(u64 fs)
{
    if (!fs || fs == g_tls_fs_base || (fs & 0xFFFULL)) return;
    u64 base = fs - (65536ULL - 4096ULL);
    (void)u_munmap((void *)(unsigned long)base, 65536);
}

static int ld64_lookup_def(const char *name, int skip_slot, int *owner_out,
                           u64 *val_out, u64 *size_out)
{
    char cur[128];
    for (int k = 0; k < g_nmods; k++) {
        struct ld_mod *m = &g_mods[k];
        if (k == skip_slot) continue;
        if (!m->used || !m->symtab || !m->strtab) continue;
        for (u32 i = 1; i < m->nsym; i++) {
            const u8 *sp = m->symtab + (u64)i * m->syment;
            u8 info = sp[4];
            u8 bind = (u8)(info >> 4);
            u16 shndx = dyn64_rd16(sp + 6);
            if (shndx == 0 || (bind != 1 && bind != 2)) continue;
            if (dyn64_symbol_name(m->symtab, m->syment, i, m->strtab,
                                  m->strsz, cur, sizeof(cur)) != 0) continue;
            int j = 0;
            while (cur[j] && cur[j] == name[j]) j++;
            if (!cur[j] && !name[j]) {
                *owner_out = k;
                *val_out = dyn64_rd64(sp + 8);
                *size_out = dyn64_rd64(sp + 16);
                return 0;
            }
        }
    }
    return -1;
}

static int ld64_apply_copy_rela(struct ld_mod *m, int slot)
{
    if (!m->relasz || !m->rela || m->relaent < 24) return 0;
    for (u64 off = 0; off + m->relaent <= m->relasz; off += m->relaent) {
        u8 *r = (u8 *)(unsigned long)(m->rela + off);
        u64 rinfo = dyn64_rd64(r + 8);
        u32 type = (u32)(rinfo & 0xFFFFFFFFULL);
        if (type != DYN64_R_COPY) continue;
        u32 sym = (u32)(rinfo >> 32);
        u64 roff = dyn64_rd64(r);
        if (sym == 0 || sym >= m->nsym || m->syment < 24) return -1;
        char nm[128];
        if (dyn64_symbol_name(m->symtab, m->syment, sym, m->strtab,
                              m->strsz, nm, sizeof(nm)) != 0) return -1;
        int owner = -1; u64 pval = 0, psize = 0;
        if (ld64_lookup_def(nm, slot, &owner, &pval, &psize) != 0) return -1;
        u64 tsize = dyn64_rd64(m->symtab + (u64)sym * m->syment + 16);
        u64 sz = psize > tsize ? psize : tsize;
        if (sz == 0) return -1;
        if (roff > m->span || m->span - roff < sz) return -1;
        struct ld_mod *pm = &g_mods[owner];
        if (pval > pm->span || pm->span - pval < sz) return -1;
        u64 src = pm->base + pval, dst = m->base + roff;
        for (u64 i = 0; i < sz; i++)
            ((volatile u8 *)(unsigned long)dst)[i] =
                ((const volatile u8 *)(unsigned long)src)[i];
        *(volatile u32 *)(r + 8) = 0; /* core pass'inde R_NONE */
    }
    return 0;
}

static int ld64_apply_tls_rela(struct ld_mod *m, int slot)
{
    if (!m->relasz || !m->rela || m->relaent < 24) return 0;
    for (u64 off = 0; off + m->relaent <= m->relasz; off += m->relaent) {
        u8 *r = (u8 *)(unsigned long)(m->rela + off);
        u64 roff = dyn64_rd64(r);
        u64 rinfo = dyn64_rd64(r + 8);
        i64 addend = (i64)dyn64_rd64(r + 16);
        u32 type = (u32)(rinfo & 0xFFFFFFFFULL);
        u32 sym = (u32)(rinfo >> 32);
        if (type != DYN64_R_DTPMOD64 && type != DYN64_R_DTPOFF64 &&
            type != DYN64_R_TPOFF64) continue;
        if (roff > m->span || m->span - roff < 8) return -1;
        u64 val = 0;
        int owner = slot;
        u64 stv = 0;
        if (sym != 0 && sym < m->nsym && m->syment >= 24) {
            const u8 *sp = m->symtab + (u64)sym * m->syment;
            stv = dyn64_rd64(sp + 8);
            u8 info = sp[4];
            u8 bind = (u8)(info >> 4);
            u16 shndx = dyn64_rd16(sp + 6);
            if (type == DYN64_R_DTPMOD64 || type == DYN64_R_DTPOFF64 ||
                type == DYN64_R_TPOFF64) {
                if (bind != 0 && (shndx == 0 || type == DYN64_R_TPOFF64)) {
                    char nm[128];
                    if (dyn64_symbol_name(m->symtab, m->syment, sym,
                                          m->strtab, m->strsz, nm, sizeof(nm)) == 0) {
                        for (int k = 0; k < g_nmods; k++) {
                            if (!g_mods[k].used) continue;
                            u64 tv = 0;
                            if (dyn64_find_symbol(g_mods[k].symtab, g_mods[k].syment,
                                                  g_mods[k].nsym, g_mods[k].strtab,
                                                  g_mods[k].strsz, nm, &tv, 0, 0, 0) == 0) {
                                owner = k; stv = tv; break;
                            }
                        }
                    }
                }
            }
        } else if (type != DYN64_R_DTPMOD64) {
            return -1;
        }
        if (type == DYN64_R_DTPMOD64) {
            val = (u64)owner;
        } else if (type == DYN64_R_DTPOFF64) {
            val = stv + (u64)addend;
        } else {
            val = (u64)((i64)stv + addend + g_mods[owner].tls_offset);
        }
        ld64_mem_wr64(m->base + roff, val);
        volatile u32 *tp = (volatile u32 *)(r + 8);
        *tp = 0; /* core pass'inde R_NONE olarak atlanir */
    }
    return 0;
}

u64 ld64_plt_resolve_c(u64 slot, u64 reloc_index)
{
    if (slot >= (u64)g_nmods) return 0;
    struct ld_mod *m = &g_mods[slot];
    if (!m->used || !m->jmprel || !m->pltrelsz) return 0;
    if (reloc_index > (m->pltrelsz / 24ULL)) return 0;
    u64 off = reloc_index * 24ULL;
    if (off + 24ULL > m->pltrelsz) return 0;
    const u8 *r = (const u8 *)(unsigned long)(m->jmprel + off);
    u64 roff = dyn64_rd64(r);
    u64 rinfo = dyn64_rd64(r + 8);
    i64 addend = (i64)dyn64_rd64(r + 16);
    u32 type = (u32)(rinfo & 0xFFFFFFFFULL);
    u32 sym = (u32)(rinfo >> 32);
    if (type != DYN64_R_JUMP_SLOT && type != DYN64_R_GLOB_DAT &&
        type != DYN64_R_64) return 0;
    if (sym == 0 || sym >= m->nsym || m->syment < 24) return 0;
    char name[128];
    if (dyn64_symbol_name(m->symtab, m->syment, sym, m->strtab, m->strsz,
                          name, sizeof(name)) != 0) return 0;
    u64 addr = 0;
    if (ld64_resolve_for_slot((int)slot, name, sym, &addr) != 0) {
        u_puts("[LD] lazy unresolved "); u_puts(name); u_puts("\n");
        return 0;
    }
    u64 val = addr + (u64)addend;
    if (roff > m->span || m->span - roff < 8) return 0;
    ld64_mem_wr64(m->base + roff, val);
    u_puts("[LD] lazy resolve "); u_puts(name); u_puts("\n");
    return val;
}

static u64 ld64_ifunc_cb(void *ctx, u64 resolver_addr)
{
    (void)ctx;
    typedef u64 (*ifunc_t)(void);
    ifunc_t fn = (ifunc_t)(unsigned long)resolver_addr;
    return fn();
}

static int ld64_relocate(int slot)
{
    struct ld_mod *m = &g_mods[slot];
    if (m->relocated) return 0;
    if (ld64_apply_copy_rela(m, slot) != 0) {
        u_puts("[LD] copy rela hatasi mod=");
        u_puts(m->name);
        u_puts("\n");
        return -6;
    }
    if (ld64_apply_tls_rela(m, slot) != 0) {
        u_puts("[LD] tls rela hatasi mod=");
        u_puts(m->name);
        u_puts("\n");
        return -5;
    }
    /* W^X: once segment izinlerini uygula (IFUNC resolver RX kodda cagrilir) */
    for (int i = 0; i < m->nseg; i++) {
        u64 start = (m->base + m->seg[i].vaddr) & ~0xFFFULL;
        u64 end = (m->base + m->seg[i].vaddr + m->seg[i].memsz + 0xFFFULL) & ~0xFFFULL;
        if (end <= start) continue;
        int prot = PROT_READ;
        if (m->seg[i].flags & DYN64_PF_W) prot |= PROT_WRITE;
        if (m->seg[i].flags & DYN64_PF_X) prot |= PROT_EXEC;
        if (u_mprotect((void *)(unsigned long)start, end - start, prot) != 0) {
            u_puts("[LD] mprotect hatasi mod=");
            u_puts(m->name);
            u_puts("\n");
            return -3;
        }
    }
    u64 applied = 0, skipped = 0;
    void *rctx = (void *)(long)(slot + 1);
    if (m->relasz) {
        if (dyn64_apply_rela_exv((const u8 *)(unsigned long)m->rela, m->relasz,
                                 m->relaent, m->base, m->span, m->nsym,
                                 m->symtab, m->syment, m->strtab, m->strsz,
                                 ld64_resolve_cb, ld64_resolve_ver_cb, rctx,
                                 ld64_ifunc_cb, &applied, &skipped) != 0) {
            u_puts("[LD] rela hatasi mod=");
            u_puts(m->name);
            u_puts("\n");
            return -1;
        }
    }
    if (m->relsz) {
        if (dyn64_apply_relv((const u8 *)(unsigned long)m->rel, m->relsz,
                             m->relent, m->base, m->span, m->nsym,
                             m->symtab, m->syment, m->strtab, m->strsz,
                             ld64_resolve_cb, ld64_resolve_ver_cb, rctx,
                             ld64_ifunc_cb, &applied, &skipped) != 0) {
            u_puts("[LD] rel hatasi mod=");
            u_puts(m->name);
            u_puts("\n");
            return -4;
        }
    }
    if (m->pltrelsz) {
        if (!m->bind_now && m->pltgot) {
            /* Lazy binding: GOT[1]=modul slot, GOT[2]=ld64_plt_resolve.
             * Statik linker GOT PLT yuvalarina PLT stub'in link-time VA'sini
             * yazar; yukleme bias'ini burada ekleriz (x86_64 lazy_rel). */
            u64 *got = (u64 *)(unsigned long)m->pltgot;
            if (got[0] && got[0] < m->span) got[0] += m->base;
            for (u64 off = 0; off + 24 <= m->pltrelsz; off += 24) {
                const u8 *r = (const u8 *)(unsigned long)(m->jmprel + off);
                u64 roff = dyn64_rd64(r);
                if (roff <= m->span - 8) {
                    u64 *slotp = (u64 *)(unsigned long)(m->base + roff);
                    u64 oldv = *slotp;
                    if (oldv && oldv < m->span) *slotp = oldv + m->base;
                }
            }
            got[1] = (u64)slot;
            got[2] = (u64)&ld64_plt_resolve;
        } else {
            int overlap = 0;
            if (m->relasz && m->jmprel >= m->rela &&
                m->jmprel < m->rela + m->relasz) overlap = 1;
            if (m->relsz && m->jmprel >= m->rel &&
                m->jmprel < m->rel + m->relsz) overlap = 1;
            if (!overlap) {
                if (dyn64_apply_rela_exv((const u8 *)(unsigned long)m->jmprel,
                                         m->pltrelsz, 24, m->base, m->span, m->nsym,
                                         m->symtab, m->syment, m->strtab, m->strsz,
                                         ld64_resolve_cb, ld64_resolve_ver_cb, rctx,
                                         ld64_ifunc_cb, &applied, &skipped) != 0) {
                    u_puts("[LD] plt rela hatasi mod=");
                    u_puts(m->name);
                    u_puts("\n");
                    return -2;
                }
            }
        }
    }
    for (int i = 0; i < m->nrelro; i++) {
        u64 start = (m->base + m->relro[i].vaddr) & ~0xFFFULL;
        u64 end = (m->base + m->relro[i].vaddr + m->relro[i].memsz) & ~0xFFFULL;
        if (end > start) (void)u_mprotect((void *)(unsigned long)start,
                                          end - start, PROT_READ);
    }
    m->relocated = 1;
    return 0;
}

int ld64_load_dynamic(const char *path)
{
    if (!path || !path[0]) return -1;
    for (int i = 0; i < g_nmods; i++) {
        if (!g_mods[i].used) continue;
        int j = 0;
        while (g_mods[i].path[j] && g_mods[i].path[j] == path[j]) j++;
        if (!g_mods[i].path[j] && !path[j]) { g_mods[i].refcount++; return i; }
    }
    int slot = -1;
    for (int i = 0; i < g_nmods; i++) {
        if (!g_mods[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        if (g_nmods >= LD_MAX_MODS) return -2;
        slot = g_nmods++;
    }
    int prc = ld64_parse_and_map(path, slot);
    if (prc < 0) {
        /* geri al: slot'u bosalt (yuklenmis alt moduller kalir) */
        for (int i = 0; i < (int)sizeof(g_mods[slot]); i++)
            ((u8 *)&g_mods[slot])[i] = 0;
        if (slot == g_nmods - 1) g_nmods--;
        return prc;
    }
    return slot;
}

static int ld64_env_name_eq(const char *entry, const char *name)
{
    int i = 0;
    while (name[i]) {
        if (entry[i] != name[i]) return 0;
        i++;
    }
    return entry[i] == '=';
}

static int ld64_env_has_key(const char *name)
{
    for (int i = 0; i < g_extra_env_count; i++)
        if (ld64_env_name_eq(g_extra_env[i], name)) return 1;
    return 0;
}

static int ld64_env_name_char(char c, int first)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') return 1;
    if (!first && c >= '0' && c <= '9') return 1;
    return 0;
}

/* NAME=VALUE tokenunu ortama ekler; 0=degil, 1=eklendi, -1=hata. */
static int ld64_env_assign(const char *tok)
{
    if (!tok || !tok[0] || !ld64_env_name_char(tok[0], 1)) return 0;
    int eq = 0;
    while (tok[eq] && tok[eq] != '=') {
        if (!ld64_env_name_char(tok[eq], 0)) return 0;
        eq++;
    }
    if (tok[eq] != '=') return 0;
    if (g_extra_env_count >= 8) return -1;
    int len = eq + 1;
    while (tok[len]) len++;
    if (g_env_store_used + len + 1 > (int)sizeof(g_env_store)) return -1;
    char *dst = g_env_store + g_env_store_used;
    for (int i = 0; i <= len; i++) dst[i] = tok[i];
    g_env_store_used += len + 1;
    g_extra_env[g_extra_env_count++] = dst;
    const char *ldname = "LD_LIBRARY_PATH";
    int isld = 1;
    for (int i = 0; i < 15; i++)
        if (tok[i] != ldname[i]) { isld = 0; break; }
    if (isld && eq == 15) {
        int oi = 0;
        const char *val = dst + eq + 1;
        while (val[oi] && oi < (int)sizeof(g_env_libpath) - 1) {
            g_env_libpath[oi] = val[oi]; oi++;
        }
        g_env_libpath[oi] = 0;
    }
    return 1;
}

static void ld64_setup_env(void)
{
    static const char *defs[4] = { "PATH=/bin", "HOME=/", "USER=root", "CHAROS=64" };
    if (g_exec_mode) {
        /* execve: ortam cagirandan geldi; varsayilan ekleme yapma. */
        u64 envaddr = 0;
        if (ld64_global_sym("environ", &envaddr) == 0 && envaddr)
            *(volatile u64 *)envaddr = (u64)(unsigned long)g_envp;
        return;
    }
    static const char *keys[4] = { "PATH", "HOME", "USER", "CHAROS" };
    int o = 0;
    for (int i = 0; i < 4; i++)
        if (!ld64_env_has_key(keys[i])) g_envp[o++] = defs[i];
    for (int i = 0; i < g_extra_env_count; i++)
        g_envp[o++] = g_extra_env[i];
    if (!ld64_env_has_key("LD_LIBRARY_PATH")) {
        const char *pre = "LD_LIBRARY_PATH=";
        int z = 0;
        for (int i = 0; pre[i] && z < 270; i++) g_env_ld[z++] = pre[i];
        for (int i = 0; g_libpath[i] && z < 279; i++) g_env_ld[z++] = g_libpath[i];
        g_env_ld[z] = 0;
        g_envp[o++] = g_env_ld;
    }
    g_envp[o] = 0;
    u64 envaddr = 0;
    if (ld64_global_sym("environ", &envaddr) == 0 && envaddr) {
        volatile u64 *ep = (volatile u64 *)envaddr;
        *ep = (u64)(unsigned long)g_envp;
    }
}

static void ld64_run_inits(void)
{
    for (int i = 0; i < g_nmods; i++) {
        struct ld_mod *m = &g_mods[i];
        if (!m->used || m->init_called) continue;
        m->init_called = 1;
        if (m->init) {
            void (*fn)(void) = (void (*)(void))(unsigned long)m->init;
            fn();
        }
        if (m->init_array && m->init_arraysz >= 8) {
            u64 *arr = (u64 *)(unsigned long)m->init_array;
            u64 n = m->init_arraysz / 8;
            for (u64 k = 0; k < n; k++)
                if (arr[k]) {
                    void (*fn)(void) = (void (*)(void))(unsigned long)arr[k];
                    fn();
                }
        }
    }
}

extern void dyn64_jump(u64 entry, u64 sp, u64 argc, u64 argv, u64 envp);
extern void ld64_plt_resolve(void);
u64 ld64_plt_resolve_c(u64 slot, u64 reloc_index);

static int ld64_copy_out(char *dst, int max, const char *src)
{
    int i = 0;
    while (src && src[i] && i < max - 1) { dst[i] = src[i]; i++; }
    dst[i] = 0;
    return i;
}

void _start(void) __attribute__((section(".text.start")));
void _start(void)
{
    /* built-in sembol tablosu */
    g_builtins[0].name = "__ldso_dlopen";
    g_builtins[0].addr = (u64)&ldso_dlopen_builtin;
    g_builtins[1].name = "__ldso_dlsym";
    g_builtins[1].addr = (u64)&ldso_dlsym_builtin;
    g_builtins[2].name = "__ldso_dlclose";
    g_builtins[2].addr = (u64)&ldso_dlclose_builtin;
    g_builtins[3].name = "__ldso_dlerror";
    g_builtins[3].addr = (u64)&ldso_dlerror_builtin;
    g_builtins[4].name = "__tls_get_addr";
    g_builtins[4].addr = (u64)&ld64_tls_get_addr_impl;
    g_builtins[5].name = "__ldso_tls_thread_create";
    g_builtins[5].addr = (u64)&ld64_tls_thread_create_impl;
    g_builtins[6].name = "__ldso_tls_thread_free";
    g_builtins[6].addr = (u64)&ld64_tls_thread_free_impl;
    if (ld64_tls_init() != 0) {
        u_puts("[LD] FAIL tls arena\n");
        u_exit(6);
    }
    g_inited = 1;
    u_puts("[LD] ldso64 dynamic linker start\n");

    const u8 *execp = (const u8 *)(unsigned long)U_GUI_ARG_VA;
    int exec_mode = 0;
    char target[160];
    char raw[256], tokdata[256];
    char *toks[32];
    int nt = 0, start_tok = 0;
    int tw = 0, ri = 0;
    int argc = 0;
    char *argv_ptrs[32];
    if (execp && execp[0] == 'C' && execp[1] == 'E' && execp[2] == 'X' &&
        execp[3] == 'E' && execp[4] == 'C' && execp[5] == '6' &&
        execp[6] == '4' && execp[7] == '1') {
        /* Faz 3.11: kernel structured execve payload:
         * 0 magic[8], 8 target_off, 12 argc, 16 envc, 20 rsvd,
         * 24 argv_off[32], 152 env_off[32], 280 strings. */
        u32 eargc = dyn64_rd32(execp + 12);
        u32 eenvc = dyn64_rd32(execp + 16);
        u32 toff = dyn64_rd32(execp + 8);
        if (eargc > 32 || eenvc > 32 || toff >= 4096) {
            u_puts("[LD] FAIL exec payload\n");
            u_exit(9);
        }
        int ok = 1;
        u32 ti = 0;
        while (toff + ti < 4096 && execp[toff + ti] && ti < sizeof(target) - 1) {
            target[ti] = (char)execp[toff + ti];
            ti++;
        }
        target[ti] = 0;
        if (ti == 0 || ti >= sizeof(target) - 1) ok = 0;
        for (u32 k = 0; k < eargc && ok; k++) {
            u32 off = dyn64_rd32(execp + 24 + k * 4);
            if (off >= 4096) { ok = 0; break; }
            u32 z = 0;
            while (off + z < 4096 && execp[off + z]) z++;
            if (off + z >= 4096) { ok = 0; break; }
            argv_ptrs[argc++] = (char *)((u64)(unsigned long)execp + off);
        }
        for (u32 k = 0; k < eenvc && ok; k++) {
            u32 off = dyn64_rd32(execp + 152 + k * 4);
            if (off >= 4096) { ok = 0; break; }
            u32 z = 0;
            while (off + z < 4096 && execp[off + z]) z++;
            if (off + z >= 4096) { ok = 0; break; }
            g_envp[k] = (const char *)((const u8 *)(unsigned long)execp + off);
            if (off + 15 < 4096 && execp[off] == 'L' && execp[off + 1] == 'D' &&
                execp[off + 2] == '_' && execp[off + 3] == 'L' &&
                execp[off + 4] == 'I' && execp[off + 5] == 'B' &&
                execp[off + 6] == 'R' && execp[off + 7] == 'A' &&
                execp[off + 8] == 'R' && execp[off + 9] == 'Y' &&
                execp[off + 10] == '_' && execp[off + 11] == 'P' &&
                execp[off + 12] == 'A' && execp[off + 13] == 'T' &&
                execp[off + 14] == 'H' && execp[off + 15] == '=') {
                int oi = 0;
                const char *val = (const char *)(execp + off + 16);
                while (val[oi] && oi < (int)sizeof(g_env_libpath) - 1) {
                    g_env_libpath[oi] = val[oi]; oi++;
                }
                g_env_libpath[oi] = 0;
            }
        }
        g_envp[eenvc] = 0;
        if (!ok) {
            u_puts("[LD] FAIL exec payload strings\n");
            u_exit(9);
        }
        exec_mode = 1;
        g_exec_mode = 1;
    } else {
        const char *argp = (const char *)(unsigned long)U_GUI_ARG_VA;
        ld64_copy_out(raw, sizeof(raw), argp ? argp : "");
        while (raw[ri] && nt < 31) {
            while (raw[ri] == ' ' || raw[ri] == '\t') ri++;
            if (!raw[ri]) break;
            toks[nt++] = &tokdata[tw];
            char quote = 0;
            while (raw[ri]) {
                char c = raw[ri];
                if (quote) {
                    if (c == quote) { quote = 0; ri++; continue; }
                    if (quote == '"' && c == '\\' && raw[ri + 1]) { ri++; c = raw[ri]; }
                    if (tw < 254) tokdata[tw++] = c;
                    ri++;
                } else {
                    if (c == ' ' || c == '\t') break;
                    if (c == '\'' || c == '"') { quote = c; ri++; continue; }
                    if (c == '\\' && raw[ri + 1]) { ri++; c = raw[ri]; }
                    if (tw < 254) tokdata[tw++] = c;
                    ri++;
                }
            }
            tokdata[tw++] = 0;
        }
        /* argv[0] ldso64 ise atla; --library-path destekle */
        if (nt > 0) {
            const char *b = toks[0];
            for (int k = 0; toks[0][k]; k++) if (toks[0][k] == '/') b = toks[0] + k + 1;
            if (b[0] == 'l' && b[1] == 'd' && b[2] == 's' && b[3] == 'o' &&
                b[4] == '6' && b[5] == '4' && !b[6]) start_tok = 1;
        }
        while (start_tok < nt) {
            if (toks[start_tok][0] == '-' && toks[start_tok][1] == '-') {
                const char *opt = toks[start_tok];
                if (opt[2] == 'l' && opt[3] == 'i' && opt[4] == 'b' &&
                    opt[5] == 'r' && opt[6] == 'a' && opt[7] == 'r' &&
                    opt[8] == 'y' && opt[9] == '-' && opt[10] == 'p' &&
                    opt[11] == 'a' && opt[12] == 't' && opt[13] == 'h') {
                    const char *val = 0;
                    if (opt[14] == '=') val = opt + 15;
                    else if (start_tok + 1 < nt) val = toks[++start_tok];
                    if (val && val[0]) ld64_copy_out(g_libpath, sizeof(g_libpath), val);
                    start_tok++;
                    continue;
                }
                start_tok++;
                continue;
            }
            int er = ld64_env_assign(toks[start_tok]);
            if (er == 1) { start_tok++; continue; }
            if (er < 0) {
                u_puts("[LD] FAIL env token\n");
                u_exit(8);
            }
            break;
        }
        if (start_tok < nt) ld64_copy_out(target, sizeof(target), toks[start_tok]);
        else ld64_copy_out(target, sizeof(target), "/boot/apps/wdyn64.elf");
        for (int k = start_tok; k < nt && argc < 31; k++)
            argv_ptrs[argc++] = toks[k];
        if (argc == 0) argv_ptrs[argc++] = target;
    }
    if (g_env_libpath[0]) {
        u_puts("[LD] env LD_LIBRARY_PATH=");
        u_puts(g_env_libpath);
        u_puts("\n");
    }
    u_puts("[LD] target="); u_puts(target);
    u_puts(" libpath="); u_puts(g_libpath); u_puts("\n");
    int main_slot = ld64_load_dynamic(target);
    if (main_slot < 0) {
        u_puts("[LD] FAIL load target code=");
        u_print_dec((u64)(-main_slot));
        u_puts("\n");
        u_exit(2);
    }
    ld64_setup_env();
    if (u_arch_prctl(ARCH_SET_FS, (void *)(unsigned long)g_tls_fs_base) != 0) {
        u_puts("[LD] FAIL arch_prctl ARCH_SET_FS\n");
        u_exit(7);
    }
    ld64_run_inits();
    for (int k = 0; k < g_nmods; k++) {
        if (!g_mods[k].used) continue;
        u_puts("[LD] module "); u_print_dec((u64)k);
        u_puts(" "); u_puts(g_mods[k].name);
        u_puts(" base="); u_print_hex(g_mods[k].base);
        u_puts(" span="); u_print_dec(g_mods[k].span);
        u_puts("\n");
    }
    u_puts("[LD] ready entry="); u_print_hex(g_mods[main_slot].entry);
    u_puts("\n");

    /* Yeni yigin + argc/argv/envp (exec_mode'da kernel payload'indan hazir) */
    (void)exec_mode; (void)start_tok; (void)nt; (void)toks;
    long stack_va = u_mmap(65536);
    if (stack_va < 0) {
        u_puts("[LD] FAIL stack\n");
        u_exit(3);
    }
    u8 *sbase = (u8 *)(unsigned long)stack_va;
    u64 stop = (u64)(unsigned long)(sbase + 65536);
    u64 strp = (u64)(unsigned long)sbase + 256;
    u64 argv_va[32];
    for (int k = 0; k < argc; k++) {
        argv_va[k] = strp;
        const char *s = argv_ptrs[k];
        while (*s) { ((u8 *)(unsigned long)strp)[0] = (u8)*s++; strp++; }
        ((u8 *)(unsigned long)strp)[0] = 0; strp++;
    }
    strp = (strp + 15ULL) & ~15ULL;
    int envc = 0;
    while (g_envp[envc]) envc++;
    u64 sp = stop - 64;
    sp &= ~15ULL;
    /* _start'a giris ABI: rsp % 16 == 8 (call donusu gibi) */
    u64 need_words = (u64)(argc + envc + 4);
    if (((sp - need_words * 8ULL) & 15ULL) != 8ULL) sp -= 8ULL;
    u64 *wp = (u64 *)(unsigned long)sp;
    *--wp = 0; /* auxv AT_NULL */
    for (int k = envc - 1; k >= 0; k--) *--wp = (u64)(unsigned long)g_envp[k];
    *--wp = 0; /* envp[envc] NULL */
    *--wp = 0; /* argv[argc] NULL */
    for (int k = argc - 1; k >= 0; k--) *--wp = argv_va[k];
    *--wp = (u64)argc;
    u64 new_sp = (u64)(unsigned long)wp;
    u64 new_argv = (u64)(unsigned long)(wp + 1);
    u64 new_envp = (u64)(unsigned long)g_envp;
    u_puts("[LD] jump argc="); u_print_dec((u64)argc);
    u_puts(" argv="); u_print_hex(new_argv);
    u_puts("\n");
    dyn64_jump(g_mods[main_slot].entry, new_sp, (u64)argc, new_argv, new_envp);
    u_exit(4);
    (void)g_inited;
}
