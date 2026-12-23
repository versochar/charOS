#ifndef CHAROS_FS_VFS_CORE_H
#define CHAROS_FS_VFS_CORE_H

/* Bağımsız VFS çekirdeği: mount tablosu, yol çözümleme, inode referans
 * sayımı ve dosya tanımlayıcıları. Dosya sistemi sürücüleri `vfs_inode_ops`
 * arayüzünü uygular; VFS politika (izin, yol ayrıştırma, ref) uygular.
 *
 * Not: bu, mevcut chFS/diskfs çağrılarının yerini HENÜZ almıyor; migration
 * için temel katmandır (bkz. docs/ROADMAP.md). */

#include <stdint.h>

#define VFS_NAME_MAX   255
#define VFS_PATH_MAX   1024
#define VFS_MAX_MOUNTS 16
#define VFS_MAX_FILES  128
/* 1.2: mount namespace havuzu (per-task mount tablosu) */
#define VFS_MAX_NS     8

/* inode türü/izin bitleri (POSIX benzeri) */
#define VFS_S_IFMT  0xF000u
#define VFS_S_IFDIR 0x4000u
#define VFS_S_IFREG 0x8000u
#define VFS_S_IFLNK 0xA000u

#define VFS_R 4
#define VFS_W 2
#define VFS_X 1

/* 1.4 ACL: POSIX tarzi ayrik erisim listesi (inode basina sinirli) */
#define VFS_ACL_MAX 8
/* 1.4c: xattr + default ACL */
#define VFS_XATTR_MAX 4
#define VFS_XATTR_NAME_MAX 32
#define VFS_XATTR_VALUE_MAX 96
#define VFS_ACL_XATTR_VERSION 0x0002u
#define VFS_XATTR_ACL_ACCESS "system.posix_acl_access"
#define VFS_XATTR_ACL_DEFAULT "system.posix_acl_default"
#define VFS_ACL_USER_OBJ  0x01u
#define VFS_ACL_USER      0x02u
#define VFS_ACL_GROUP_OBJ 0x04u
#define VFS_ACL_GROUP     0x08u
#define VFS_ACL_MASK      0x10u
#define VFS_ACL_OTHER     0x20u

struct vfs_acl_entry {
    uint32_t tag;
    uint32_t id;    /* USER/GROUP icin uid/gid; digerlerinde 0 */
    uint32_t perm;  /* VFS_R | VFS_W | VFS_X */
};

/* açma bayrakları */
#define VFS_O_RDONLY 1
#define VFS_O_WRONLY 2
#define VFS_O_RDWR   3
#define VFS_O_ACCMODE 3
#define VFS_O_CREAT  4
#define VFS_O_TRUNC  8
#define VFS_O_APPEND 16

/* readdir türleri */
#define VFS_DT_FILE 0
#define VFS_DT_DIR  1

struct vfs_inode;
struct vfs_sb;

struct vfs_inode_ops {
    int (*lookup)(struct vfs_inode* dir, const char* name, struct vfs_inode** out);
    int (*create)(struct vfs_inode* dir, const char* name, uint32_t mode, struct vfs_inode** out);
    int (*mkdir)(struct vfs_inode* dir, const char* name, uint32_t mode, struct vfs_inode** out);
    int (*unlink)(struct vfs_inode* dir, const char* name);
    int (*rmdir)(struct vfs_inode* dir, const char* name);
    int (*read)(struct vfs_inode* ino, uint32_t off, void* buf, uint32_t len);
    int (*write)(struct vfs_inode* ino, uint32_t off, const void* buf, uint32_t len);
    int (*truncate)(struct vfs_inode* ino, uint32_t size);
    int (*readdir)(struct vfs_inode* dir, uint32_t index, char* name, int* type);
    /* 1.4b: opsiyonel kalici ACL geri cagrisi (orn. diskfs -> df_acl_set) */
    int (*acl_set)(struct vfs_inode* ino, const struct vfs_acl_entry* entries, int count);
    int (*acl_default_set)(struct vfs_inode* ino, const struct vfs_acl_entry* entries, int count);
    int (*xattr_set)(struct vfs_inode* ino, const char* name, const void* val, uint32_t len);
    int (*xattr_remove)(struct vfs_inode* ino, const char* name);
};

