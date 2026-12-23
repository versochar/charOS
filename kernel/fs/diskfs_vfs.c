/* 1.2: diskfs -> VFS adaptörü (gerçek diskfs API'leri üzerinde).
 * diskfs yol tabanlı ("/a/b", maks 23 karakter) bir FS'tir; VFS inode'ları
 * statik havuza yerleştirilir ve yol -> diskfs çağrısı eşlenir. */
#include <fs/diskfs_vfs.h>
#include <fs/diskfs.h>
#include <string.h>

#define DFS_VNODES 64
#define DFS_PATH_MAX 24   /* diskfs df_valid_path: strlen < 24 */

struct dfs_vnode {
    int used;
    char path[DFS_PATH_MAX];
    struct vfs_inode inode;
};

static struct dfs_vnode vpool[DFS_VNODES];
static struct vfs_sb dfs_sb;
static const struct vfs_inode_ops dfs_ops;
static void dfs_clear_xattrs_path(const char* path);

static int dstrlen(const char* s) { int n = 0; while (s && s[n]) n++; return n; }
static int dstrcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static void dstrcpy(char* d, const char* s) {
    while ((*d++ = *s++)) { }
}

/* dir yol + ad -> diskfs yolu; sınır aşılırsa -1. */
static int dfs_join(char* out, const char* dirpath, const char* name) {
    int dl, nl, o = 0;
    if (!dirpath || !name || !name[0]) return -1;
    dl = dstrlen(dirpath);
    nl = dstrlen(name);
    if (dl == 1 && dirpath[0] == '/') {
        if (1 + nl + 1 > DFS_PATH_MAX) return -1;
        out[o++] = '/';
    } else {
        if (dl + 1 + nl + 1 > DFS_PATH_MAX) return -1;
        for (int i = 0; i < dl; i++) out[o++] = dirpath[i];
        out[o++] = '/';
    }
    for (int i = 0; i < nl; i++) out[o++] = name[i];
    out[o] = 0;
    return o < DFS_PATH_MAX ? 0 : -1;
}

static int dfs_xattr_acl_decode(const uint8_t* v, uint32_t len,
                                struct vfs_acl_entry* out, int max) {
    if (!v || len < 4 || (len - 4u) % 8u != 0) return -1;
    uint32_t ver = (uint32_t)v[0] | ((uint32_t)v[1] << 8) |
                   ((uint32_t)v[2] << 16) | ((uint32_t)v[3] << 24);
    if (ver != VFS_ACL_XATTR_VERSION) return -1;
    uint32_t n = (len - 4u) / 8u;
    if (n == 0 || n > VFS_ACL_MAX || (int)n > max) return -1;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t* e = v + 4u + i * 8u;
        out[i].tag = (uint32_t)e[0] | ((uint32_t)e[1] << 8);
        out[i].perm = (uint32_t)e[2] | ((uint32_t)e[3] << 8);
        out[i].id = (uint32_t)e[4] | ((uint32_t)e[5] << 8) |
                    ((uint32_t)e[6] << 16) | ((uint32_t)e[7] << 24);
        if (out[i].perm & ~7u) return -1;
    }
    return (int)n;
}
static int dfs_xattr_acl_encode(const struct vfs_acl_entry* e, int count,
                                uint8_t* out, uint32_t max) {
    uint32_t need = 4u + (uint32_t)count * 8u;
    if (!out || max < need) return -1;
    out[0] = (uint8_t)(VFS_ACL_XATTR_VERSION & 0xFF);
    out[1] = (uint8_t)(VFS_ACL_XATTR_VERSION >> 8); out[2] = 0; out[3] = 0;
    for (int i = 0; i < count; i++) {
        uint8_t* p = out + 4 + i * 8;
        p[0] = (uint8_t)(e[i].tag & 0xFF); p[1] = (uint8_t)(e[i].tag >> 8);
        p[2] = (uint8_t)(e[i].perm & 0xFF); p[3] = 0;
        p[4] = (uint8_t)(e[i].id & 0xFF); p[5] = (uint8_t)((e[i].id >> 8) & 0xFF);
        p[6] = (uint8_t)((e[i].id >> 16) & 0xFF); p[7] = (uint8_t)(e[i].id >> 24);
    }
    return (int)need;
}

