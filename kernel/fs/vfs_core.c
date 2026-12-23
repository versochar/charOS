#include <fs/vfs_core.h>

/* ============================================================
 * charOS VFS çekirdeği (freestanding, libc bağımsız)
 *  - mount tablosu (en uzun önek kazanır)
 *  - yol normalizasyonu (//, ., ..)
 *  - inode referans sayımı
 *  - dosya tanımlayıcı tablosu
 * ============================================================ */

struct vfs_mount {
    int used;
    char path[VFS_PATH_MAX];
    struct vfs_sb* sb;
};

struct vfs_ns {
    int used;
    struct vfs_mount mounts[VFS_MAX_MOUNTS];
};

static struct vfs_ns ns_pool[VFS_MAX_NS];
static int cur_ns = 0;
#define MOUNTS (ns_pool[cur_ns].mounts)
static struct vfs_file  file_tab[VFS_MAX_FILES];

/* ---- mini string ---- */
static int slen(const char* s) { int n = 0; while (s && s[n]) n++; return n; }
static int scmp(const char* a, const char* b) {
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return (unsigned char)a[i] - (unsigned char)b[i];
}
static void scopy(char* d, const char* s, int max) {
    int i;
    for (i = 0; i + 1 < max && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}

void vfs_init(void) {
    for (int n = 0; n < VFS_MAX_NS; n++) {
        ns_pool[n].used = 0;
        for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
            ns_pool[n].mounts[i].used = 0;
            ns_pool[n].mounts[i].path[0] = 0;
            ns_pool[n].mounts[i].sb = 0;
        }
    }
    ns_pool[0].used = 1;
    cur_ns = 0;
    for (int i = 0; i < VFS_MAX_FILES; i++) {
        file_tab[i].used = 0;
        file_tab[i].inode = 0;
    }
}

int vfs_ns_current(void) { return cur_ns; }

int vfs_ns_switch(int id) {
    if (id < 0 || id >= VFS_MAX_NS || !ns_pool[id].used) return -1;
    cur_ns = id;
    return 0;
}

int vfs_ns_clone(int src) {
    if (src < 0 || src >= VFS_MAX_NS || !ns_pool[src].used) return -1;
    int dst = -1;
    for (int i = 0; i < VFS_MAX_NS; i++)
        if (!ns_pool[i].used) { dst = i; break; }
    if (dst < 0) return -1;
    ns_pool[dst].used = 1;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        ns_pool[dst].mounts[i] = ns_pool[src].mounts[i];
        if (ns_pool[dst].mounts[i].used && ns_pool[dst].mounts[i].sb &&
            ns_pool[dst].mounts[i].sb->root)
            vfs_inode_get(ns_pool[dst].mounts[i].sb->root);
    }
    return dst;
}

/* ---- inode referansları ---- */
struct vfs_inode* vfs_inode_get(struct vfs_inode* i) {
    if (!i) return 0;
    if (i->ref == 0 && i->sb && i->sb->sops && i->sb->sops->inode_get)
        i->sb->sops->inode_get(i);
    i->ref++;
    return i;
}

void vfs_inode_put(struct vfs_inode* i) {
    if (!i) return;
    if (i->ref == 0) return;
    i->ref--;
    if (i->ref == 0 && i->sb && i->sb->sops && i->sb->sops->destroy_inode)
        i->sb->sops->destroy_inode(i);
}

/* ---- yol normalizasyonu ---- */
static int normalize(const char* in, char* out, int max) {
    int o = 0, i = 0;
    if (!in || in[0] != '/') return -1;
    if (max < 2) return -1;
    out[o++] = '/';
    while (in[i]) {
        int s, len;
        while (in[i] == '/') i++;
        if (!in[i]) break;
        s = i;
        while (in[i] && in[i] != '/') i++;
        len = i - s;
        if (len == 1 && in[s] == '.') continue;
        if (len == 2 && in[s] == '.' && in[s + 1] == '.') {
            /* üst dizine: son bileşeni at, kökün üstüne çıkma */
            if (o > 1) {
                if (out[o - 1] == '/') o--;
                while (o > 1 && out[o - 1] != '/') o--;
            }
            continue;
        }
        if (o > 1) {
            if (o >= max - 1) return -1;
            out[o++] = '/';
        }
        if (o + len >= max) return -1;
        for (int k = 0; k < len; k++) out[o++] = in[s + k];
    }
    out[o] = 0;
    return 0;
}

