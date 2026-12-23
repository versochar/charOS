#ifndef CHAROS_SECURITY_LSM_H
#define CHAROS_SECURITY_LSM_H

/* 3D: Minimal LSM (Linux Security Module) çatısı + genişletilmiş politikа.
 * - Kayıtlı hook modülleri (en fazla LSM_MAX_HOOKS) sırayla çağrılır.
 * - Yol kuralları: önek + işlem maskesi (LSM_OP_*) + izin/ret; en uzun
 *   önek kazanır, eşitlikte ret kazanır. Varsayılan izin (veya default_deny).
 * - Yol kuralı denetimi open/exec/create/delete/mount/chmod yollarında
 *   syscall katmanından çağrılır; ret sayacı (audit) tutulur.
 * Saf mantık; host testi vardır. */

#include <stdint.h>

#define LSM_MAX_HOOKS 4
#define LSM_MAX_RULES 16
#define LSM_PREFIX_LEN 64
#define LSM_LABEL_LEN 32
#define LSM_MAX_TRANSITIONS 16
#define LSM_MAX_MLS_LABELS 16
#define LSM_MLS_MAX_LEVEL 15
#define LSM_MLS_MAX_CATS 0xFFFFu
#define LSM_MAX_TE_RULES 16
#define LSM_MAX_PATH_TYPES 16
#define LSM_MAX_PROFILES 8
#define LSM_MLS_PACK_LO(ll, hl, lc) (((ll) & 0xFu) | (((hl) & 0xFu) << 4) | (((lc) & 0xFFFFu) << 8))
#define LSM_MLS_PACK_HI(hc) ((hc) & 0xFFFFu)
#define LSM_MLS_LL(lo) ((lo) & 0xFu)
#define LSM_MLS_HL(lo) (((lo) >> 4) & 0xFu)
#define LSM_MLS_LC(lo) (((lo) >> 8) & 0xFFFFu)

/* İşlem bitleri */
#define LSM_OP_READ   0x01u
#define LSM_OP_WRITE  0x02u
#define LSM_OP_EXEC   0x04u
#define LSM_OP_CREATE 0x08u
#define LSM_OP_DELETE 0x10u
#define LSM_OP_MOUNT  0x20u
#define LSM_OP_ALL    0x3Fu

struct lsm_hooks {
    const char* name;
    int (*file_open)(const char* path, int flags);
    int (*task_kill)(int target_uid, int sig);
    int (*syscall)(int nr);
    /* 3D-genişletme: yol işlemi hook'u (0 izin / negatif ret) */
    int (*path_op)(int op, const char* path);
};

void lsm_init(void);
int  lsm_register(const struct lsm_hooks* h); /* 0 ok / -1 dolu veya geçersiz */
void lsm_clear_hooks(void);
int  lsm_deny_prefix(const char* prefix);     /* 0 ok / -1 (tüm işlemler) */
void lsm_clear_prefixes(void);
int  lsm_hook_count(void);

/* Genişletilmiş politika */
int  lsm_add_rule(const char* prefix, uint32_t ops, int allow); /* 0/-1 */
/* 3D++: görev-domeni (etiket) kuralları — label boşsa genel kural */
int  lsm_add_task_rule(const char* label, const char* prefix, uint32_t ops, int allow);
void lsm_set_domain(const char* label); /* "rol:tip" veya düz etiket */
const char* lsm_get_domain(void);
void lsm_clear_rules(void);
void lsm_set_default_deny(int on);
int  lsm_check_path(const char* path, uint32_t ops); /* 0 izin / -1 ret */
int  lsm_audit_denies(void);

/* 3D++++: baglam gecis tablosu (type/role transition) */
int  lsm_add_transition(const char* from_ctx, const char* path_prefix,
                        uint32_t ops, const char* to_ctx);
int  lsm_transition(const char* path, uint32_t op); /* 1 uygulandi, 0 yok, -1 hata */
int  lsm_transition_count(void);
const char* lsm_last_transition(void);
void lsm_clear_transitions(void);

/* 3D++++: MLS / multi-level gizlilik (seviye + kategori maskesi) */
int  lsm_set_path_mls(const char* prefix, uint32_t level, uint32_t cats);
void lsm_set_mls(uint32_t level, uint32_t cats);
void lsm_get_mls(uint32_t* level, uint32_t* cats);
int  lsm_mls_check(const char* path, uint32_t ops); /* 0 izin / -1 ret */
/* 3D+++++: MLS range (low..high + kategori araliklari) */
int  lsm_set_path_mls_range(const char* prefix, uint32_t lo, uint32_t hi);
void lsm_set_mls_range(uint32_t lo, uint32_t hi);
void lsm_get_mls_range(uint32_t* lo, uint32_t* hi);
uint32_t lsm_mls_complain_allows(void);
/* SELinux benzeri tip zorlama (TE) + yol tip etiketleri */
int  lsm_add_te_rule(const char* subj_type, const char* obj_type, uint32_t ops, int allow);
int  lsm_set_path_type(const char* prefix, const char* type);
void lsm_clear_te(void);
void lsm_clear_path_types(void);
/* AppArmor benzeri profil modu: 0=enforce, 1=complain */
int  lsm_set_profile_mode(const char* label, int complain);
int  lsm_profile_complain(const char* label);
void lsm_clear_profiles(void);
uint32_t lsm_complain_allows(void);
uint32_t lsm_mls_denies(void);
void lsm_mls_reset(void);

int  lsm_file_open(const char* path, int flags);
int  lsm_task_kill(int target_uid, int sig);
int  lsm_syscall(int nr);

/* Çekirdek boot selftesti: 1 = PASS */
int  lsm_selftest(void);

#endif