static struct dfs_vnode* dfs_vnode_for(const char* path, const struct dfs_stat* st) {
    struct dfs_vnode* v = 0;
    for (int i = 0; i < DFS_VNODES; i++) {
        if (vpool[i].used && dstrcmp(vpool[i].path, path) == 0) { v = &vpool[i]; break; }
    }
    if (!v) {
        for (int i = 0; i < DFS_VNODES; i++) {
            if (!vpool[i].used) { v = &vpool[i]; break; }
        }
        if (!v) return 0;
        memset(v, 0, sizeof(*v));
        v->used = 1;
        dstrcpy(v->path, path);
        v->inode.ino = (uint32_t)(v - vpool);
        v->inode.ops = &dfs_ops;
        v->inode.sb = &dfs_sb;
        v->inode.private = v;
    }
    v->inode.mode = (st->is_dir ? VFS_S_IFDIR : VFS_S_IFREG) |
                    (st->is_dir ? 0755u : 0644u);
    v->inode.size = st->size;
    v->inode.uid = 0;
    v->inode.gid = 0;
    v->inode.nlink = 1;
    /* 1.4b: diskteki kalici ACL'i vfs_inode'a yukle */
    int ac = df_acl_get(path, v->inode.acl, VFS_ACL_MAX);
    v->inode.acl_count = (ac > 0) ? (uint32_t)ac : 0;
    /* 1.4c: default ACL + xattr tablosunu yukle */
    v->inode.acl_default_count = 0;
    for (uint32_t i = 0; i < VFS_ACL_MAX; i++) {
        v->inode.acl_default[i].tag = 0; v->inode.acl_default[i].id = 0; v->inode.acl_default[i].perm = 0;
    }
    v->inode.xattr_count = 0;
    memset(v->inode.xattr, 0, sizeof(v->inode.xattr));
    {
        uint8_t raw[VFS_XATTR_VALUE_MAX]; uint32_t rl = sizeof(raw);
        if (df_xattr_get(path, VFS_XATTR_ACL_DEFAULT, raw, &rl) == 0) {
            struct vfs_acl_entry da[VFS_ACL_MAX];
            int dn = dfs_xattr_acl_decode(raw, rl, da, VFS_ACL_MAX);
            if (dn > 0) {
                for (int i = 0; i < dn; i++) v->inode.acl_default[i] = da[i];
                v->inode.acl_default_count = (uint32_t)dn;
            }
        }
        char names[256];
        int nb = df_xattr_list(path, names, sizeof(names));
        int pos = 0;
        while (nb > 0 && pos < nb) {
            int nl = 0; while (pos + nl < nb && names[pos + nl]) nl++;
            if (nl > 0) {
                const char* nm = names + pos;
                if (dstrcmp(nm, VFS_XATTR_ACL_ACCESS) != 0 &&
                    dstrcmp(nm, VFS_XATTR_ACL_DEFAULT) != 0) {
                    uint8_t val[VFS_XATTR_VALUE_MAX]; uint32_t vl = sizeof(val);
                    if (df_xattr_get(path, nm, val, &vl) == 0 && vl <= VFS_XATTR_VALUE_MAX) {
                        for (uint32_t xi = 0; xi < VFS_XATTR_MAX; xi++) {
                            if (!v->inode.xattr[xi].used) {
                                v->inode.xattr[xi].used = 1;
                                int k = 0; while (nm[k] && k < VFS_XATTR_NAME_MAX - 1) { v->inode.xattr[xi].name[k] = nm[k]; k++; }
                                v->inode.xattr[xi].name[k] = 0;
                                v->inode.xattr[xi].len = vl;
                                for (uint32_t q = 0; q < vl; q++) v->inode.xattr[xi].value[q] = val[q];
                                v->inode.xattr_count++;
                                break;
                            }
                        }
                    }
                }
            }
            pos += nl + 1;
        }
    }
    return v;
}