/* ---- mount arama ---- */
static int prefix_match(const char* p, const char* m, int mlen) {
    if (mlen == 1 && m[0] == '/') return p[0] == '/'; /* kök her mutlak yolun öneki */
    for (int i = 0; i < mlen; i++)
        if (p[i] != m[i]) return 0;
    return p[mlen] == 0 || p[mlen] == '/';
}

static int find_mount(const char* norm, const char** rest) {
    int best = -1, bestlen = -1;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        int ml;
        if (!MOUNTS[i].used) continue;
        ml = slen(MOUNTS[i].path);
        if (ml > bestlen && prefix_match(norm, MOUNTS[i].path, ml)) {
            best = i;
            bestlen = ml;
        }
    }
    if (best < 0) return -1;
    {
        const char* r = norm + bestlen;
        if (bestlen == 1 && MOUNTS[best].path[0] == '/') r = norm + 1;
        while (*r == '/') r++;
        *rest = r;
    }
    return best;
}

/* ---- ACL ---- */
static int acl_tag_ok(uint32_t tag) {
    return tag == VFS_ACL_USER_OBJ || tag == VFS_ACL_USER ||
           tag == VFS_ACL_GROUP_OBJ || tag == VFS_ACL_GROUP ||
           tag == VFS_ACL_MASK || tag == VFS_ACL_OTHER;
}

int vfs_acl_clear(struct vfs_inode* ino) {
    if (!ino) return -1;
    if (ino->ops && ino->ops->acl_set &&
        ino->ops->acl_set(ino, 0, 0) != 0) return -1;
    ino->acl_count = 0;
    for (uint32_t i = 0; i < VFS_ACL_MAX; i++) {
        ino->acl[i].tag = 0; ino->acl[i].id = 0; ino->acl[i].perm = 0;
    }
    return 0;
}

int vfs_acl_set(struct vfs_inode* ino, const struct vfs_acl_entry* entries, int count) {
    if (!ino || count < 0 || count > VFS_ACL_MAX || (count > 0 && !entries)) return -1;
    if (count == 0) return vfs_acl_clear(ino);
    int seen_uo = 0, seen_go = 0, seen_other = 0, seen_mask = 0, named = 0;
    for (int i = 0; i < count; i++) {
        uint32_t tag = entries[i].tag;
        uint32_t perm = entries[i].perm;
        if (!acl_tag_ok(tag) || (perm & ~7u)) return -1;
        if (tag == VFS_ACL_USER_OBJ) {
            if (seen_uo++) return -1;
        } else if (tag == VFS_ACL_GROUP_OBJ) {
            if (seen_go++) return -1;
        } else if (tag == VFS_ACL_OTHER) {
            if (seen_other++) return -1;
        } else if (tag == VFS_ACL_MASK) {
            if (seen_mask++) return -1;
        } else { /* named USER / GROUP */
            named = 1;
            for (int j = 0; j < i; j++)
                if (entries[j].tag == tag && entries[j].id == entries[i].id) return -1;
        }
    }
    if (!seen_uo || !seen_go || !seen_other) return -1;
    if (named && !seen_mask) return -1;
    if (ino->ops && ino->ops->acl_set &&
        ino->ops->acl_set(ino, entries, count) != 0) return -1;
    for (int i = 0; i < count; i++) {
        ino->acl[i].tag = entries[i].tag;
        ino->acl[i].id = entries[i].id;
        ino->acl[i].perm = entries[i].perm & 7u;
    }
    for (int i = count; i < VFS_ACL_MAX; i++) {
        ino->acl[i].tag = 0; ino->acl[i].id = 0; ino->acl[i].perm = 0;
    }
    ino->acl_count = (uint32_t)count;
    return 0;
}

int vfs_acl_get(const struct vfs_inode* ino, struct vfs_acl_entry* out, int max) {
    if (!ino) return -1;
    if (!out || max == 0) return (int)ino->acl_count;
    if (max < 0 || (uint32_t)max < ino->acl_count) return -1;
    for (uint32_t i = 0; i < ino->acl_count; i++) out[i] = ino->acl[i];
    return (int)ino->acl_count;
}

