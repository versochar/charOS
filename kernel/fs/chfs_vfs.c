/* chFS -> VFS adaptörü.
 *
 * chFS "düz yol adlı" bir ramfs'tir: her inode tam yolu (ör. "/a/b") kendi
 * `name` alanında tutar; dizinlerin alt öğe listesi yoktur. Bu adaptör VFS'in
 * bileşen-bileşen yol yürüyüşünü (lookup(dir, name)) tam yolu birleştirip
 * chFS tablosunda arayarak uygular.
 *
 * VFS inode'ları statik bir havuza (chfs_vnode_pool) yerleştirilir; havuza
 * erişim sırasında chFS inode alanları (boyut, mod, sahiplik) tazelenir.
 * VFS referansı 0<->1 geçişleri chFS `ref_count`'una bağlanır: VFS'ten açık
 * bir dosya unlink edilirse chFS silmeyi erteler, son kapatmada blokları
 * serbest bırakır (POSIX unlink-while-open semantiği). */

#include <fs/chfs_vfs.h>
#include <fs/vfs_core.h>
#include <fs/vfs.h>
#include <fs/chfs.h>
#include <string.h>

extern struct inode inode_table[FS_MAX_FILES];
extern int inode_used[FS_MAX_FILES];

static struct vfs_inode chfs_vnode_pool[FS_MAX_FILES];
static struct vfs_sb chfs_sb;
static const struct vfs_inode_ops chfs_v_ops;

/* ---- yol yardımcıları ---- */

/* dir inode'unun tam yolu + ad -> tam yol. Sınır aşılırsa -1. */
static int join_path(char* out, int max, int dir_ino, const char* name) {
    const char* base;
    int bl, nl, need;
    if (dir_ino < 0 || dir_ino >= FS_MAX_FILES || !inode_used[dir_ino]) return -1;
    if (!name || !name[0]) return -1;
    base = inode_table[dir_ino].name;
    bl = (int)strlen(base);
    nl = (int)strlen(name);
    if (bl == 1 && base[0] == '/') {
        need = 1 + nl + 1; /* "/" + name + NUL */
        if (need > max || need > FS_MAX_PATH) return -1;
        strlcpy(out, "/", (size_t)max);
        strlcat(out, name, (size_t)max);
    } else {
        need = bl + 1 + nl + 1; /* base + "/" + name + NUL */
        if (need > max || need > FS_MAX_PATH) return -1;
        strlcpy(out, base, (size_t)max);
        strlcat(out, "/", (size_t)max);
        strlcat(out, name, (size_t)max);
    }
    return 0;
}

static int find_by_path(const char* path) {
    for (int i = 1; i < FS_MAX_FILES; i++) {
        if (inode_used[i] && inode_table[i].name[0] &&
            strcmp(inode_table[i].name, path) == 0)
            return i;
    }
    return -1;
}

/* chFS inode alanlarını VFS inode'una kopyala (ref'e DOKUNMAZ) */
static void chfs_refresh(int ino) {
    struct vfs_inode* v = &chfs_vnode_pool[ino];
    uint32_t kind = (inode_table[ino].type == FT_DIR) ? VFS_S_IFDIR : VFS_S_IFREG;
    v->ino = (uint32_t)ino;
    v->mode = kind | ((uint32_t)inode_table[ino].mode & 0777u);
    v->size = (uint32_t)inode_table[ino].size;
    v->uid = (uint32_t)inode_table[ino].uid;
    v->gid = (uint32_t)inode_table[ino].gid;
    v->nlink = 1;
    v->ops = &chfs_v_ops;
    v->sb = &chfs_sb;
    v->private = 0;
}

/* ---- inode_ops uygulaması ---- */

static int chfs_v_lookup(struct vfs_inode* dir, const char* name, struct vfs_inode** out) {
    char path[FS_MAX_PATH];
    if (!out) return -1;
    if (join_path(path, (int)sizeof(path), (int)dir->ino, name) != 0) return -1;
    int ino = find_by_path(path);
    if (ino < 0) return -1;
    chfs_refresh(ino);
    *out = &chfs_vnode_pool[ino];
    return 0;
}

