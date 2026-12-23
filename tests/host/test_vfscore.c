/* VFS çekirdeği host testi - gerçek kernel/fs/vfs_core.c + bellek-içi
 * test dosya sistemi (vfs_inode_ops arayüzünü uygular).
 * Doğrular: mount/umount, en-uzun-önek, yol normalizasyonu, izinler,
 * open/create/trunc/append, read/write, mkdir/unlink, readdir, ref sayımı. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <fs/vfs_core.h>

/* ================= bellek-içi test dosya sistemi ================= */
#define TNODES 64
#define TCHILD 16
#define TDATA  4096

struct tnode {
    int used;
    char name[64];
    uint32_t mode;
    struct tnode* parent;
    struct tnode* child[TCHILD];
    int nchild;
    uint8_t data[TDATA];
    uint32_t size;
    struct vfs_inode inode;
};

static struct tnode tpool[TNODES];
static int tnext = 0;
static struct vfs_sb tsb;
static const struct vfs_inode_ops tops; /* aşağıda tanımlı */

static struct tnode* node_of(struct vfs_inode* i) { return (struct tnode*)i->private; }

static struct tnode* tnew(const char* name, uint32_t mode, struct tnode* parent) {
    for (int i = 0; i < TNODES; i++) {
        if (!tpool[i].used) {
            struct tnode* n = &tpool[i];
            memset(n, 0, sizeof(*n));
            n->used = 1;
            strncpy(n->name, name, sizeof(n->name) - 1);
            n->mode = mode;
            n->parent = parent;
            n->inode.ino = (uint32_t)i;
            n->inode.mode = mode;
            n->inode.uid = 0; n->inode.gid = 0; n->inode.nlink = 1;
            n->inode.ref = 0;
            n->inode.sb = &tsb;
            n->inode.private = n;
            n->inode.ops = &tops;
            return n;
        }
    }
    return 0;
}

static int op_lookup(struct vfs_inode* dir, const char* name, struct vfs_inode** out) {
    struct tnode* d = node_of(dir);
    for (int i = 0; i < d->nchild; i++)
        if (!strcmp(d->child[i]->name, name)) { *out = &d->child[i]->inode; return 0; }
    return -1;
}
static int op_create(struct vfs_inode* dir, const char* name, uint32_t mode, struct vfs_inode** out) {
    struct tnode* d = node_of(dir);
    if (d->nchild >= TCHILD) return -1;
    for (int i = 0; i < d->nchild; i++) if (!strcmp(d->child[i]->name, name)) return -1;
    struct tnode* n = tnew(name, VFS_S_IFREG | (mode & 0777), d);
    if (!n) return -1;
    d->child[d->nchild++] = n;
    *out = &n->inode;
    return 0;
}
static int op_mkdir(struct vfs_inode* dir, const char* name, uint32_t mode, struct vfs_inode** out) {
    struct tnode* d = node_of(dir);
    if (d->nchild >= TCHILD) return -1;
    for (int i = 0; i < d->nchild; i++) if (!strcmp(d->child[i]->name, name)) return -1;
    struct tnode* n = tnew(name, VFS_S_IFDIR | (mode & 0777), d);
    if (!n) return -1;
    d->child[d->nchild++] = n;
    *out = &n->inode;
    return 0;
}
static void tdetach(struct tnode* d, int idx) {
    for (int i = idx; i + 1 < d->nchild; i++) d->child[i] = d->child[i + 1];
    d->nchild--;
}
static int op_unlink(struct vfs_inode* dir, const char* name) {
    struct tnode* d = node_of(dir);
    for (int i = 0; i < d->nchild; i++) {
        if (!strcmp(d->child[i]->name, name)) {
            if ((d->child[i]->mode & VFS_S_IFMT) == VFS_S_IFDIR) return -1;
            d->child[i]->used = 0;
            tdetach(d, i);
            return 0;
        }
    }
    return -1;
}
static int op_rmdir(struct vfs_inode* dir, const char* name) {
    struct tnode* d = node_of(dir);
    for (int i = 0; i < d->nchild; i++) {
        if (!strcmp(d->child[i]->name, name)) {
            if ((d->child[i]->mode & VFS_S_IFMT) != VFS_S_IFDIR) return -1;
            if (d->child[i]->nchild != 0) return -1;
            d->child[i]->used = 0;
            tdetach(d, i);
            return 0;
        }
    }
    return -1;
}
static int op_read(struct vfs_inode* ino, uint32_t off, void* buf, uint32_t len) {
    struct tnode* n = node_of(ino);
    if (off >= n->size) return 0;
    if (off + len > n->size) len = n->size - off;
    memcpy(buf, n->data + off, len);
    return (int)len;
}
static int op_write(struct vfs_inode* ino, uint32_t off, const void* buf, uint32_t len) {
    struct tnode* n = node_of(ino);
    if (off >= TDATA) return -1;
    if (off + len > TDATA) len = TDATA - off;
    memcpy(n->data + off, buf, len);
    if (off + len > n->size) { n->size = off + len; ino->size = n->size; }
    return (int)len;
}
static int op_truncate(struct vfs_inode* ino, uint32_t size) {
    struct tnode* n = node_of(ino);
    if (size > TDATA) return -1;
    n->size = size; ino->size = size;
    return 0;
}
static int op_readdir(struct vfs_inode* dir, uint32_t index, char* name, int* type) {
    struct tnode* d = node_of(dir);
    if ((int)index >= d->nchild) return -1;
    strcpy(name, d->child[index]->name);
    *type = ((d->child[index]->mode & VFS_S_IFMT) == VFS_S_IFDIR) ? VFS_DT_DIR : VFS_DT_FILE;
    return 0;
}