/* 1.4c: ACL dogrulama + default ACL + xattr */
static int acl_validate_common(const struct vfs_acl_entry* entries, int count) {
    if (count < 0 || count > VFS_ACL_MAX || (count > 0 && !entries)) return -1;
    if (count == 0) return 0;
    int seen_uo = 0, seen_go = 0, seen_other = 0, seen_mask = 0, named = 0;
    for (int i = 0; i < count; i++) {
        uint32_t tag = entries[i].tag;
        uint32_t perm = entries[i].perm;
        if (!acl_tag_ok(tag) || (perm & ~7u)) return -1;
        if (tag == VFS_ACL_USER_OBJ) { if (seen_uo++) return -1; }
        else if (tag == VFS_ACL_GROUP_OBJ) { if (seen_go++) return -1; }
        else if (tag == VFS_ACL_OTHER) { if (seen_other++) return -1; }
        else if (tag == VFS_ACL_MASK) { if (seen_mask++) return -1; }
        else {
            named = 1;
            for (int j = 0; j < i; j++)
                if (entries[j].tag == tag && entries[j].id == entries[i].id) return -1;
        }
    }
    if (!seen_uo || !seen_go || !seen_other) return -1;
    if (named && !seen_mask) return -1;
    return 0;
}
int vfs_default_acl_clear(struct vfs_inode* ino) {
    if (!ino) return -1;
    if (ino->ops && ino->ops->acl_default_set &&
        ino->ops->acl_default_set(ino, 0, 0) != 0) return -1;
    ino->acl_default_count = 0;
    for (uint32_t i = 0; i < VFS_ACL_MAX; i++) {
        ino->acl_default[i].tag = 0; ino->acl_default[i].id = 0; ino->acl_default[i].perm = 0;
    }
    return 0;
}
int vfs_default_acl_set(struct vfs_inode* ino, const struct vfs_acl_entry* entries, int count) {
    if (!ino || (ino->mode & VFS_S_IFMT) != VFS_S_IFDIR) return -1;
    if (acl_validate_common(entries, count) != 0) return -1;
    if (count == 0) return vfs_default_acl_clear(ino);
    if (ino->ops && ino->ops->acl_default_set &&
        ino->ops->acl_default_set(ino, entries, count) != 0) return -1;
    for (int i = 0; i < count; i++) {
        ino->acl_default[i].tag = entries[i].tag;
        ino->acl_default[i].id = entries[i].id;
        ino->acl_default[i].perm = entries[i].perm & 7u;
    }
    for (int i = count; i < VFS_ACL_MAX; i++) {
        ino->acl_default[i].tag = 0; ino->acl_default[i].id = 0; ino->acl_default[i].perm = 0;
    }
    ino->acl_default_count = (uint32_t)count;
    return 0;
}
int vfs_default_acl_get(const struct vfs_inode* ino, struct vfs_acl_entry* out, int max) {
    if (!ino) return -1;
    if (!out || max == 0) return (int)ino->acl_default_count;
    if (max < 0 || (uint32_t)max < ino->acl_default_count) return -1;
    for (uint32_t i = 0; i < ino->acl_default_count; i++) out[i] = ino->acl_default[i];
    return (int)ino->acl_default_count;
}
/* POSIX ACL xattr ikili formati: header version(2)+entries(tag16,perm16,id32) */
static int acl_xattr_decode(const uint8_t* val, uint32_t len,
                            struct vfs_acl_entry* out, int max) {
    if (!val || len < 4 || (len - 4u) % 8u != 0) return -1;
    uint32_t ver = (uint32_t)val[0] | ((uint32_t)val[1] << 8) |
                   ((uint32_t)val[2] << 16) | ((uint32_t)val[3] << 24);
    if (ver != VFS_ACL_XATTR_VERSION) return -1;
    uint32_t n = (len - 4u) / 8u;
    if (n == 0 || n > VFS_ACL_MAX || (int)n > max) return -1;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t* e = val + 4u + i * 8u;
        out[i].tag = (uint32_t)e[0] | ((uint32_t)e[1] << 8);
        out[i].perm = (uint32_t)e[2] | ((uint32_t)e[3] << 8);
        out[i].id = (uint32_t)e[4] | ((uint32_t)e[5] << 8) |
                    ((uint32_t)e[6] << 16) | ((uint32_t)e[7] << 24);
        if (out[i].perm & ~7u) return -1;
    }
    if (acl_validate_common(out, (int)n) != 0) return -1;
    return (int)n;
}
static int acl_xattr_encode(const struct vfs_acl_entry* e, int count,
                            uint8_t* out, uint32_t max) {
    uint32_t need = 4u + (uint32_t)count * 8u;
    if (!out || max < need) return -1;
    out[0] = (uint8_t)(VFS_ACL_XATTR_VERSION & 0xFF);
    out[1] = (uint8_t)(VFS_ACL_XATTR_VERSION >> 8);
    out[2] = 0; out[3] = 0;
    for (int i = 0; i < count; i++) {
        uint8_t* p = out + 4 + i * 8;
        p[0] = (uint8_t)(e[i].tag & 0xFF); p[1] = (uint8_t)(e[i].tag >> 8);
        p[2] = (uint8_t)(e[i].perm & 0xFF); p[3] = 0;
        p[4] = (uint8_t)(e[i].id & 0xFF); p[5] = (uint8_t)((e[i].id >> 8) & 0xFF);
        p[6] = (uint8_t)((e[i].id >> 16) & 0xFF); p[7] = (uint8_t)(e[i].id >> 24);
    }
    return (int)need;
}
static int xattr_name_ok(const char* name) {
    if (!name || !name[0] || slen(name) >= VFS_XATTR_NAME_MAX) return 0;
    if (scmp(name, VFS_XATTR_ACL_ACCESS) == 0 || scmp(name, VFS_XATTR_ACL_DEFAULT) == 0) return 1;
    /* user./security./trusted. isim alanlari */
    return (name[0]=='u'&&name[1]=='s'&&name[2]=='e'&&name[3]=='r'&&name[4]=='.') ||
           (name[0]=='s'&&name[1]=='e'&&name[2]=='c'&&name[3]=='u'&&name[4]=='r'&&name[5]=='i'&&name[6]=='t'&&name[7]=='y'&&name[8]=='.') ||
           (name[0]=='t'&&name[1]=='r'&&name[2]=='u'&&name[3]=='s'&&name[4]=='t'&&name[5]=='e'&&name[6]=='d'&&name[7]=='.');
}
static struct vfs_xattr* xattr_find(const struct vfs_inode* ino, const char* name) {
    for (uint32_t i = 0; i < VFS_XATTR_MAX; i++)
        if (ino->xattr[i].used && scmp(ino->xattr[i].name, name) == 0) return (struct vfs_xattr*)&ino->xattr[i];
    return 0;
}
int vfs_xattr_set(struct vfs_inode* ino, const char* name, const void* val, uint32_t len) {
    if (!ino || !xattr_name_ok(name)) return -1;
    if (len > VFS_XATTR_VALUE_MAX || (len > 0 && !val)) return -1;
    if (scmp(name, VFS_XATTR_ACL_ACCESS) == 0) {
        if (len == 0) return vfs_acl_clear(ino);
        struct vfs_acl_entry e[VFS_ACL_MAX];
        int n = acl_xattr_decode((const uint8_t*)val, len, e, VFS_ACL_MAX);
        return n < 0 ? -1 : vfs_acl_set(ino, e, n);
    }
    if (scmp(name, VFS_XATTR_ACL_DEFAULT) == 0) {
        if (len == 0) return vfs_default_acl_clear(ino);
        struct vfs_acl_entry e[VFS_ACL_MAX];
        int n = acl_xattr_decode((const uint8_t*)val, len, e, VFS_ACL_MAX);
        return n < 0 ? -1 : vfs_default_acl_set(ino, e, n);
    }
    if (ino->ops && ino->ops->xattr_set && ino->ops->xattr_set(ino, name, val, len) != 0) return -1;
    struct vfs_xattr* x = xattr_find(ino, name);
    if (!x) {
        if (ino->xattr_count >= VFS_XATTR_MAX) return -1;
        for (uint32_t i = 0; i < VFS_XATTR_MAX; i++) if (!ino->xattr[i].used) { x = &ino->xattr[i]; break; }
        if (!x) return -1;
        x->used = 1; scopy(x->name, name, VFS_XATTR_NAME_MAX);
        ino->xattr_count++;
    }
    x->len = len;
    for (uint32_t i = 0; i < len; i++) x->value[i] = ((const uint8_t*)val)[i];
    return 0;
}
int vfs_xattr_get(const struct vfs_inode* ino, const char* name, void* out, uint32_t* len) {
    if (!ino || !name || !xattr_name_ok(name) || !len) return -1;
    if (scmp(name, VFS_XATTR_ACL_ACCESS) == 0) {
        if (ino->acl_count == 0) return -1;
        uint8_t tmp[VFS_XATTR_VALUE_MAX];
        int n = acl_xattr_encode(ino->acl, (int)ino->acl_count, tmp, sizeof(tmp));
        if (n < 0) return -1;
        if (out) { if (*len < (uint32_t)n) return -1; for (int i = 0; i < n; i++) ((uint8_t*)out)[i] = tmp[i]; }
        *len = (uint32_t)n; return 0;
    }
    if (scmp(name, VFS_XATTR_ACL_DEFAULT) == 0) {
        if (ino->acl_default_count == 0) return -1;
        uint8_t tmp[VFS_XATTR_VALUE_MAX];
        int n = acl_xattr_encode(ino->acl_default, (int)ino->acl_default_count, tmp, sizeof(tmp));
        if (n < 0) return -1;
        if (out) { if (*len < (uint32_t)n) return -1; for (int i = 0; i < n; i++) ((uint8_t*)out)[i] = tmp[i]; }
        *len = (uint32_t)n; return 0;
    }
    struct vfs_xattr* x = xattr_find(ino, name);
    if (!x) return -1;
    if (out) {
        if (*len < x->len) { *len = x->len; return -1; }
        for (uint32_t i = 0; i < x->len; i++) ((uint8_t*)out)[i] = x->value[i];
    }
    *len = x->len; return 0;
}
int vfs_xattr_list(const struct vfs_inode* ino, char* out, int max) {
    if (!ino || max < 0) return -1;
    int pos = 0, n = 0;
    for (uint32_t i = 0; i < VFS_XATTR_MAX; i++) {
        if (!ino->xattr[i].used) continue;
        int l = slen(ino->xattr[i].name);
        if (out && pos + l + 1 <= max) {
            for (int k = 0; k <= l; k++) out[pos + k] = ino->xattr[i].name[k];
            pos += l + 1;
        }
        n += l + 1;
    }
    if (out && pos < max) out[pos] = 0;
    return out ? pos : n;
}
int vfs_xattr_remove(struct vfs_inode* ino, const char* name) {
    if (!ino || !xattr_name_ok(name)) return -1;
    if (scmp(name, VFS_XATTR_ACL_ACCESS) == 0) return vfs_acl_clear(ino);
    if (scmp(name, VFS_XATTR_ACL_DEFAULT) == 0) return vfs_default_acl_clear(ino);
    struct vfs_xattr* x = xattr_find(ino, name);
    if (!x) return -1;
    if (ino->ops && ino->ops->xattr_remove && ino->ops->xattr_remove(ino, name) != 0) return -1;
    x->used = 0; x->name[0] = 0; x->len = 0;
    if (ino->xattr_count) ino->xattr_count--;
    return 0;
}
/* 1.4c: parent default ACL -> yeni dosya/dizin kalitimi */
static int vfs_inherit_acl(struct vfs_inode* par, struct vfs_inode* child,
                           uint32_t mode, int is_dir) {
    if (!par || !child || par->acl_default_count == 0) return 0;
    struct vfs_acl_entry e[VFS_ACL_MAX];
    int n = (int)par->acl_default_count;
    for (int i = 0; i < n; i++) e[i] = par->acl_default[i];
    uint32_t own = (mode >> 6) & 7u, grp = (mode >> 3) & 7u, oth = mode & 7u;
    int has_mask = 0;
    for (int i = 0; i < n; i++) if (e[i].tag == VFS_ACL_MASK) has_mask = 1;
    for (int i = 0; i < n; i++) {
        if (e[i].tag == VFS_ACL_USER_OBJ) e[i].perm &= own;
        else if (e[i].tag == VFS_ACL_MASK) e[i].perm &= grp;
        else if (e[i].tag == VFS_ACL_GROUP_OBJ && !has_mask) e[i].perm &= grp;
        else if (e[i].tag == VFS_ACL_OTHER) e[i].perm &= oth;
    }
    if (vfs_acl_set(child, e, n) != 0) return -1;
    if (is_dir) {
        if (vfs_default_acl_set(child, par->acl_default, n) != 0) return -1;
    }
    return 0;
}