static int dfs_resolve_path(struct vfs_inode* dir, const char* name,
                            char* path, struct dfs_stat* st) {
    struct dfs_vnode* dv;
    if (!dir || !dir->private || !name) return -1;
    dv = (struct dfs_vnode*)dir->private;
    if (dfs_join(path, dv->path, name) != 0) return -1;
    if (df_stat(path, st) != 0) return -1;
    return 0;
}

static int op_lookup(struct vfs_inode* dir, const char* name, struct vfs_inode** out) {
    char path[DFS_PATH_MAX];
    struct dfs_stat st;
    if (!out) return -1;
    if (dfs_resolve_path(dir, name, path, &st) != 0) return -1;
    struct dfs_vnode* v = dfs_vnode_for(path, &st);
    if (!v) return -1;
    *out = &v->inode;
    return 0;
}

static int op_create(struct vfs_inode* dir, const char* name, uint32_t mode,
                     struct vfs_inode** out) {
    char path[DFS_PATH_MAX];
    struct dfs_stat st;
    static const char empty[1] = {0};
    if (!dir || !name || !out) return -1;
    struct dfs_vnode* dv = (struct dfs_vnode*)dir->private;
    if (dfs_join(path, dv->path, name) != 0) return -1;
    if (df_stat(path, &st) == 0) return -1; /* zaten var */
    if (dfile_write(path, empty, 0) != 0) return -1;
    if (df_stat(path, &st) != 0) return -1;
    struct dfs_vnode* v = dfs_vnode_for(path, &st);
    if (!v) return -1;
    v->inode.mode = VFS_S_IFREG | (mode & 0777u);
    v->inode.acl_count = 0;
    v->inode.acl_default_count = 0;
    v->inode.xattr_count = 0;
    (void)df_acl_clear(path);
    dfs_clear_xattrs_path(path);
    *out = &v->inode;
    return 0;
}

static int op_mkdir(struct vfs_inode* dir, const char* name, uint32_t mode,
                    struct vfs_inode** out) {
    char path[DFS_PATH_MAX];
    struct dfs_stat st;
    if (!dir || !name || !out) return -1;
    struct dfs_vnode* dv = (struct dfs_vnode*)dir->private;
    if (dfs_join(path, dv->path, name) != 0) return -1;
    if (df_mkdir(path) != 0) return -1;
    if (df_stat(path, &st) != 0) return -1;
    struct dfs_vnode* v = dfs_vnode_for(path, &st);
    if (!v) return -1;
    v->inode.mode = VFS_S_IFDIR | (mode & 0777u);
    v->inode.acl_count = 0;
    v->inode.acl_default_count = 0;
    v->inode.xattr_count = 0;
    (void)df_acl_clear(path);
    dfs_clear_xattrs_path(path);
    *out = &v->inode;
    return 0;
}

static void dfs_clear_acl_path(const char* path) {
    for (int i = 0; i < DFS_VNODES; i++)
        if (vpool[i].used && dstrcmp(vpool[i].path, path) == 0)
            vpool[i].inode.acl_count = 0;
}
static int op_unlink(struct vfs_inode* dir, const char* name) {
    char path[DFS_PATH_MAX];
    struct dfs_stat st;
    if (dfs_resolve_path(dir, name, path, &st) != 0) return -1;
    if (st.is_dir) return -1;
    int r = df_remove(path);
    if (r == 0) { dfs_clear_acl_path(path); (void)df_acl_clear(path); dfs_clear_xattrs_path(path); }
    return r;
}

