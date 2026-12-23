/* M1C: 64-bit paylasimli yuzeyler (Wayland wl_shm benzeri minimal karsilik).
 * Yuzeyler cekirdek nesne kimligiyle adreslenir; pixel sayfalari PMM'den
 * ayrilir ve SYS_SHM_MAP ile ilgili gorevin CR3'une eslenir. */
#include "arch/x86_64/longmode.h"

#define SHM64_MAX_OBJS   8
#define SHM64_MAX_W      1920u
#define SHM64_MAX_H      1080u
#define SHM64_MAX_PAGES  2048u /* 1920*1080*4 / 4096 ~= 2025 */

struct shm64_obj {
    int used;
    int destroyed;
    int id;
    u32 w, h, stride, size;
    u32 uid, owner_pid;
    u32 map_count;
    u64 pages[SHM64_MAX_PAGES];
};

static struct shm64_obj shm64_tab[SHM64_MAX_OBJS];
static int shm64_next_id = 1;

static struct shm64_obj *shm64_find(int id) {
    if (id <= 0) return 0;
    for (int i = 0; i < SHM64_MAX_OBJS; i++) {
        if (shm64_tab[i].used && shm64_tab[i].id == id) return &shm64_tab[i];
    }
    return 0;
}

static void shm64_free_obj(struct shm64_obj *o) {
    if (!o) return;
    for (u32 i = 0; i < SHM64_MAX_PAGES; i++) {
        if (o->pages[i]) { pmm64_free_frame(o->pages[i]); o->pages[i] = 0; }
    }
    for (u64 i = 0; i < sizeof(*o); i++) ((u8 *)o)[i] = 0;
}

int shm64_create(u32 w, u32 h, u32 flags, u32 owner_pid, u32 uid) {
    if (flags != 0) return -1;
    if (w == 0 || h == 0 || w > SHM64_MAX_W || h > SHM64_MAX_H) return -1;
    u64 stride64 = (u64)w * 4ULL;
    u64 size64 = stride64 * (u64)h;
    u64 pages = (size64 + 4095ULL) / 4096ULL;
    if (pages == 0 || pages > SHM64_MAX_PAGES) return -1;
    int slot = -1;
    for (int i = 0; i < SHM64_MAX_OBJS; i++) {
        if (!shm64_tab[i].used) { slot = i; break; }
    }
    if (slot < 0) return -1;
    struct shm64_obj *o = &shm64_tab[slot];
    for (u64 i = 0; i < sizeof(*o); i++) ((u8 *)o)[i] = 0;
    for (u64 i = 0; i < pages; i++) {
        u64 p = pmm64_alloc_frame();
        if (!p) {
            for (u64 j = 0; j < i; j++) {
                if (o->pages[j]) pmm64_free_frame(o->pages[j]);
                o->pages[j] = 0;
            }
            for (u64 j = 0; j < sizeof(*o); j++) ((u8 *)o)[j] = 0;
            return -1;
        }
        volatile u8 *fp = (volatile u8 *)p;
        for (u64 j = 0; j < 4096; j++) fp[j] = 0;
        o->pages[i] = p;
    }
    o->used = 1;
    o->destroyed = 0;
    o->id = shm64_next_id++;
    if (shm64_next_id <= 0) shm64_next_id = 1;
    o->w = w; o->h = h;
    o->stride = (u32)stride64;
    o->size = (u32)size64;
    o->uid = uid;
    o->owner_pid = owner_pid;
    o->map_count = 0;
    return o->id;
}

int shm64_info(int id, u32 *w, u32 *h, u32 *stride, u32 *size,
               u32 *map_count, u32 *uid, u32 *owner_pid, int *destroyed) {
    struct shm64_obj *o = shm64_find(id);
    if (!o || o->destroyed) return -1;
    if (w) *w = o->w;
    if (h) *h = o->h;
    if (stride) *stride = o->stride;
    if (size) *size = o->size;
    if (map_count) *map_count = o->map_count;
    if (uid) *uid = o->uid;
    if (owner_pid) *owner_pid = o->owner_pid;
    if (destroyed) *destroyed = o->destroyed;
    return 0;
}

int shm64_add_map(int id, u32 uid) {
    struct shm64_obj *o = shm64_find(id);
    if (!o || o->destroyed) return -1;
    if (uid != 0 && uid != o->uid) return -1;
    o->map_count++;
    return 0;
}

int shm64_release_map(int id) {
    struct shm64_obj *o = shm64_find(id);
    if (!o) return -1;
    if (o->map_count > 0) o->map_count--;
    if (o->destroyed && o->map_count == 0) shm64_free_obj(o);
    return 0;
}

int shm64_destroy(int id, u32 caller_pid, u32 caller_uid) {
    struct shm64_obj *o = shm64_find(id);
    if (!o || o->destroyed) return -1;
    if (caller_uid != 0 &&
        !(caller_uid == o->uid && caller_pid == o->owner_pid)) return -1;
    o->destroyed = 1;
    if (o->map_count == 0) shm64_free_obj(o);
    return 0;
}

u64 shm64_page_count(int id) {
    struct shm64_obj *o = shm64_find(id);
    if (!o) return 0;
    return ((u64)o->size + 4095ULL) / 4096ULL;
}

u64 shm64_page_phys(int id, u64 idx) {
    struct shm64_obj *o = shm64_find(id);
    if (!o || idx >= SHM64_MAX_PAGES) return 0;
    return o->pages[idx];
}

u32 shm64_map_count(int id) {
    struct shm64_obj *o = shm64_find(id);
    if (!o) return 0;
    return o->map_count;
}