static int acl_has(const struct vfs_inode* ino, uint32_t tag, uint32_t id, uint32_t* out) {
    for (uint32_t i = 0; i < ino->acl_count; i++) {
        if (ino->acl[i].tag != tag) continue;
        if ((tag == VFS_ACL_USER || tag == VFS_ACL_GROUP) && ino->acl[i].id != id) continue;
        if (out) *out = ino->acl[i].perm;
        return 1;
    }
    return 0;
}
static int acl_allowed(uint32_t bits, int req) {
    return ((bits & (uint32_t)req) == (uint32_t)req) ? 0 : -1;
}

/* ---- izin ---- */
int vfs_can(const struct vfs_inode* ino, struct vfs_cred cred, int req) {
    uint32_t bits;
    if (!ino) return -1;
    if (cred.uid == 0) return 0; /* root muaf */
    if (ino->acl_count == 0) {
        if (cred.uid == ino->uid) bits = (ino->mode >> 6) & 7;
        else if (cred.gid == ino->gid) bits = (ino->mode >> 3) & 7;
        else bits = ino->mode & 7;
        return acl_allowed(bits, req);
    }
    uint32_t mask = 7;
    uint32_t v = 0;
    if (acl_has(ino, VFS_ACL_MASK, 0, &v)) mask = v & 7u;
    /* owner (USER_OBJ) MASK ile kisitlanmaz */
    if (cred.uid == ino->uid) {
        if (!acl_has(ino, VFS_ACL_USER_OBJ, 0, &bits)) return -1;
        return acl_allowed(bits, req);
    }
    /* named user: yalniz kendi girdisi + MASK */
    if (acl_has(ino, VFS_ACL_USER, cred.uid, &bits))
        return acl_allowed(bits & mask, req);
    /* grup: owning gid veya named GROUP eslesmesi -> GROUP_OBJ + eslesen GROUP'lar */
    int ingroup = (cred.gid == ino->gid);
    if (!ingroup) {
        for (uint32_t i = 0; i < ino->acl_count; i++)
            if (ino->acl[i].tag == VFS_ACL_GROUP && ino->acl[i].id == cred.gid) { ingroup = 1; break; }
    }
    if (ingroup) {
        uint32_t gbits = 0, p = 0;
        if (acl_has(ino, VFS_ACL_GROUP_OBJ, 0, &p)) gbits |= p;
        for (uint32_t i = 0; i < ino->acl_count; i++)
            if (ino->acl[i].tag == VFS_ACL_GROUP && ino->acl[i].id == cred.gid)
                gbits |= ino->acl[i].perm;
        return acl_allowed(gbits & mask, req);
    }
    if (!acl_has(ino, VFS_ACL_OTHER, 0, &bits)) return -1;
    return acl_allowed(bits, req);
}