static int op_rmdir(struct vfs_inode* dir, const char* name) {
    char path[DFS_PATH_MAX];
    struct dfs_stat st;
    if (dfs_resolve_path(dir, name, path, &st) != 0) return -1;
    if (!st.is_dir) return -1;
    int r = df_remove(path);
    if (r == 0) { dfs_clear_acl_path(path); (void)df_acl_clear(path); dfs_clear_xattrs_path(path); }
    return r;
}

static int dfs_acl_set_cb(struct vfs_inode* ino, const struct vfs_acl_entry* entries, int count) {
    if (!ino || !ino->private) return -1;
    struct dfs_vnode* v = (struct dfs_vnode*)ino->private;
    return df_acl_set(v->path, entries, count);
}
static int dfs_acl_default_set_cb(struct vfs_inode* ino, const struct vfs_acl_entry* entries, int count) {
    if (!ino || !ino->private) return -1;
    struct dfs_vnode* v = (struct dfs_vnode*)ino->private;
    if (count == 0) return df_xattr_remove(v->path, VFS_XATTR_ACL_DEFAULT);
    uint8_t buf[VFS_XATTR_VALUE_MAX];
    int n = dfs_xattr_acl_encode(entries, count, buf, sizeof(buf));
    if (n < 0) return -1;
    return df_xattr_set(v->path, VFS_XATTR_ACL_DEFAULT, buf, (uint32_t)n);
}
static int dfs_xattr_set_cb(struct vfs_inode* ino, const char* name, const void* val, uint32_t len) {
    if (!ino || !ino->private || !name) return -1;
    struct dfs_vnode* v = (struct dfs_vnode*)ino->private;
    return df_xattr_set(v->path, name, val, len);
}
static int dfs_xattr_remove_cb(struct vfs_inode* ino, const char* name) {
    if (!ino || !ino->private || !name) return -1;
    struct dfs_vnode* v = (struct dfs_vnode*)ino->private;
    return df_xattr_remove(v->path, name);
}
static void dfs_clear_xattrs_path(const char* path) {
    char names[256];
    int nb = df_xattr_list(path, names, sizeof(names));
    int pos = 0;
    while (nb > 0 && pos < nb) {
        int nl = 0; while (pos + nl < nb && names[pos + nl]) nl++;
        if (nl > 0) {
            char nm[VFS_XATTR_NAME_MAX];
            int k = 0; while (k < nl && k < VFS_XATTR_NAME_MAX - 1) { nm[k] = names[pos + k]; k++; }
            nm[k] = 0;
            (void)df_xattr_remove(path, nm);
        }
        pos += nl + 1;
    }
}

static int op_read(struct vfs_inode* ino, uint32_t off, void* buf, uint32_t len) {
    static char fbuf[DISKFS_MAXFILE];
    struct dfs_stat st;
    struct dfs_vnode* v;
    if (!ino || !buf || !ino->private) return -1;
    v = (struct dfs_vnode*)ino->private;
    if (df_stat(v->path, &st) != 0) return -1;
    if (off >= st.size) return 0;
    if (st.size > 0) {
        int n = dfile_read(v->path, fbuf, (int)st.size);
        if (n < 0) return -1;
    }
    uint32_t avail = st.size - off;
    uint32_t n = len < avail ? len : avail;
    memcpy(buf, fbuf + off, n);
    return (int)n;
}

static int op_write(struct vfs_inode* ino, uint32_t off, const void* buf, uint32_t len) {
    static char fbuf[DISKFS_MAXFILE];
    struct dfs_stat st;
    struct dfs_vnode* v;
    if (!ino || !buf || !ino->private) return -1;
    v = (struct dfs_vnode*)ino->private;
    if (df_stat(v->path, &st) != 0) return -1;
    if (st.is_dir) return -1;
    if (off > st.size) return -1;
    if ((uint64_t)off + len > DISKFS_MAXFILE) return -1;
    memset(fbuf, 0, sizeof(fbuf));
    if (st.size > 0) {
        int r = dfile_read(v->path, fbuf, (int)st.size);
        if (r < 0) return -1;
    }
    if (len > 0) memcpy(fbuf + off, buf, len);
    uint32_t nsize = st.size;
    if (off + len > nsize) nsize = off + len;
    int w = dfile_write(v->path, fbuf, (int)nsize);
    if (w < 0) return -1;
    ino->size = nsize;
    return (int)len;
}