static const struct vfs_inode_ops tops = {
    op_lookup, op_create, op_mkdir, op_unlink, op_rmdir,
    op_read, op_write, op_truncate, op_readdir
};

/* ================= yardımcılar ================= */
static int pass = 0, fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); pass++; } \
    else { printf("FAIL %s\n", msg); fail++; } \
} while (0)

static struct vfs_cred root = {0, 0};
static struct vfs_cred user = {1000, 1000};

static int slurp(const char* path, char* out, int max, struct vfs_cred cred) {
    struct vfs_file* f;
    int total = 0, n;
    if (vfs_open(path, VFS_O_RDONLY, cred, &f) != 0) return -1;
    while (total < max - 1 && (n = vfs_read(f, out + total, max - 1 - total)) > 0)
        total += n;
    out[total] = 0;
    vfs_close(f);
    return total;
}

static int test_acl_encode(const struct vfs_acl_entry* e, int count, uint8_t* out) {
    out[0] = 2; out[1] = 0; out[2] = 0; out[3] = 0;
    for (int i = 0; i < count; i++) {
        uint8_t* p = out + 4 + i * 8;
        p[0] = (uint8_t)(e[i].tag & 0xFF); p[1] = (uint8_t)(e[i].tag >> 8);
        p[2] = (uint8_t)(e[i].perm & 0xFF); p[3] = 0;
        p[4] = (uint8_t)(e[i].id & 0xFF); p[5] = (uint8_t)((e[i].id >> 8) & 0xFF);
        p[6] = (uint8_t)((e[i].id >> 16) & 0xFF); p[7] = (uint8_t)(e[i].id >> 24);
    }
    return 4 + count * 8;
}