static int chfs_v_create(struct vfs_inode* dir, const char* name, uint32_t mode,
                         struct vfs_inode** out) {
    char path[FS_MAX_PATH];
    if (!out) return -1;
    if (join_path(path, (int)sizeof(path), (int)dir->ino, name) != 0) return -1;
    if (find_by_path(path) >= 0) return -1;
    int ino = fs_create(path);
    if (ino < 0) return -1;
    inode_table[ino].type = FT_FILE;
    inode_table[ino].mode = (int)(mode & 0777u);
    chfs_refresh(ino);
    chfs_vnode_pool[ino].acl_count = 0; /* 1.4: yeni inode temiz ACL */
    *out = &chfs_vnode_pool[ino];
    return 0;
}

static int chfs_v_mkdir(struct vfs_inode* dir, const char* name, uint32_t mode,
                        struct vfs_inode** out) {
    char path[FS_MAX_PATH];
    if (!out) return -1;
    if (join_path(path, (int)sizeof(path), (int)dir->ino, name) != 0) return -1;
    if (find_by_path(path) >= 0) return -1;
    int ino = fs_mkdir(path);
    if (ino < 0) return -1;
    inode_table[ino].mode = (int)(mode & 0777u);
    chfs_refresh(ino);
    chfs_vnode_pool[ino].acl_count = 0;
    *out = &chfs_vnode_pool[ino];
    return 0;
}

static int chfs_v_unlink(struct vfs_inode* dir, const char* name) {
    char path[FS_MAX_PATH];
    if (join_path(path, (int)sizeof(path), (int)dir->ino, name) != 0) return -1;
    int ino = find_by_path(path);
    if (ino < 0) return -1;
    if (inode_table[ino].type == FT_DIR) return -1; /* EISDIR */
    int r = fs_unlink(path);
    if (r == 0) chfs_vnode_pool[ino].acl_count = 0;
    return r;
}

/* path altında doğrudan çocuk var mı? (rmdir boşluk denetimi) */
static int has_children(const char* path) {
    int pl = (int)strlen(path);
    for (int i = 1; i < FS_MAX_FILES; i++) {
        const char* nm;
        if (!inode_used[i]) continue;
        nm = inode_table[i].name;
        if (!nm[0] || strcmp(nm, path) == 0) continue;
        if (pl == 1 && path[0] == '/') {
            if (nm[0] == '/') {
                int k = 1;
                while (nm[k] && nm[k] != '/') k++;
                if (nm[k] == 0) return 1;
            }
        } else if (strncmp(nm, path, (size_t)pl) == 0 && nm[pl] == '/') {
            const char* rest = nm + pl + 1;
            if (rest[0]) {
                int k = 0;
                while (rest[k] && rest[k] != '/') k++;
                if (rest[k] == 0) return 1;
            }
        }
    }
    return 0;
}

static int chfs_v_rmdir(struct vfs_inode* dir, const char* name) {
    char path[FS_MAX_PATH];
    if (join_path(path, (int)sizeof(path), (int)dir->ino, name) != 0) return -1;
    int ino = find_by_path(path);
    if (ino < 0) return -1;
    if (inode_table[ino].type != FT_DIR) return -1;
    if (has_children(path)) return -1; /* ENOTEMPTY */
    int r = fs_unlink(path);
    if (r == 0) chfs_vnode_pool[ino].acl_count = 0;
    return r;
}

static int chfs_v_read(struct vfs_inode* ino, uint32_t off, void* buf, uint32_t len) {
    int r = chfs_ino_read((int)ino->ino, (int)off, (char*)buf, (int)len);
    if (r >= 0) ino->size = (uint32_t)inode_table[ino->ino].size;
    return r;
}

