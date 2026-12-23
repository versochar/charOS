/* Faz 4.3: OSTree benzeri icerik deposu + Flatpak paket yardimcilari.
 * Hedefte libc uzerinde calisir; disk VFS segment siniri 15 karakterdir. */
#ifndef CHAROS_USER_FLAT64_H
#define CHAROS_USER_FLAT64_H

#include "user64/charos64.h"

#define FLAT_BUNDLE_MAGIC "FPK64B1\0"
#define FLAT_BUNDLE_HDR   256u
#define FLAT_BUNDLE_ENT   128u
#define FLAT_BUNDLE_MAXF  8u

struct flat_bundle_file {
    char path[64];
    u64 off, size;
    u8 sha[32];
};
struct flat_bundle {
    char id[64];
    char version[16];
    char entry[32];
    char runtime[64];
    u32 nfiles;
    u32 flags;       /* bit0=1: RSA/Ed25519 imzali */
    u32 sig_off;     /* imza oncesi blob uzunlugu */
    u32 sig_len;
    char key_id[17];
    struct flat_bundle_file files[FLAT_BUNDLE_MAXF];
    const u8 *raw;
    const u8 *sig;
    u32 rawlen;
};
#define FLAT_BUNDLE_FLAG_SIGNED 1u

void flat_sha256(const u8 *data, u64 len, u8 out[32]);
void flat_hex_string(const u8 *data, u32 len, char *out);
u32 flat_fnv1a(const u8 *data, u32 len);
void flat_id_key(const char *id, char out[9]);      /* 8 hex + NUL */
void flat_sha_key(const u8 sha[32], char out[13]);  /* 12 hex + NUL */

int flat_read_file(const char *path, u8 *buf, u32 cap, u32 *outlen);
int flat_write_file(const char *path, const u8 *buf, u32 len);
int flat_mkdir_p(const char *path);

/* OSTree benzeri: ref -> {sha256, size}; nesne <repo>/objects/<sha12>. */
int flat_repo_init(const char *repo);
int flat_repo_store(const char *repo, const char *ref, const u8 *data, u32 len,
                    char hex[65]);
int flat_repo_lookup(const char *repo, const char *ref, char hex[65], u32 *size);
int flat_repo_verify(const char *repo, const char *ref, u32 *size);
int flat_repo_checkout(const char *repo, const char *ref, const char *out);
int flat_repo_store_signed(const char *repo, const char *ref, const u8 *data,
                           u32 len, const char *keyid, const u8 *sig, u32 siglen);
int flat_repo_verify_signed(const char *repo, const char *ref, u32 *size);
/* Faz 4.15: gercek OSTree GVariant commit + detached commitmeta. */
struct flat_ostree_commit {
    char ref[64];
    char subject[128];
    char body[128];
    u64 timestamp;
    int has_parent;
    u8 parent[32];
    u8 root[32];
    u8 root_meta[32];
};
int flat_ostree_parse_commit(const u8 *raw, u32 len, struct flat_ostree_commit *out);
int flat_ostree_commitmeta_build(const u8 sig[64], u8 *out, u32 cap);
int flat_ostree_verify_commit(const u8 *commit, u32 clen, const u8 *meta, u32 mlen);
int flat_repo_store_ostree(const char *repo, const char *ref,
                           const u8 *commit, u32 clen,
                           const u8 *meta, u32 mlen, char hex[65]);
int flat_repo_store_ostree_meta(const char *repo, const char *ref,
                                const u8 *meta, u32 mlen);
int flat_repo_load_ostree(const char *repo, const char *ref,
                          u8 *commit, u32 cap, u32 *clen,
                          struct flat_ostree_commit *info);
int flat_repo_verify_ostree(const char *repo, const char *ref, u32 *size);

/* Flatpak .flatpak paketi (cevrimdisi bundle). */
int flat_bundle_write(const char *out, const char *id, const char *version,
                      const char *entry, const char *runtime,
                      const char *path_in, const u8 *data, u32 len);
int flat_bundle_parse(const u8 *raw, u32 len, struct flat_bundle *b);
int flat_bundle_verify_signature(const struct flat_bundle *b);
int flat_trusted_key_lookup(const char *keyid, u8 *mod, u32 *modlen, u32 *exp);
int flat_trusted_ed25519_lookup(const char *keyid, u8 pub[32]);
int flat_key_alg(const char *keyid, char *alg, u32 cap);
int flat_meta_get(const char *path, const char *key, char *out, u32 cap);
int flat_meta_write(const char *path, const char *id, const char *ver,
                    const char *entry, const char *runtime, const char *sha);

#endif