int main(void) {
    vfs_init();

    /* kök FS */
    struct tnode* r = tnew("/", VFS_S_IFDIR | 0755, 0);
    tsb.root = &r->inode;
    tsb.sops = 0;
    tsb.private = 0;
    r->inode.ops = &tops;
    CHECK(vfs_mount("/", &tsb) == 0, "kok mount");
    CHECK(vfs_mount("/", &tsb) != 0, "ayni noktaya ikinci mount reddedildi");

    /* 1. mkdir + dosya oluştur/yaz/oku */
    CHECK(vfs_mkdir("/a", 0755, root) == 0, "mkdir /a");
    CHECK(vfs_mkdir("/a/b", 0755, root) == 0, "mkdir /a/b");
    {
        struct vfs_file* f;
        CHECK(vfs_open("/a/b/f", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "create /a/b/f");
        CHECK(vfs_write(f, "merhaba", 7) == 7, "write 7");
        vfs_close(f);
    }
    {
        char buf[32];
        CHECK(slurp("/a/b/f", buf, sizeof(buf), root) == 7 && !memcmp(buf, "merhaba", 7),
              "read-back icerik");
    }

    /* 2. resolve mod/tür */
    {
        struct vfs_inode* i = 0;
        CHECK(vfs_resolve("/a/b", root, &i) == 0 && (i->mode & VFS_S_IFMT) == VFS_S_IFDIR,
              "resolve dizin");
        vfs_inode_put(i);
        i = 0;
        CHECK(vfs_resolve("/a/b/f", root, &i) == 0 && (i->mode & VFS_S_IFMT) == VFS_S_IFREG,
              "resolve dosya");
        vfs_inode_put(i);
        i = 0;
        CHECK(vfs_resolve("/yok", root, &i) != 0, "olmayan yol reddedildi");
    }

    /* 3. readdir */
    {
        char nm[VFS_NAME_MAX + 1]; int ty;
        CHECK(vfs_readdir("/a", 0, nm, &ty, root) == 0 && !strcmp(nm, "b") && ty == VFS_DT_DIR,
              "readdir /a -> b (dir)");
        CHECK(vfs_readdir("/a", 1, nm, &ty, root) != 0, "readdir sonu reddedildi");
    }

    /* 4. yol normalizasyonu */
    {
        struct vfs_inode* i = 0;
        CHECK(vfs_resolve("/a//b/./f", root, &i) == 0, "// ve . normalize");
        vfs_inode_put(i); i = 0;
        CHECK(vfs_resolve("/a/b/../b/f", root, &i) == 0, ".. normalize");
        vfs_inode_put(i); i = 0;
        CHECK(vfs_resolve("/../../..", root, &i) == 0 && i == &r->inode, "kok ustu kok kalir");
        if (i) vfs_inode_put(i); i = 0;
        CHECK(vfs_resolve("goreli", root, &i) != 0, "goreli yol reddedildi");
    }

    /* 5. izinler */
    {
        struct vfs_file* f;
        /* /a/b/f'yi 0600 yap */
        struct tnode* fn = 0;
        for (int k = 0; k < tpool[0].nchild; k++) {
            struct tnode* a = tpool[0].child[k];
            if (!strcmp(a->name, "a"))
                for (int j = 0; j < a->nchild; j++)
                    if (!strcmp(a->child[j]->name, "b"))
                        for (int q = 0; q < a->child[j]->nchild; q++)
                            if (!strcmp(a->child[j]->child[q]->name, "f")) fn = a->child[j]->child[q];
        }
        CHECK(fn != 0, "test: f dugumu bulundu");
        if (fn) { fn->mode = VFS_S_IFREG | 0600; fn->inode.mode = fn->mode; }
        CHECK(vfs_open("/a/b/f", VFS_O_RDONLY, user, &f) != 0, "uid1000 0600 okuyamaz");
        CHECK(vfs_open("/a/b/f", VFS_O_RDONLY, root, &f) == 0, "root muaf");
        if (f) vfs_close(f);
    }

    /* 6. O_CREAT / O_TRUNC / O_APPEND */
    {
        struct vfs_file* f;
        CHECK(vfs_open("/yok2", VFS_O_RDONLY, root, &f) != 0, "yok + O_CREAT yok -> hata");
        CHECK(vfs_open("/yok2", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "O_CREAT ile olustu");
        vfs_write(f, "12345", 5);
        vfs_close(f);
        CHECK(vfs_open("/yok2", VFS_O_RDWR | VFS_O_TRUNC, root, &f) == 0, "O_TRUNC ac");
        vfs_close(f);
        {
            struct vfs_inode* i;
            vfs_resolve("/yok2", root, &i);
            CHECK(i->size == 0, "O_TRUNC boyutu sifirladi");
            vfs_inode_put(i);
        }
        CHECK(vfs_open("/yok2", VFS_O_RDWR | VFS_O_APPEND, root, &f) == 0, "O_APPEND ac");
        vfs_write(f, "abc", 3);
        vfs_close(f);
        CHECK(vfs_open("/yok2", VFS_O_RDWR | VFS_O_APPEND, root, &f) == 0, "O_APPEND tekrar ac");
        vfs_write(f, "de", 2);
        vfs_close(f);
        {
            char buf[16];
            CHECK(slurp("/yok2", buf, sizeof(buf), root) == 5 && !memcmp(buf, "abcde", 5),
                  "O_APPEND sona ekledi");
        }
    }

    /* 7. unlink */
    CHECK(vfs_unlink("/a/b/f", root) == 0, "unlink /a/b/f");
    {
        struct vfs_inode* i = 0;
        CHECK(vfs_resolve("/a/b/f", root, &i) != 0, "unlink sonrasi yok");
    }

    /* 8. iç içe mount */
    {
        struct tnode* r2 = tnew("/", VFS_S_IFDIR | 0755, 0);
        struct vfs_sb sb2;
        sb2.root = &r2->inode;
        sb2.sops = 0;
        sb2.private = 0;
        r2->inode.ops = &tops;
        CHECK(vfs_mount("/mnt", &sb2) == 0, "ic ice mount /mnt");
        struct vfs_file* f;
        CHECK(vfs_open("/mnt/x", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "ikinci FS'te dosya");
        vfs_write(f, "M", 1);
        vfs_close(f);
        {
            struct vfs_inode* i = 0;
            CHECK(vfs_resolve("/mnt/x", root, &i) == 0, "en uzun onek: /mnt ikinci FS");
            vfs_inode_put(i); i = 0;
            CHECK(vfs_umount("/mnt") == 0, "umount /mnt");
            CHECK(vfs_resolve("/mnt/x", root, &i) != 0, "umount sonrasi ikinci FS yok");
        }
    }

    /* 8b. mount namespace (per-task mount tablolari) */
    {
        struct tnode* r3 = tnew("/", VFS_S_IFDIR | 0755, 0);
        struct vfs_sb sb3;
        sb3.root = &r3->inode;
        sb3.sops = 0;
        sb3.private = 0;
        r3->inode.ops = &tops;
        CHECK(vfs_ns_current() == 0, "varsayilan namespace 0");
        CHECK(vfs_mount("/nsmnt", &sb3) == 0, "ns0: /nsmnt mount");
        struct vfs_inode* i = 0;
        CHECK(vfs_resolve("/nsmnt", root, &i) == 0, "ns0: /nsmnt gorunur");
        if (i) vfs_inode_put(i);
        int ns1 = vfs_ns_clone(0);
        CHECK(ns1 > 0, "vfs_ns_clone -> yeni ns");
        CHECK(vfs_ns_switch(ns1) == 0, "ns1'e gecis");
        CHECK(vfs_umount("/nsmnt") == 0, "ns1: /nsmnt umount");
        i = 0;
        CHECK(vfs_resolve("/nsmnt", root, &i) != 0, "ns1: /nsmnt artik yok");
        CHECK(vfs_ns_switch(0) == 0, "ns0'a donus");
        i = 0;
        CHECK(vfs_resolve("/nsmnt", root, &i) == 0, "ns0: /nsmnt hala var");
        if (i) vfs_inode_put(i);
        CHECK(vfs_ns_switch(ns1) == 0, "ns1 tekrar");
        struct tnode* r4 = tnew("/", VFS_S_IFDIR | 0755, 0);
        struct vfs_sb sb4;
        sb4.root = &r4->inode; sb4.sops = 0; sb4.private = 0;
        r4->inode.ops = &tops;
        CHECK(vfs_mount("/ns_only", &sb4) == 0, "ns1: /ns_only mount");
        CHECK(vfs_ns_switch(0) == 0, "ns0");
        i = 0;
        CHECK(vfs_resolve("/ns_only", root, &i) != 0, "ns0: ns1 mount'u gorunmez");
        CHECK(vfs_ns_switch(99) != 0, "gecersiz ns reddedildi");
        CHECK(vfs_ns_switch(ns1) == 0 && vfs_umount("/ns_only") == 0, "ns1 temizlik");
        CHECK(vfs_ns_switch(0) == 0 && vfs_umount("/nsmnt") == 0, "ns0 temizlik");
    }

    /* 9. sınırlar */
    {
        char longpath[VFS_PATH_MAX + 64];
        longpath[0] = '/';
        memset(longpath + 1, 'q', sizeof(longpath) - 2);
        longpath[sizeof(longpath) - 1] = 0;
        struct vfs_inode* i = 0;
        CHECK(vfs_resolve(longpath, root, &i) != 0, "PATH_MAX asan yol reddedildi");
        /* 300 baytlık tek bileşen */
        char big[320];
        big[0] = '/';
        memset(big + 1, 'w', 300);
        big[301] = 0;
        CHECK(vfs_resolve(big, root, &i) != 0, "NAME_MAX asan bilesen reddedildi");
    }

    /* 10. dizin unlink reddi + yeni dosya silme */
    {
        struct vfs_file* f;
        CHECK(vfs_open("/a/b/g", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "yeni dosya g");
        vfs_close(f);
        CHECK(vfs_unlink("/a/b", root) != 0, "dizin unlink reddedildi");
        CHECK(vfs_unlink("/a/b/g", root) == 0, "dosya g silindi");
    }

    /* 11. ACL: POSIX tarzi ayrik erisim listesi + vfs_can entegrasyonu */
    {
        struct vfs_file* f = 0;
        CHECK(vfs_open("/a/b/acl", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0,
              "ACL dosya olustu");
        if (f) { vfs_write(f, "acl", 3); vfs_close(f); }
        struct vfs_inode* ai = 0;
        CHECK(vfs_resolve("/a/b/acl", root, &ai) == 0 && ai != 0, "ACL inode resolve");
        if (ai) {
            ai->mode = VFS_S_IFREG | 0600;
            ai->uid = 0; ai->gid = 0;
            struct vfs_acl_entry ents[6] = {
                {VFS_ACL_USER_OBJ, 0, VFS_R | VFS_W},
                {VFS_ACL_USER, 1000, VFS_R},
                {VFS_ACL_GROUP_OBJ, 0, VFS_W},
                {VFS_ACL_GROUP, 2000, VFS_W},
                {VFS_ACL_MASK, 0, VFS_R | VFS_W},
                {VFS_ACL_OTHER, 0, 0},
            };
            struct vfs_cred u1000 = {1000, 1000};
            struct vfs_cred u2000 = {2000, 2000};
            struct vfs_cred u3000 = {3000, 3000};
            CHECK(vfs_acl_set(ai, ents, 6) == 0, "ACL set 6 giris");
            CHECK(ai->acl_count == 6, "ACL count 6");
            CHECK(vfs_can(ai, u1000, VFS_R) == 0, "ACL named user R serbest");
            CHECK(vfs_can(ai, u1000, VFS_W) != 0, "ACL named user W red");
            CHECK(vfs_can(ai, u1000, VFS_X) != 0, "ACL named user X red");
            CHECK(vfs_can(ai, u2000, VFS_W) == 0, "ACL named group W serbest");
            CHECK(vfs_can(ai, u2000, VFS_R) != 0, "ACL named group R red");
            CHECK(vfs_can(ai, u3000, VFS_R) != 0, "ACL other R red");
            CHECK(vfs_can(ai, root, VFS_R | VFS_W | VFS_X) == 0, "ACL root muaf");
            /* MASK yalniz W iken named user R artik reddedilmeli */
            ents[4].perm = VFS_W;
            CHECK(vfs_acl_set(ai, ents, 6) == 0, "ACL mask guncelle");
            CHECK(vfs_can(ai, u1000, VFS_R) != 0, "ACL MASK named user R red");
            CHECK(vfs_can(ai, u2000, VFS_W) == 0, "ACL MASK named group W serbest");
            ents[4].perm = VFS_R | VFS_W;
            CHECK(vfs_acl_set(ai, ents, 6) == 0, "ACL mask geri");
            /* owner USER_OBJ MASK'ten bagimsiz: uid=1000 owner iken RW serbest */
            ai->uid = 1000;
            CHECK(vfs_can(ai, u1000, VFS_R | VFS_W) == 0, "ACL USER_OBJ owner RW");
            ai->uid = 0;
            /* hatali ACL'ler */
            struct vfs_acl_entry bad[6] = {0};
            bad[0] = ents[0]; bad[1] = ents[1]; bad[2] = ents[2]; bad[3] = ents[5];
            CHECK(vfs_acl_set(ai, bad, 4) != 0, "ACL named+MASK eksik red");
            bad[0] = ents[0]; bad[1] = ents[1]; bad[2] = ents[2];
            bad[3] = ents[3]; bad[4] = ents[4];
            CHECK(vfs_acl_set(ai, bad, 5) != 0, "ACL OTHER eksik red");
            bad[0] = ents[0]; bad[1] = ents[0]; bad[2] = ents[2]; bad[3] = ents[5];
            CHECK(vfs_acl_set(ai, bad, 4) != 0, "ACL duplicate USER_OBJ red");
            bad[0] = ents[0]; bad[1] = ents[1]; bad[2] = ents[2]; bad[3] = ents[5];
            bad[3].tag = 0x40;
            CHECK(vfs_acl_set(ai, bad, 4) != 0, "ACL bilinmeyen tag red");
            bad[0] = ents[0]; bad[0].perm = 0x10;
            bad[1] = ents[1]; bad[2] = ents[2]; bad[3] = ents[5];
            CHECK(vfs_acl_set(ai, bad, 4) != 0, "ACL gecersiz perm bit red");
            bad[0] = ents[0]; bad[1] = ents[1]; bad[2] = ents[2]; bad[3] = ents[5];
            CHECK(vfs_acl_set(ai, bad, VFS_ACL_MAX + 1) != 0, "ACL max asimi red");
            /* get */
            struct vfs_acl_entry got[VFS_ACL_MAX];
            CHECK(vfs_acl_get(ai, got, VFS_ACL_MAX) == 6 &&
                  got[1].tag == VFS_ACL_USER && got[1].id == 1000 &&
                  got[1].perm == VFS_R, "ACL get dogru");
            CHECK(vfs_acl_get(ai, got, 5) == -1, "ACL get kucuk tampon red");
            CHECK(vfs_acl_get(ai, 0, 0) == 6, "ACL get count");
            /* vfs_open uzerinden gercek izin kapisi */
            struct vfs_file* af = 0;
            CHECK(vfs_open("/a/b/acl", VFS_O_RDONLY, u1000, &af) == 0,
                  "ACL open u1000 R");
            if (af) { vfs_close(af); af = 0; }
            CHECK(vfs_open("/a/b/acl", VFS_O_RDWR, u1000, &af) != 0,
                  "ACL open u1000 RW red");
            CHECK(vfs_open("/a/b/acl", VFS_O_WRONLY, u2000, &af) == 0,
                  "ACL open u2000 W");
            if (af) vfs_close(af);
            CHECK(vfs_open("/a/b/acl", VFS_O_RDONLY, u3000, &af) != 0,
                  "ACL open u3000 R red");
            /* temizle -> mode bitleri geri devreye girer */
            CHECK(vfs_acl_clear(ai) == 0 && ai->acl_count == 0, "ACL clear");
            CHECK(vfs_can(ai, u1000, VFS_R) != 0, "ACL clear mode 0600 red");
            ai->mode = VFS_S_IFREG | 0644;
            CHECK(vfs_can(ai, u1000, VFS_R) == 0, "ACL clear mode 0644 serbest");
            vfs_inode_put(ai);
        }
    }

    /* 1.4c: xattr + ACL xattr formati + default ACL kalitimi */
    {
        uint8_t v[VFS_XATTR_VALUE_MAX];
        uint8_t denc[VFS_XATTR_VALUE_MAX];
        struct vfs_file* f = 0;
        CHECK(vfs_open("/a/b/xf", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "xattr dosya olustu");
        if (f) vfs_close(f);
        struct vfs_inode* xi = 0;
        CHECK(vfs_resolve("/a/b/xf", root, &xi) == 0 && xi != 0, "xattr inode");
        if (xi) {
            CHECK(vfs_xattr_set(xi, "user.test", "deger", 5) == 0, "xattr user.test set");
            uint32_t vl = sizeof(v);
            CHECK(vfs_xattr_get(xi, "user.test", v, &vl) == 0 && vl == 5 &&
                  memcmp(v, "deger", 5) == 0, "xattr user.test get");
            CHECK(vfs_xattr_get(xi, "user.test", 0, &vl) == 0 && vl == 5, "xattr get len");
            vl = 2;
            CHECK(vfs_xattr_get(xi, "user.test", v, &vl) != 0, "xattr kucuk tampon red");
            char lb[128]; int ln = vfs_xattr_list(xi, lb, sizeof(lb));
            CHECK(ln >= 10 && strstr(lb, "user.test") != 0, "xattr list");
            CHECK(vfs_xattr_set(xi, "bads", "x", 1) != 0, "xattr gecersiz isim red");
            CHECK(vfs_xattr_set(xi, "user.big", v, VFS_XATTR_VALUE_MAX + 1) != 0, "xattr asiri deger red");
            CHECK(vfs_xattr_remove(xi, "user.test") == 0, "xattr remove");
            vl = sizeof(v);
            CHECK(vfs_xattr_get(xi, "user.test", v, &vl) != 0, "xattr remove sonrasi yok");

            struct vfs_acl_entry ax[5] = {
                {VFS_ACL_USER_OBJ, 0, VFS_R | VFS_W},
                {VFS_ACL_USER, 1000, VFS_R},
                {VFS_ACL_GROUP_OBJ, 0, 0},
                {VFS_ACL_MASK, 0, VFS_R},
                {VFS_ACL_OTHER, 0, 0},
            };
            uint8_t enc[VFS_XATTR_VALUE_MAX];
            int el = test_acl_encode(ax, 5, enc);
            CHECK(vfs_xattr_set(xi, VFS_XATTR_ACL_ACCESS, enc, (uint32_t)el) == 0,
                  "ACL access xattr set");
            struct vfs_cred u1000 = {1000, 1000};
            CHECK(xi->acl_count == 5 && vfs_can(xi, u1000, VFS_R) == 0 &&
                  vfs_can(xi, u1000, VFS_W) != 0, "ACL access xattr izin");
            vl = sizeof(v);
            CHECK(vfs_xattr_get(xi, VFS_XATTR_ACL_ACCESS, v, &vl) == 0 &&
                  vl == (uint32_t)el && memcmp(v, enc, vl) == 0, "ACL access xattr get round-trip");
            CHECK(vfs_xattr_remove(xi, VFS_XATTR_ACL_ACCESS) == 0 && xi->acl_count == 0,
                  "ACL access xattr remove");
            vfs_inode_put(xi);
        }
        struct vfs_inode* di = 0;
        CHECK(vfs_resolve("/a/b", root, &di) == 0 && di != 0, "default ACL dizin inode");
        if (di) {
            struct vfs_acl_entry def[5] = {
                {VFS_ACL_USER_OBJ, 0, VFS_R | VFS_W | VFS_X},
                {VFS_ACL_USER, 1000, VFS_R},
                {VFS_ACL_GROUP_OBJ, 0, 0},
                {VFS_ACL_MASK, 0, VFS_R | VFS_W | VFS_X},
                {VFS_ACL_OTHER, 0, VFS_R},
            };
            int dl = test_acl_encode(def, 5, denc);
            CHECK(vfs_xattr_set(di, VFS_XATTR_ACL_DEFAULT, denc, (uint32_t)dl) == 0,
                  "ACL default xattr set");
            CHECK(di->acl_default_count == 5, "ACL default count 5");
            struct vfs_acl_entry dgot[VFS_ACL_MAX];
            CHECK(vfs_default_acl_get(di, dgot, VFS_ACL_MAX) == 5 &&
                  dgot[1].tag == VFS_ACL_USER && dgot[1].id == 1000, "ACL default get");
            uint32_t gv = sizeof(v);
            CHECK(vfs_xattr_get(di, VFS_XATTR_ACL_DEFAULT, 0, &gv) == 0 &&
                  gv == (uint32_t)dl, "ACL default xattr get len");
            vfs_inode_put(di);
        }
        CHECK(vfs_open("/a/b/inh", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "kalitim dosyasi olustu");
        if (f) vfs_close(f);
        struct vfs_inode* fi = 0;
        CHECK(vfs_resolve("/a/b/inh", root, &fi) == 0 && fi != 0, "kalitim dosya inode");
        if (fi) {
            struct vfs_cred u1000 = {1000, 1000};
            CHECK(fi->acl_count == 5, "dosya default ACL kalitti");
            CHECK(vfs_can(fi, u1000, VFS_R) == 0 && vfs_can(fi, u1000, VFS_W) != 0,
                  "kalitim maskesi mode 0644 ile sinirlandi");
            CHECK(vfs_can(fi, (struct vfs_cred){3000, 3000}, VFS_R) == 0,
                  "kalitim OTHER R mode 0644");
            vfs_inode_put(fi);
        }
        CHECK(vfs_mkdir("/a/b/inhdir", 0755, root) == 0, "kalitim dizini olustu");
        struct vfs_inode* hd = 0;
        CHECK(vfs_resolve("/a/b/inhdir", root, &hd) == 0 && hd != 0, "kalitim dizin inode");
        if (hd) {
            CHECK(hd->acl_count == 5 && hd->acl_default_count == 5,
                  "dizin hem access hem default ACL kalitti");
            struct vfs_acl_entry dg[VFS_ACL_MAX];
            CHECK(vfs_default_acl_get(hd, dg, VFS_ACL_MAX) == 5 &&
                  dg[3].perm == (VFS_R | VFS_W | VFS_X) && dg[4].perm == VFS_R,
                  "dizin default ACL korundu");
            vfs_inode_put(hd);
        }
        /* hatali ACL xattr formati */
        if (vfs_resolve("/a/b", root, &di) == 0 && di) {
            uint8_t bad[4] = {1,0,0,0};
            CHECK(vfs_xattr_set(di, VFS_XATTR_ACL_DEFAULT, bad, 4) != 0,
                  "ACL default xattr gecersiz versiyon red");
            CHECK(vfs_xattr_set(di, VFS_XATTR_ACL_DEFAULT, denc, 4) != 0,
                  "ACL default xattr eksik govde red");
            CHECK(vfs_default_acl_clear(di) == 0 && di->acl_default_count == 0,
                  "ACL default clear");
            vfs_inode_put(di);
        }
    }

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