static int op_truncate(struct vfs_inode* ino, uint32_t size) {
    static char fbuf[DISKFS_MAXFILE];
    struct dfs_stat st;
    struct dfs_vnode* v;
    if (!ino || !ino->private) return -1;
    v = (struct dfs_vnode*)ino->private;
    if (df_stat(v->path, &st) != 0) return -1;
    if (st.is_dir) return -1;
    if (size == 0) {
        int r = df_truncate(v->path);
        if (r == 0) ino->size = 0;
        return r;
    }
    if (size > DISKFS_MAXFILE) return -1;
    memset(fbuf, 0, sizeof(fbuf));
    if (st.size > 0) {
        int r = dfile_read(v->path, fbuf, (int)st.size);
        if (r < 0) return -1;
    }
    int w = dfile_write(v->path, fbuf, (int)size);
    if (w < 0) return -1;
    ino->size = size;
    return 0;
}

static int op_readdir(struct vfs_inode* dir, uint32_t index, char* name, int* type) {
    static char lbuf[1024];
    char cpath[DFS_PATH_MAX];
    struct dfs_vnode* dv;
    if (!dir || !dir->private || !name || !type) return -1;
    dv = (struct dfs_vnode*)dir->private;
    int n = df_readdir(dv->path, lbuf, sizeof(lbuf));
    if (n <= 0) return -1;
    uint32_t idx = 0;
    int pos = 0;
    while (pos < n) {
        int len = 0;
        while (pos + len < n && lbuf[pos + len] != '\n') len++;
        if (len > 0) {
            if (idx == index) {
                if (len > VFS_NAME_MAX) len = VFS_NAME_MAX;
                for (int k = 0; k < len; k++) name[k] = lbuf[pos + k];
                name[len] = 0;
                *type = VFS_DT_FILE;
                if (dfs_join(cpath, dv->path, name) == 0) {
                    struct dfs_stat st;
                    if (df_stat(cpath, &st) == 0 && st.is_dir) *type = VFS_DT_DIR;
                }
                return 0;
            }
            idx++;
        }
        pos += len + 1;
    }
    return -1;
}

static const struct vfs_inode_ops dfs_ops = {
    op_lookup, op_create, op_mkdir, op_unlink, op_rmdir,
    op_read, op_write, op_truncate, op_readdir, dfs_acl_set_cb,
    dfs_acl_default_set_cb, dfs_xattr_set_cb, dfs_xattr_remove_cb
};

struct vfs_sb* diskfs_vfs_sb(void) {
    return dfs_sb.root ? &dfs_sb : 0;
}

static int dfs_setup(void) {
    struct dfs_stat rst;
    memset(vpool, 0, sizeof(vpool));
    dfs_sb.sops = 0;
    dfs_sb.private = 0;
    dfs_sb.root = 0;
    /* diskfs kökü "/" her zaman mevcuttur (stat özel-case) */
    rst.size = 0;
    rst.is_dir = 1;
    struct dfs_vnode* rv = dfs_vnode_for("/", &rst);
    if (!rv) return -1;
    rv->inode.ref = 0;
    dfs_sb.root = &rv->inode;
    return 0;
}

int diskfs_vfs_mount_at(const char* path) {
    if (!dfs_sb.root && dfs_setup() != 0) return -1;
    if (!path) return -1;
    return vfs_mount(path, &dfs_sb);
}

int diskfs_vfs_init(void) {
    if (dfs_setup() != 0) return -1;
    if (vfs_mount("/disk", &dfs_sb) != 0) {
        /* önceden mount edilmiş olabilir (yeniden init) */
        return -1;
    }
    return 0;
}
