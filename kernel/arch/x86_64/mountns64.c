/* 39C / 58C: mount namespace */
#include "arch/x86_64/longmode.h"

#define MN_MAX 64

struct mn_entry {
    int used;
    char path[128];
    char fs[64];
    u64 root_ino;
};

static struct mn_entry mn_tab[MN_MAX];

static void mstr_copy(char *d, const char *s, int n) {
    int i;
    for (i = 0; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}

static int streql(const char *a, const char *b) {
    int i;
    for (i = 0;; i++) {
        if (a[i] != b[i]) return 0;
        if (!a[i]) return 1;
    }
}

int mountns64_mount(const char *path, const char *fs, u64 root_ino) {
    int i;
    if (!path || !fs) return -1;
    for (i = 0; i < MN_MAX; i++) {
        if (!mn_tab[i].used) {
            mn_tab[i].used = 1;
            mstr_copy(mn_tab[i].path, path, 128);
            mstr_copy(mn_tab[i].fs, fs, 64);
            mn_tab[i].root_ino = root_ino;
            return 0;
        }
    }
    return -2;
}

int mountns64_unmount(const char *path) {
    int i;
    if (!path) return -1;
    for (i = 0; i < MN_MAX; i++) {
        if (mn_tab[i].used && streql(mn_tab[i].path, path)) {
            mn_tab[i].used = 0;
            return 0;
        }
    }
    return -1;
}

static int slen(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

/* path, mnt önekiyle eşleşiyor mu? Tam eşleşme ya da '/' sınırında olmalı
 * (böylece "/mnt/usbX" yanlışlıkla "/mnt/usb" altında sayılmaz). */
static int prefix_match(const char *path, const char *mnt, int mlen) {
    int i;
    for (i = 0; i < mlen; i++)
        if (path[i] != mnt[i]) return 0;
    return path[mlen] == 0 || path[mlen] == '/';
}

int mountns64_resolve(const char *path, char *inner, int max) {
    int i, best = -1, bestlen = 0;
    if (!path || !inner || max <= 0) return -1;
    if (path[0] != '/') return -1; /* göreli yol reddedilir */
    /* en uzun eşleşen mount noktasını bul */
    for (i = 0; i < MN_MAX; i++) {
        int l;
        if (!mn_tab[i].used) continue;
        l = slen(mn_tab[i].path);
        if (l <= bestlen) continue;
        if (prefix_match(path, mn_tab[i].path, l)) { best = i; bestlen = l; }
    }
    if (best < 0) return -1;
    /* kök mount ise tam yolu koru; aksi halde mount sonrası kalanı ver */
    if (bestlen == 1 && mn_tab[best].path[0] == '/') {
        mstr_copy(inner, path, max);
        return 0;
    }
    if (path[bestlen] == 0) {
        mstr_copy(inner, "/", max);
        return 0;
    }
    mstr_copy(inner, path + bestlen, max);
    return 0;
}
