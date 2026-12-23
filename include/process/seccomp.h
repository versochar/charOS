#ifndef CHAROS_PROCESS_SECCOMP_H
#define CHAROS_PROCESS_SECCOMP_H

/* 3F: seccomp-BPF benzeri güvenli syscall program filtresi.
 * Klasik BPF'nin sınırlı, ileri-dallı (jt/jf) alt kümesi; görev başına
 * program geri dönüşsüz (SYS_SECCOMP_ON) etkinleştirilir. Saf mantık:
 * çekirdekte ve host testinde derlenir. */

#include <stdint.h>

#define SECCOMP_MAX_INSNS 64
#define SECCOMP_FILTER_FLAG_TSYNC        1u
#define SECCOMP_FILTER_FLAG_NEW_LISTENER 8u

/* Talimat kodları (klasik BPF uyumlu seçilmiş opcode'lar) */
#define SECCOMP_LD_NR    0x20u  /* A = syscall nr */
#define SECCOMP_LD_ARG0  0x21u  /* A = arg0 (ebx) */
#define SECCOMP_LD_ARG1  0x22u  /* A = arg1 (ecx) */
#define SECCOMP_LD_ARG2  0x23u  /* A = arg2 (edx) */
#define SECCOMP_JMP_EQ   0x30u  /* if (A == k) goto pc+1+jt else pc+1+jf */
#define SECCOMP_JMP_NE   0x31u
#define SECCOMP_JMP_GT   0x32u  /* unsigned > */
#define SECCOMP_JMP_GE   0x33u
#define SECCOMP_JMP_SET  0x34u  /* (A & k) != 0 */
#define SECCOMP_JMP_LT   0x35u  /* A < k (unsigned) */
#define SECCOMP_JMP_LE   0x36u  /* A <= k (unsigned) */
#define SECCOMP_RET      0x06u  /* return action k */
#define SECCOMP_END      0x61u  /* 3F+: program sonu (RET gibi, action=k) */
/* 3F-genişletme: cBPF bellek/indirect/scratch/ALU erişimleri */
#define SECCOMP_LD_ABS   0x50u  /* A = seccomp_data[k] (k 4-katı, sınır içi) */
#define SECCOMP_LDX_IMM  0x51u  /* X = k */
#define SECCOMP_LD_IND   0x52u  /* A = seccomp_data[k + X] (sınır denetimli) */
#define SECCOMP_ST       0x53u  /* M[k] = A (k < 16) */
#define SECCOMP_STX      0x54u  /* M[k] = X */
#define SECCOMP_LD_MEM   0x55u  /* A = M[k] */
#define SECCOMP_LDX_MEM  0x56u  /* X = M[k] */
#define SECCOMP_ALU_AND  0x57u  /* A &= k */
#define SECCOMP_ALU_OR   0x58u  /* A |= k */
#define SECCOMP_ALU_ADD  0x59u  /* A += k */
/* 3F++: genisletilmis cBPF ALU/load opcode'lari */
#define SECCOMP_LD_IMM   0x62u  /* A = k */
#define SECCOMP_ALU_SUB  0x63u  /* A -= k */
#define SECCOMP_ALU_XOR  0x64u  /* A ^= k */
#define SECCOMP_ALU_MUL  0x65u  /* A *= k */
#define SECCOMP_ALU_LSH  0x66u  /* A <<= k (k>=32 -> 0) */
#define SECCOMP_ALU_RSH  0x67u  /* A >>= k (k>=32 -> 0) */
#define SECCOMP_ALU_NEG  0x68u  /* A = -A */
#define SECCOMP_ALU_DIV  0x69u  /* A /= k (k!=0) */
#define SECCOMP_ALU_MOD  0x6Au  /* A %= k (k!=0) */
#define SECCOMP_ALU_ARSH 0x6Bu  /* A = (int32)A >> k (k>=32 -> 31) */
#define SECCOMP_MAX_STEPS 1024
#define SECCOMP_JA       0x05u  /* k isaretli 32-bit goreli ofset (geri/ileri) */
/* 3F+++: stateful BPF map opcode'lari (X=anahtar, k=map id) */
#define SECCOMP_MAP_LOOKUP 0x70u /* A = map[k][X] (yoksa 0) */
#define SECCOMP_MAP_UPDATE 0x71u /* map[k][X] = A */
#define SECCOMP_MAP_DELETE 0x72u /* map[k][X] sil */
#define SECCOMP_MAP_ERASE  0x73u /* map[k] tum anahtarlari temizle */