struct vfs_xattr {
    uint32_t used;
    char name[VFS_XATTR_NAME_MAX];
    uint32_t len;
    uint8_t value[VFS_XATTR_VALUE_MAX];
};

struct vfs_super_ops {
    void (*inode_get)(struct vfs_inode* ino);     /* ref 0->1 (opsiyonel) */
    void (*destroy_inode)(struct vfs_inode* ino); /* ref 1->0 (opsiyonel) */
};

struct vfs_inode {
    uint32_t ino;
    uint32_t mode;
    uint32_t size;
    uint32_t uid, gid;
    uint32_t nlink;
    uint32_t acl_count;
    struct vfs_acl_entry acl[VFS_ACL_MAX];
    uint32_t acl_default_count;
    struct vfs_acl_entry acl_default[VFS_ACL_MAX];
    uint32_t xattr_count;
    struct vfs_xattr xattr[VFS_XATTR_MAX];
    int ref;
    const struct vfs_inode_ops* ops;
    struct vfs_sb* sb;
    void* private;
};

struct vfs_sb {
    const struct vfs_super_ops* sops;
    struct vfs_inode* root;
    void* private;
};

struct vfs_file {
    int used;
    struct vfs_inode* inode;
    uint32_t offset;
    int flags;
    int ref;
};

struct vfs_cred {
    uint32_t uid, gid;
};

void vfs_init(void);

struct vfs_inode* vfs_inode_get(struct vfs_inode* i);
void vfs_inode_put(struct vfs_inode* i);

int vfs_mount(const char* path, struct vfs_sb* sb);
int vfs_umount(const char* path);

/* 1.2 mount namespace: her namespace kendi mount tablosuna sahiptir.
 * VFS çağrıları etkin namespace üzerinde çalışır (varsayılan 0). */
int vfs_ns_current(void);
int vfs_ns_switch(int id);
int vfs_ns_clone(int src);   /* mount tablosunu kopyalar, yeni id döner */

/* Yol çözümleme; başarılıysa *out referanslı inode (vfs_inode_put ile bırak). */
int vfs_resolve(const char* path, struct vfs_cred cred, struct vfs_inode** out);
/* İzin denetimi: req VFS_R/W/X. 0 = izinli. ACL varsa mode bitleri yerine
 * ACL degerlendirilir (owner -> named user -> grup -> other; MASK uygulanir). */
int vfs_can(const struct vfs_inode* ino, struct vfs_cred cred, int req);
/* ACL yonetimi: count=0 temizler; USER_OBJ/GROUP_OBJ/OTHER zorunlu, named
 * USER/GROUP varsa MASK zorunlu. get: out=0 ise count dondurur; max kucukse -1. */
int vfs_acl_set(struct vfs_inode* ino, const struct vfs_acl_entry* entries, int count);
int vfs_acl_get(const struct vfs_inode* ino, struct vfs_acl_entry* out, int max);
int vfs_acl_clear(struct vfs_inode* ino);
/* 1.4c: default ACL + xattr */
int vfs_default_acl_set(struct vfs_inode* ino, const struct vfs_acl_entry* entries, int count);
int vfs_default_acl_get(const struct vfs_inode* ino, struct vfs_acl_entry* out, int max);
int vfs_default_acl_clear(struct vfs_inode* ino);
int vfs_xattr_set(struct vfs_inode* ino, const char* name, const void* val, uint32_t len);
int vfs_xattr_get(const struct vfs_inode* ino, const char* name, void* out, uint32_t* len);
int vfs_xattr_list(const struct vfs_inode* ino, char* out, int max);
int vfs_xattr_remove(struct vfs_inode* ino, const char* name);

int vfs_open(const char* path, int flags, struct vfs_cred cred, struct vfs_file** out);
int vfs_close(struct vfs_file* f);
int vfs_read(struct vfs_file* f, void* buf, uint32_t len);
int vfs_write(struct vfs_file* f, const void* buf, uint32_t len);
int vfs_seek(struct vfs_file* f, uint32_t off);
int vfs_mkdir(const char* path, uint32_t mode, struct vfs_cred cred);
int vfs_unlink(const char* path, struct vfs_cred cred);
int vfs_rmdir(const char* path, struct vfs_cred cred);
int vfs_readdir(const char* path, uint32_t index, char* name, int* type, struct vfs_cred cred);

#endif
