/* Faz 3.2: dinamik ELF64 çekirdeği — host-test edilebilir yardımcılar.
 * yükleyici (ldso64) ve host testi aynı kodu kullanır; syscall içermez. */
#ifndef CHAROS_USER_DYN64_H
#define CHAROS_USER_DYN64_H

#ifndef CHAROS64_USER_H
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t i64;
#endif

#define DYN64_ET_EXEC 2u
#define DYN64_ET_DYN  3u

#define DYN64_PT_LOAD 1u
#define DYN64_PT_DYNAMIC 2u
#define DYN64_PT_INTERP 3u
#define DYN64_PT_TLS 7u
#define DYN64_PT_GNU_RELRO 0x6474e552u

#define DYN64_PF_X 1u
#define DYN64_PF_W 2u
#define DYN64_PF_R 4u

#define DYN64_DT_NULL 0
#define DYN64_DT_NEEDED 1
#define DYN64_DT_PLTRELSZ 2
#define DYN64_DT_PLTGOT 3
#define DYN64_DT_HASH 4
#define DYN64_DT_STRTAB 5
#define DYN64_DT_SYMTAB 6
#define DYN64_DT_RELA 7
#define DYN64_DT_RELASZ 8
#define DYN64_DT_RELAENT 9
#define DYN64_DT_STRSZ 10
#define DYN64_DT_SYMENT 11
#define DYN64_DT_INIT 12
#define DYN64_DT_BIND_NOW 24
#define DYN64_DT_SONAME 14
#define DYN64_DT_RPATH 15
#define DYN64_DT_REL 17
#define DYN64_DT_RELSZ 18
#define DYN64_DT_RELENT 19
#define DYN64_DT_JMPREL 23
#define DYN64_DT_INIT_ARRAY 25
#define DYN64_DT_INIT_ARRAYSZ 27
#define DYN64_DT_RUNPATH 29
#define DYN64_DT_FLAGS 30
#define DYN64_DT_GNU_HASH 0x6ffffef5LL
#define DYN64_DT_FLAGS_1 0x6ffffffbLL
#define DYN64_DT_VERSYM 0x6ffffff0LL
#define DYN64_DT_VERDEF 0x6ffffffcLL
#define DYN64_DT_VERDEFNUM 0x6ffffffdLL
#define DYN64_DT_VERNEED 0x6ffffffeLL
#define DYN64_DT_VERNEEDNUM 0x6fffffffLL

#define DYN64_R_NONE 0u
#define DYN64_R_64 1u
#define DYN64_R_PC32 2u
#define DYN64_R_COPY 5u
#define DYN64_R_GLOB_DAT 6u
#define DYN64_R_JUMP_SLOT 7u
#define DYN64_R_RELATIVE 8u
#define DYN64_R_DTPMOD64 16u
#define DYN64_R_DTPOFF64 17u
#define DYN64_R_TPOFF64 18u
#define DYN64_R_IRELATIVE 37u

#define DYN64_MAX_LOAD_SPAN (16ULL * 1024 * 1024)

typedef int (*dyn64_resolve_fn)(void *ctx, const char *name, u64 *addr_out);
typedef int (*dyn64_resolve_ver_fn)(void *ctx, const char *name, u32 symidx,
                                    u64 *addr_out);
typedef u64 (*dyn64_ifunc_fn)(void *ctx, u64 resolver_addr);

u16 dyn64_rd16(const u8 *p);
u32 dyn64_rd32(const u8 *p);
u64 dyn64_rd64(const u8 *p);

int dyn64_check_ehdr(const u8 *buf, u64 len, u16 *out_type, u64 *out_entry);
int dyn64_validate_image(const u8 *buf, u64 len, u64 *load_span, u16 *phnum);
int dyn64_get_phdr(const u8 *buf, u64 len, u16 idx, u32 *type, u32 *flags,
                   u64 *off, u64 *vaddr, u64 *filesz, u64 *memsz);

int dyn64_find_dyn(const u8 *dyn, u64 dynsz, i64 tag, u64 *out_val);
int dyn64_copy_str(const char *strtab, u64 strsz, u64 off, char *out, u32 max);
int dyn64_hash_nsym(const u8 *hash, u64 len, u32 *out_nsym);
int dyn64_gnu_hash_nsym(const u8 *hash, u64 len, u32 *out_nsym);
int dyn64_find_symbol(const u8 *symtab, u64 syment, u32 nsym,
                      const u8 *strtab, u64 strsz, const char *name,
                      u64 *out_value, u8 *out_bind, u8 *out_type,
                      u16 *out_shndx);
int dyn64_symbol_name(const u8 *symtab, u64 syment, u32 idx,
                      const u8 *strtab, u64 strsz, char *out, u32 max);
int dyn64_apply_rela_exv(const u8 *rela, u64 relasz, u64 relaent,
                         u64 base, u64 map_size, u32 nsym,
                         const u8 *symtab, u64 syment,
                         const u8 *strtab, u64 strsz,
                         dyn64_resolve_fn resolve,
                         dyn64_resolve_ver_fn resolve_ver,
                         void *ctx, dyn64_ifunc_fn ifunc,
                         u64 *applied_out, u64 *skipped_out);
int dyn64_apply_rela_ex(const u8 *rela, u64 relasz, u64 relaent,
                        u64 base, u64 map_size, u32 nsym,
                        const u8 *symtab, u64 syment,
                        const u8 *strtab, u64 strsz,
                        dyn64_resolve_fn resolve, void *ctx,
                        dyn64_ifunc_fn ifunc,
                        u64 *applied_out, u64 *skipped_out);
int dyn64_apply_rela(const u8 *rela, u64 relasz, u64 relaent,
                     u64 base, u64 map_size, u32 nsym,
                     const u8 *symtab, u64 syment,
                     const u8 *strtab, u64 strsz,
                     dyn64_resolve_fn resolve, void *ctx,
                     u64 *applied_out, u64 *skipped_out);
int dyn64_apply_relv(const u8 *rel, u64 relsz, u64 relent,
                     u64 base, u64 map_size, u32 nsym,
                     const u8 *symtab, u64 syment,
                     const u8 *strtab, u64 strsz,
                     dyn64_resolve_fn resolve,
                     dyn64_resolve_ver_fn resolve_ver,
                     void *ctx, dyn64_ifunc_fn ifunc,
                     u64 *applied_out, u64 *skipped_out);
int dyn64_apply_rel(const u8 *rel, u64 relsz, u64 relent,
                    u64 base, u64 map_size, u32 nsym,
                    const u8 *symtab, u64 syment,
                    const u8 *strtab, u64 strsz,
                    dyn64_resolve_fn resolve, void *ctx,
                    dyn64_ifunc_fn ifunc,
                    u64 *applied_out, u64 *skipped_out);

#endif /* CHAROS_USER_DYN64_H */