/* 3F+++: sinirli stateful seccomp map deposu (host + cekirdek) */
#define SECCOMP_MAX_MAPS 8
#define SECCOMP_MAP_MAX_ENTRIES 16
#define SECCOMP_MAP_ARRAY 0u  /* anahtar 0..max_entries-1 */
#define SECCOMP_MAP_HASH  1u  /* serbest u32 anahtar, en fazla max_entries */

#define SECCOMP_SCRATCH_WORDS 16
#define SECCOMP_AUDIT_ARCH_I386 0x40000003u

/* seccomp_data: klasik seccomp ABI düzeni (36 bayt, 9 x 32-bit kelime). */
struct seccomp_data {
    uint32_t arch;                 /* offset 0  */
    uint32_t nr;                   /* offset 4  */
    uint32_t instruction_pointer;  /* offset 8  */
    uint32_t args[6];              /* offset 12..32 */
};

/* Eylemler */
#define SECCOMP_ACT_ALLOW 0u
#define SECCOMP_ACT_DENY  1u   /* syscall -1 döner */
#define SECCOMP_ACT_KILL  2u   /* görev öldürülür */
#define SECCOMP_ACT_NOTIFY 3u  /* 3F++++: kullanici bildirimi (event kaydi, -ENOSYS) */
#define SECCOMP_ACT_TRACE  4u  /* 3F++++: trace event kaydi (-ENOSYS) */
#define SECCOMP_MAX_EVENTS 16
/* 3F+++++: bloklayan supervisor (user-notify/ptrace) */
#define SECCOMP_SUPER_MAX 16
#define SECCOMP_SUPER_ALLOW 0   /* syscall normal calissin */
#define SECCOMP_SUPER_ERRNO 1   /* -(int32)value dondur */
#define SECCOMP_SUPER_RETVAL 2  /* value ham dondur */
#define SECCOMP_EVENT_SINGLESTEP 0xFFFFFFFEu /* 3F+++++: ptrace #DB olayi (kind=trace) */
#define SECCOMP_EVENT_DRBREAK    0xFFFFFFFDu /* 3F+++++: DR0-3 donanim kesme noktasi */
/* 3F++++++: PTRACE_PEEKUSER/POKEUSER kullanici alani (32-bit, 4B kelimeler).
 * Ofset 0..31 DR0..DR7, 32 EFLAGS, 36 EAX, 40 EBX, 44 ECX, 48 EDX,
 * 52 ESI, 56 EDI, 60 EBP, 64 ESP (useresp), 68 EIP. Gecerli alan 72 bayt;
 * hizasiz/sinir disi ofset -1 doner. DR4/DR5 yalniz saklama (donanima yuklenmez). */
#define SECCOMP_USER_DR0     0u
#define SECCOMP_USER_DR1     4u
#define SECCOMP_USER_DR2     8u
#define SECCOMP_USER_DR3     12u
#define SECCOMP_USER_DR4     16u
#define SECCOMP_USER_DR5     20u
#define SECCOMP_USER_DR6     24u
#define SECCOMP_USER_DR7     28u
#define SECCOMP_USER_EFLAGS  32u
#define SECCOMP_USER_EAX     36u
#define SECCOMP_USER_EBX     40u
#define SECCOMP_USER_ECX     44u
#define SECCOMP_USER_EDX     48u
#define SECCOMP_USER_ESI     52u
#define SECCOMP_USER_EDI     56u
#define SECCOMP_USER_EBP     60u
#define SECCOMP_USER_ESP     64u
#define SECCOMP_USER_EIP     68u
#define SECCOMP_USER_SIZE    72u

/* 3F++++++: ofset dogrulama / DR7 yardimcilari (cekirdek + host test) */
static inline int seccomp_ptrace_user_off_valid(uint32_t off) {
    if ((off & 3u) != 0) return 0;
    if (off <= SECCOMP_USER_EIP) return 1;
    return 0;
}
static inline int seccomp_dr7_valid(uint32_t dr7) {
    /* Bit 10 ve bit 8 (LE) rezerve: temiz olmali. RW/LEN alanlari serbest. */
    if (dr7 & (1u << 10)) return 0;
    if (dr7 & (1u << 8)) return 0;
    return 1;
}
static inline int seccomp_dr7_active(uint32_t dr7) {
    return (dr7 & 0xFFu) != 0; /* L0..L3 / G0..G3 etkin mi */
}
static inline int seccomp_user_dr_index(uint32_t off, uint32_t* out_idx) {
    if (off >= 32u || (off & 3u) != 0 || !out_idx) return 0;
    *out_idx = off >> 2;
    return 1;
}