/* ---- iç yol yürüyüşü ----
 * parent!=0 ise SON bileşeni çözmez; *parent (ref) + name döner.
 * Aksi halde out = referanslı inode. */
static int resolve_internal(const char* norm, struct vfs_cred cred,
                            struct vfs_inode** out,
                            struct vfs_inode** parent, char* last, int maxlast) {
    const char* rest;
    int mi = find_mount(norm, &rest);
    struct vfs_inode* cur;
    if (mi < 0) return -1;
    cur = vfs_inode_get(MOUNTS[mi].sb->root);
    if (!cur) return -1;
    if (parent) *parent = 0;
    if (last && maxlast > 0) last[0] = 0;
    if (*rest == 0) {
        if (parent) { *parent = cur; return 0; } /* kök */
        *out = cur;
        return 0;
    }
    while (*rest) {
        const char* s = rest;
        char nm[VFS_NAME_MAX + 1];
        int len, has_more;
        while (*rest && *rest != '/') rest++;
        len = rest - s;
        while (*rest == '/') rest++;
        if (len == 0) continue;
        has_more = (*rest != 0);
        if (len > VFS_NAME_MAX) { vfs_inode_put(cur); return -1; }
        if ((cur->mode & VFS_S_IFMT) != VFS_S_IFDIR ||
            vfs_can(cur, cred, VFS_X) != 0) { vfs_inode_put(cur); return -1; }
        for (int k = 0; k < len; k++) nm[k] = s[k];
        nm[len] = 0;

        if (!has_more && parent) {
            *parent = cur; /* referans devredilir */
            if (last) scopy(last, nm, maxlast);
            return 0;
        }
        {
            struct vfs_inode* next = 0;
            if (!cur->ops || !cur->ops->lookup ||
                cur->ops->lookup(cur, nm, &next) != 0 || !next) {
                vfs_inode_put(cur);
                return -1;
            }
            vfs_inode_put(cur);
            cur = vfs_inode_get(next);
        }
        if (!has_more) {
            *out = cur;
            return 0;
        }
    }
    vfs_inode_put(cur);
    return -1;
}