static int chfs_v_write(struct vfs_inode* ino, uint32_t off, const void* buf, uint32_t len) {
    int r = chfs_ino_write((int)ino->ino, (int)off, (const char*)buf, (int)len);
    if (r >= 0) ino->size = (uint32_t)inode_table[ino->ino].size;
    return r;
}

static int chfs_v_truncate(struct vfs_inode* ino, uint32_t size) {
    int r;
    if (size != 0) return -1; /* adaptör yalnız sıfırlamayı destekler */
    r = chfs_ino_truncate((int)ino->ino);
    if (r == 0) ino->size = 0;
    return r;
}

/* Dizin altındaki doğrudan çocukları (ad, tür) indeksle döndür. */
static int chfs_v_readdir(struct vfs_inode* dir, uint32_t index,
                          char* name, int* type) {
    int di = (int)dir->ino;
    const char* base;
    int bl, is_root;
    uint32_t seen = 0;
    if (!name || !type) return -1;
    if (di < 0 || di >= FS_MAX_FILES || !inode_used[di]) return -1;
    if (inode_table[di].type != FT_DIR) return -1;
    base = inode_table[di].name;
    bl = (int)strlen(base);
    is_root = (bl == 1 && base[0] == '/');
    for (int i = 1; i < FS_MAX_FILES; i++) {
        const char* nm;
        const char* child = 0;
        if (!inode_used[i]) continue;
        nm = inode_table[i].name;
        if (!nm[0]) continue; /* silinmiş-ama-açık */
        if (is_root) {
            int k;
            if (nm[0] != '/') continue;
            k = 1;
            while (nm[k] && nm[k] != '/') k++;
            if (k == 1 || nm[k] != 0) continue;
            child = nm + 1;
        } else {
            int k;
            if (strncmp(nm, base, (size_t)bl) != 0 || nm[bl] != '/') continue;
            child = nm + bl + 1;
            if (!child[0]) continue;
            k = 0;
            while (child[k] && child[k] != '/') k++;
            if (child[k] != 0) continue;
        }
        if (seen == index) {
            strlcpy(name, child, VFS_NAME_MAX + 1);
            *type = (inode_table[i].type == FT_DIR) ? VFS_DT_DIR : VFS_DT_FILE;
            return 0;
        }
        seen++;
    }
    return -1;
}

static const struct vfs_inode_ops chfs_v_ops = {
    chfs_v_lookup,
    chfs_v_create,
    chfs_v_mkdir,
    chfs_v_unlink,
    chfs_v_rmdir,
    chfs_v_read,
    chfs_v_write,
    chfs_v_truncate,
    chfs_v_readdir
};

/* VFS referansı 0->1: chFS inode'unu canlı tut (unlink erteleme). */
static void chfs_v_inode_get(struct vfs_inode* ino) {
    chfs_ino_ref((int)ino->ino);
}

/* VFS referansı 1->0: chFS referansını bırak; silinmişse bloklar serbest. */
static void chfs_v_destroy_inode(struct vfs_inode* ino) {
    chfs_ino_unref((int)ino->ino);
}

static const struct vfs_super_ops chfs_sops = {
    chfs_v_inode_get,
    chfs_v_destroy_inode
};

struct vfs_sb* chfs_vfs_sb(void) {
    return chfs_sb.root ? &chfs_sb : 0;
}

int chfs_vfs_init(void) {
    vfs_init();
    memset(chfs_vnode_pool, 0, sizeof(chfs_vnode_pool));
    chfs_sb.sops = &chfs_sops;
    chfs_sb.private = 0;
    chfs_sb.root = 0;
    /* chFS kök inode'u (0) ""/" olarak başlatılmış olmalı */
    if (FS_MAX_FILES <= 0 || !inode_used[0]) return -1;
    chfs_refresh(0);
    chfs_vnode_pool[0].ref = 0;
    chfs_sb.root = &chfs_vnode_pool[0];
    if (vfs_mount("/", &chfs_sb) != 0) {
        chfs_sb.root = 0;
        return -1;
    }
    return 0;
}