struct seccomp_super_event {
    uint32_t id;
    uint32_t kind;      /* 0=notify, 1=trace */
    uint32_t nr;
    uint32_t args[3];
    uint32_t pid;
};
struct seccomp_event {
    uint32_t kind;      /* 0 = notify, 1 = trace */
    uint32_t nr;
    uint32_t args[3];
    uint32_t pid;
};

struct seccomp_insn {
    uint16_t code;
    uint8_t jt;
    uint8_t jf;
    uint32_t k;
};

/* Program doğrulama: 0 geçerli / -1 hatalı (boş, >64, bilinmeyen opcode,
 * sınır dışı dal, son talimat RET değil). */
int seccomp_validate(const struct seccomp_insn* prog, int len);

/* Programı çalıştır: 0 ok (out_action), -1 hatalı/aksiyon yok. */
int seccomp_run(const struct seccomp_insn* prog, int len,
                uint32_t nr, const uint32_t args[3], int* out_action);
/* 3F-genişletme: seccomp_data üzerinde tam yorumlayıcı (LD_ABS/LD_IND/
 * scratch/ALU destekli). Syscall handler bunu kullanır. */
int seccomp_run_data(const struct seccomp_insn* prog, int len,
                     const struct seccomp_data* data, int* out_action);

/* 3F+++: stateful map yonetimi */
void seccomp_maps_reset(void);
int  seccomp_map_create(uint32_t kind, uint32_t max_entries); /* id >=0 / -1 */
int  seccomp_map_update(int id, uint32_t key, uint32_t value); /* 0 / -1 */
int  seccomp_map_lookup(int id, uint32_t key, uint32_t* out); /* 0 bulundu, 1 yok, -1 hatali */
int  seccomp_map_delete(int id, uint32_t key); /* 0 / -1 */
int  seccomp_map_erase(int id); /* 0 / -1 */
int  seccomp_map_count(int id); /* 0..16 / -1 */
int  seccomp_map_kind(int id);  /* 0/1 / -1 */
int  seccomp_map_max_entries(int id); /* 1..16 / -1 */

/* 3F++++: user-notify / trace olay kuyrugu (16 olay, FIFO) */
void seccomp_events_reset(void);
int  seccomp_event_record(uint32_t kind, uint32_t nr, const uint32_t args[3], uint32_t pid);
int  seccomp_event_count(void);
int  seccomp_event_pop(struct seccomp_event* out); /* 1 olay, 0 bos */

/* 3F+++++: bloklayan supervisor olay kuyrugu (16 slot, id'li) */
void seccomp_super_reset(void);
void seccomp_super_set_mode(int on);
int  seccomp_super_mode(void);
/* yeni pending olay kaydet (state=1), id uret; 0 ok / -1 dolu-hatali */
int  seccomp_super_record(uint32_t kind, uint32_t nr, const uint32_t args[3],
                          uint32_t pid, uint32_t* out_id);
/* 3F+++++: per-task listener alani ile kayit (listener=0 global) */
int  seccomp_super_record_for(uint32_t kind, uint32_t nr, const uint32_t args[3],
                              uint32_t pid, uint32_t listener, uint32_t* out_id);
/* en eski pending olayi supervisore teslim et (state=2); 1 olay / 0 yok / -1 */
int  seccomp_super_next(struct seccomp_super_event* out);
/* listener_pid icin: listener==0 (global) veya listener==listener_pid olan olay */
int  seccomp_super_next_for(uint32_t listener_pid, struct seccomp_super_event* out);
uint32_t seccomp_super_listener_of(uint32_t id); /* yoksa 0xFFFFFFFF */
int  seccomp_super_abort(uint32_t id); /* pending/delivered iptal + slot serbest */
/* supervisore teslim edilmis olayi yanitla (state=3); 0 ok / -1 */
int  seccomp_super_reply(uint32_t id, int32_t action, int32_t value);
/* tracee sonucu hazir mi? 1 hazir (action/value), 0 bekliyor, -1 gecersiz */
int  seccomp_super_result(uint32_t id, int32_t* action, int32_t* value);
/* tracee sonucu aldi -> slotu serbest birak; 0 ok / -1 */
int  seccomp_super_consume(uint32_t id);

#endif