int vfs_resolve(const char* path, struct vfs_cred cred, struct vfs_inode** out) {
    char norm[VFS_PATH_MAX];
    if (!out || normalize(path, norm, sizeof(norm)) != 0) return -1;
    return resolve_internal(norm, cred, out, 0, 0, 0);
}

static int resolve_parent(const char* norm, struct vfs_cred cred,
                          struct vfs_inode** parent, char* name, int maxname) {
    return resolve_internal(norm, cred, 0, parent, name, maxname);
}

/* ---- mount ---- */
int vfs_mount(const char* path, struct vfs_sb* sb) {
    char norm[VFS_PATH_MAX];
    if (!sb || !sb->root) return -1;
    if (normalize(path, norm, sizeof(norm)) != 0) return -1;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++)
        if (MOUNTS[i].used && scmp(MOUNTS[i].path, norm) == 0) return -1;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!MOUNTS[i].used) {
            scopy(MOUNTS[i].path, norm, VFS_PATH_MAX);
            MOUNTS[i].sb = sb;
            MOUNTS[i].used = 1;
            vfs_inode_get(sb->root); /* mount kökü referans tutar */
            return 0;
        }
    }
    return -1;
}

int vfs_umount(const char* path) {
    char norm[VFS_PATH_MAX];
    if (normalize(path, norm, sizeof(norm)) != 0) return -1;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (MOUNTS[i].used && scmp(MOUNTS[i].path, norm) == 0) {
            vfs_inode_put(MOUNTS[i].sb->root);
            MOUNTS[i].used = 0;
            MOUNTS[i].sb = 0;
            return 0;
        }
    }
    return -1;
}

