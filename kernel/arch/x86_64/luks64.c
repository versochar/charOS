/* 50G: LUKS - anahtar yuvası doğrulama (stub değil).
 * Gerçek disk şifrelemesi 47B/50G'de; burada sır yuvası + kilit durumu
 * makinesi doğrulanır: sıfır anahtar red, yanlış anahtar açmaz. */
#include "arch/x86_64/longmode.h"
#include <stddef.h>

#define LUKS_SLOTS 8

static int luks_open = 0;
static const char *luks_cipher = NULL;
static u64 luks_keys[LUKS_SLOTS];
static int luks_key_set[LUKS_SLOTS];

int luks64_format(const char *cipher) {
    if (!cipher) return -1;
    luks_cipher = cipher;
    for (int i = 0; i < LUKS_SLOTS; i++) { luks_keys[i] = 0; luks_key_set[i] = 0; }
    luks_open = 0;
    return 0;
}

int luks64_add_key(int slot, u64 hash) {
    if (slot < 0 || slot >= LUKS_SLOTS) return -1;
    if (hash == 0) return -1; /* sıfır anahtar asla kabul edilmez */
    luks_keys[slot] = hash;
    luks_key_set[slot] = 1;
    return 0;
}

int luks64_unlock(int slot, u64 hash) {
    if (slot < 0 || slot >= LUKS_SLOTS) return -1;
    if (!luks_key_set[slot]) return -1;      /* yuvada anahtar yok */
    if (hash == 0 || luks_keys[slot] != hash) return -1; /* yanlış anahtar */
    luks_open = 1;
    return 0;
}

int luks64_lock(void) { luks_open = 0; return 0; }
int luks64_is_open(void) { return luks_open; }