/* ---- dosya işlemleri ---- */
static struct vfs_file* file_alloc(struct vfs_inode* ino, int flags) {
    for (int i = 0; i < VFS_MAX_FILES; i++) {
        if (!file_tab[i].used) {
            file_tab[i].used = 1;
            file_tab[i].inode = ino;
            file_tab[i].flags = flags;
            file_tab[i].offset = (flags & VFS_O_APPEND) ? ino->size : 0;
            file_tab[i].ref = 1;
            return &file_tab[i];
        }
    }
    return 0;
}

int vfs_open(const char* path, int flags, struct vfs_cred cred, struct vfs_file** out) {
    char norm[VFS_PATH_MAX];
    struct vfs_inode* ino = 0;
    int acc, req;
    if (!out || normalize(path, norm, sizeof(norm)) != 0) return -1;
    acc = flags & VFS_O_ACCMODE;
    req = (acc == VFS_O_RDONLY) ? VFS_R :
          (acc == VFS_O_WRONLY) ? VFS_W : (VFS_R | VFS_W);

    if (vfs_resolve(norm, cred, &ino) == 0) {
        if (vfs_can(ino, cred, req) != 0) { vfs_inode_put(ino); return -1; }
        if ((ino->mode & VFS_S_IFMT) == VFS_S_IFDIR && acc != VFS_O_RDONLY) {
            vfs_inode_put(ino); return -1;
        }
        if ((flags & VFS_O_TRUNC) && (ino->mode & VFS_S_IFMT) != VFS_S_IFDIR &&
            acc != VFS_O_RDONLY && ino->ops && ino->ops->truncate) {
            if (ino->ops->truncate(ino, 0) != 0) { vfs_inode_put(ino); return -1; }
        }
    } else {
        struct vfs_inode* par = 0;
        char name[VFS_NAME_MAX + 1];
        if (!(flags & VFS_O_CREAT)) return -1;
        if (resolve_parent(norm, cred, &par, name, sizeof(name)) != 0 || !par)
            return -1;
        if ((par->mode & VFS_S_IFMT) != VFS_S_IFDIR ||
            vfs_can(par, cred, VFS_W | VFS_X) != 0 ||
            !par->ops || !par->ops->create) { vfs_inode_put(par); return -1; }
        if (par->ops->create(par, name, 0644, &ino) != 0 || !ino) {
            vfs_inode_put(par); return -1;
        }
        (void)vfs_inherit_acl(par, ino, 0644, 0);
        vfs_inode_put(par);
        vfs_inode_get(ino);
    }
    {
        struct vfs_file* f = file_alloc(ino, flags);
        if (!f) { vfs_inode_put(ino); return -1; }
        *out = f;
    }
    return 0;
}

int vfs_close(struct vfs_file* f) {
    if (!f || !f->used) return -1;
    vfs_inode_put(f->inode);
    f->inode = 0;
    f->used = 0;
    return 0;
}

int vfs_read(struct vfs_file* f, void* buf, uint32_t len) {
    int n;
    if (!f || !f->used || !f->inode || !buf) return -1;
    if ((f->flags & VFS_O_ACCMODE) == VFS_O_WRONLY) return -1;
    if (!f->inode->ops || !f->inode->ops->read) return -1;
    n = f->inode->ops->read(f->inode, f->offset, buf, len);
    if (n > 0) f->offset += (uint32_t)n;
    return n;
}

int vfs_write(struct vfs_file* f, const void* buf, uint32_t len) {
    int n;
    if (!f || !f->used || !f->inode || !buf) return -1;
    if ((f->flags & VFS_O_ACCMODE) == VFS_O_RDONLY) return -1;
    if (!f->inode->ops || !f->inode->ops->write) return -1;
    if (f->flags & VFS_O_APPEND) f->offset = f->inode->size;
    n = f->inode->ops->write(f->inode, f->offset, buf, len);
    if (n > 0) f->offset += (uint32_t)n;
    return n;
}

int vfs_seek(struct vfs_file* f, uint32_t off) {
    if (!f || !f->used) return -1;
    f->offset = off;
    return 0;
}

int vfs_mkdir(const char* path, uint32_t mode, struct vfs_cred cred) {
    char norm[VFS_PATH_MAX];
    struct vfs_inode* par = 0;
    char name[VFS_NAME_MAX + 1];
    struct vfs_inode* ino = 0;
    if (normalize(path, norm, sizeof(norm)) != 0) return -1;
    if (resolve_parent(norm, cred, &par, name, sizeof(name)) != 0 || !par) return -1;
    if (name[0] == 0) { vfs_inode_put(par); return -1; } /* kök zaten var */
    if ((par->mode & VFS_S_IFMT) != VFS_S_IFDIR ||
        vfs_can(par, cred, VFS_W | VFS_X) != 0 ||
        !par->ops || !par->ops->mkdir) { vfs_inode_put(par); return -1; }
    if (par->ops->mkdir(par, name, mode, &ino) != 0) { vfs_inode_put(par); return -1; }
    (void)vfs_inherit_acl(par, ino, mode, 1);
    vfs_inode_put(par);
    return 0;
}

int vfs_unlink(const char* path, struct vfs_cred cred) {
    char norm[VFS_PATH_MAX];
    struct vfs_inode* par = 0;
    char name[VFS_NAME_MAX + 1];
    if (normalize(path, norm, sizeof(norm)) != 0) return -1;
    if (resolve_parent(norm, cred, &par, name, sizeof(name)) != 0 || !par) return -1;
    if (name[0] == 0 || vfs_can(par, cred, VFS_W | VFS_X) != 0 ||
        !par->ops || !par->ops->unlink) { vfs_inode_put(par); return -1; }
    {
        int r = par->ops->unlink(par, name);
        vfs_inode_put(par);
        return r;
    }
}

int vfs_rmdir(const char* path, struct vfs_cred cred) {
    char norm[VFS_PATH_MAX];
    struct vfs_inode* par = 0;
    char name[VFS_NAME_MAX + 1];
    if (normalize(path, norm, sizeof(norm)) != 0) return -1;
    if (resolve_parent(norm, cred, &par, name, sizeof(name)) != 0 || !par) return -1;
    if (name[0] == 0 || vfs_can(par, cred, VFS_W | VFS_X) != 0 ||
        !par->ops || !par->ops->rmdir) { vfs_inode_put(par); return -1; }
    {
        int r = par->ops->rmdir(par, name);
        vfs_inode_put(par);
        return r;
    }
}

int vfs_readdir(const char* path, uint32_t index, char* name, int* type,
                struct vfs_cred cred) {
    struct vfs_inode* dir = 0;
    if (!name || !type) return -1;
    if (vfs_resolve(path, cred, &dir) != 0 || !dir) return -1;
    if ((dir->mode & VFS_S_IFMT) != VFS_S_IFDIR || vfs_can(dir, cred, VFS_R) != 0 ||
        !dir->ops || !dir->ops->readdir) { vfs_inode_put(dir); return -1; }
    {
        int r = dir->ops->readdir(dir, index, name, type);
        vfs_inode_put(dir);
        return r;
    }
}
