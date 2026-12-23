/* 3F: seccomp-BPF benzeri program filtresi host testi (gerçek seccomp.c). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <process/seccomp.h>
#include <process/task.h>

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) { printf("PASS %s\n", m); pass++; } \
                         else { printf("FAIL %s\n", m); fail++; } } while (0)

static struct seccomp_insn I(uint16_t code, uint8_t jt, uint8_t jf, uint32_t k) {
    struct seccomp_insn i; i.code = code; i.jt = jt; i.jf = jf; i.k = k; return i;
}

int main(void) {
    CHECK(sizeof(struct seccomp_insn) == 8, "insn boyutu 8 bayt");
    struct seccomp_insn deny_pid[4] = {
        I(SECCOMP_LD_NR, 0, 0, 0),
        I(SECCOMP_JMP_EQ, 1, 0, 3),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY)
    };
    CHECK(seccomp_validate(deny_pid, 4) == 0, "gecerli program dogrulandi");
    int act = -1; uint32_t args[3] = {0, 0, 0};
    CHECK(seccomp_run(deny_pid, 4, 3, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "nr=3 (GETPID) -> DENY");
    CHECK(seccomp_run(deny_pid, 4, 5, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "nr=5 -> ALLOW");

    /* Argüman filtresi: arg0 > 100 ise DENY */
    struct seccomp_insn arg_gt[4] = {
        I(SECCOMP_LD_ARG0, 0, 0, 0),
        I(SECCOMP_JMP_GT, 1, 0, 100),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY)
    };
    CHECK(seccomp_validate(arg_gt, 4) == 0, "arg filtresi gecerli");
    args[0] = 200; args[1] = 7; args[2] = 9;
    CHECK(seccomp_run(arg_gt, 4, 16, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "arg0=200 > 100 -> DENY");
    args[0] = 100;
    CHECK(seccomp_run(arg_gt, 4, 16, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "JGT sinir: 100 > 100 degil -> ALLOW");
    args[0] = 101;
    CHECK(seccomp_run(arg_gt, 4, 16, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "101 > 100 -> DENY");

    /* JGE, JNE, JSET, ARG1/ARG2 */
    struct seccomp_insn jge[4] = {
        I(SECCOMP_LD_ARG1, 0, 0, 0),
        I(SECCOMP_JMP_GE, 1, 0, 0x1000),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_KILL)
    };
    CHECK(seccomp_validate(jge, 4) == 0, "JGE/ARG1 programi gecerli");
    args[1] = 0x1000;
    CHECK(seccomp_run(jge, 4, 1, args, &act) == 0 && act == SECCOMP_ACT_KILL,
          "JGE esit -> KILL");
    args[1] = 0xFFF;
    CHECK(seccomp_run(jge, 4, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "JGE kucuk -> ALLOW");

    struct seccomp_insn jset[4] = {
        I(SECCOMP_LD_ARG2, 0, 0, 0),
        I(SECCOMP_JMP_SET, 1, 0, 0x04),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY)
    };
    CHECK(seccomp_validate(jset, 4) == 0, "JSET/ARG2 gecerli");
    args[2] = 0x04;
    CHECK(seccomp_run(jset, 4, 1, args, &act) == 0 && act == SECCOMP_ACT_DENY, "JSET bit set -> DENY");
    args[2] = 0x03;
    CHECK(seccomp_run(jset, 4, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW, "JSET bit yok -> ALLOW");

    struct seccomp_insn jne[4] = {
        I(SECCOMP_LD_NR, 0, 0, 0),
        I(SECCOMP_JMP_NE, 1, 0, 60),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY)
    };
    CHECK(seccomp_run(jne, 4, 60, args, &act) == 0 && act == SECCOMP_ACT_ALLOW, "JNE esit -> ALLOW");
    CHECK(seccomp_run(jne, 4, 61, args, &act) == 0 && act == SECCOMP_ACT_DENY, "JNE farkli -> DENY");

    /* Geçersiz programlar */
    struct seccomp_insn empty[1] = { I(SECCOMP_RET, 0, 0, 0) };
    CHECK(seccomp_validate(empty, 0) != 0, "len=0 red");
    CHECK(seccomp_validate(empty, SECCOMP_MAX_INSNS + 1) != 0, "64+ red");
    struct seccomp_insn bad_op[2] = { I(0x99, 0, 0, 0), I(SECCOMP_RET, 0, 0, 0) };
    CHECK(seccomp_validate(bad_op, 2) != 0, "bilinmeyen opcode red");
    struct seccomp_insn bad_jmp[2] = { I(SECCOMP_JMP_EQ, 5, 0, 0), I(SECCOMP_RET, 0, 0, 0) };
    CHECK(seccomp_validate(bad_jmp, 2) != 0, "sinir disi jt red");
    struct seccomp_insn no_ret[2] = { I(SECCOMP_LD_NR, 0, 0, 0), I(SECCOMP_LD_ARG0, 0, 0, 0) };
    CHECK(seccomp_validate(no_ret, 2) != 0, "son RET degil red");
    struct seccomp_insn bad_act[1] = { I(SECCOMP_RET, 0, 0, 9) };
    CHECK(seccomp_validate(bad_act, 1) != 0, "gecersiz aksiyon red");

    /* 3F-genişletme: LD_ABS (seccomp_data[4]=nr), scratch, ALU, LD_IND */
    struct seccomp_insn abs_nr[4] = {
        I(SECCOMP_LD_ABS, 0, 0, 4),
        I(SECCOMP_JMP_EQ, 1, 0, 3),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY)
    };
    CHECK(seccomp_validate(abs_nr, 4) == 0, "LD_ABS(nr) gecerli");
    CHECK(seccomp_run(abs_nr, 4, 3, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "LD_ABS nr=3 -> DENY");
    CHECK(seccomp_run(abs_nr, 4, 4, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "LD_ABS nr=4 -> ALLOW");

    struct seccomp_insn abs_bad[1] = { I(SECCOMP_LD_ABS, 0, 0, 3) };
    CHECK(seccomp_validate(abs_bad, 1) != 0, "LD_ABS hizasiz offset red");
    struct seccomp_insn abs_oob[1] = { I(SECCOMP_LD_ABS, 0, 0, 36) };
    CHECK(seccomp_validate(abs_oob, 1) != 0, "LD_ABS sinir disi offset red");

    /* Scratch + ALU: arg0'ı M[0]'a yaz, OR 1, >100 kontrol */
    struct seccomp_insn scr[7] = {
        I(SECCOMP_LD_ARG0, 0, 0, 0),
        I(SECCOMP_ST, 0, 0, 0),
        I(SECCOMP_LD_MEM, 0, 0, 0),
        I(SECCOMP_ALU_OR, 0, 0, 1),
        I(SECCOMP_ST, 0, 0, 1),
        I(SECCOMP_LD_MEM, 0, 0, 1),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(scr, 7) == 0, "scratch+ALU gecerli");
    args[0] = 0xFF;
    CHECK(seccomp_run(scr, 7, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "scratch+ALU calisti");

    /* LD_IND: X=12, k=0 -> seccomp_data[12]=args[0] */
    struct seccomp_insn ind[5] = {
        I(SECCOMP_LDX_IMM, 0, 0, 12),
        I(SECCOMP_LD_IND, 0, 0, 0),
        I(SECCOMP_JMP_GT, 1, 0, 100),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY)
    };
    CHECK(seccomp_validate(ind, 5) == 0, "LD_IND gecerli");
    args[0] = 200;
    CHECK(seccomp_run(ind, 5, 1, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "LD_IND arg0=200 -> DENY");
    args[0] = 50;
    CHECK(seccomp_run(ind, 5, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "LD_IND arg0=50 -> ALLOW");
    /* X sinir disi -> calisma hatasi (KILL'e dusurulur) */
    struct seccomp_insn ind_oob[3] = {
        I(SECCOMP_LDX_IMM, 0, 0, 0x100),
        I(SECCOMP_LD_IND, 0, 0, 0),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_run(ind_oob, 3, 1, args, &act) != 0, "LD_IND sinir disi X red");
    /* st k>=16 static red */
    struct seccomp_insn st_bad[2] = { I(SECCOMP_ST, 0, 0, 16), I(SECCOMP_RET, 0, 0, 0) };
    CHECK(seccomp_validate(st_bad, 2) != 0, "ST k>=16 red");

    /* 3F++: JA, END, JMP_LT/LE, LD_IMM, ALU SUB/XOR/MUL/LSH/RSH/NEG */
    struct seccomp_insn ja[4] = {
        I(SECCOMP_LD_NR, 0, 0, 0),
        I(SECCOMP_JA, 0, 0, 1),          /* pc 1 -> 3 (pc 2 atla) */
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(ja, 4) == 0, "JA gecerli");
    CHECK(seccomp_run(ja, 4, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "JA sonrasi ALLOW");
    struct seccomp_insn ja_bad[2] = { I(SECCOMP_JA, 0, 0, 5), I(SECCOMP_RET, 0, 0, 0) };
    CHECK(seccomp_validate(ja_bad, 2) != 0, "JA sinir disi red");
    struct seccomp_insn endp[2] = {
        I(SECCOMP_LD_NR, 0, 0, 0),
        I(SECCOMP_END, 0, 0, SECCOMP_ACT_DENY)
    };
    CHECK(seccomp_validate(endp, 2) == 0, "END gecerli");
    CHECK(seccomp_run(endp, 2, 9, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "END DENY");
    struct seccomp_insn lt[4] = {
        I(SECCOMP_LD_ARG0, 0, 0, 0),
        I(SECCOMP_JMP_LT, 1, 0, 10),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    args[0] = 5;
    CHECK(seccomp_run(lt, 4, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "JMP_LT 5<10 ALLOW");
    args[0] = 10;
    CHECK(seccomp_run(lt, 4, 1, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "JMP_LT 10<10 degil DENY");
    struct seccomp_insn le[4] = {
        I(SECCOMP_LD_ARG0, 0, 0, 0),
        I(SECCOMP_JMP_LE, 1, 0, 10),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    args[0] = 10;
    CHECK(seccomp_run(le, 4, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "JMP_LE 10<=10 ALLOW");
    struct seccomp_insn alu[10] = {
        I(SECCOMP_LD_IMM, 0, 0, 10),
        I(SECCOMP_ALU_SUB, 0, 0, 3),     /* 7 */
        I(SECCOMP_ALU_XOR, 0, 0, 1),     /* 6 */
        I(SECCOMP_ALU_MUL, 0, 0, 5),     /* 30 */
        I(SECCOMP_ALU_LSH, 0, 0, 2),     /* 120 */
        I(SECCOMP_ALU_RSH, 0, 0, 1),     /* 60 */
        I(SECCOMP_ALU_NEG, 0, 0, 0),     /* 0xFFFFFFC4 */
        I(SECCOMP_JMP_EQ, 1, 0, 0xFFFFFFC4u),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(alu, 10) == 0, "ALU genisletme gecerli");
    CHECK(seccomp_run(alu, 10, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "ALU SUB/XOR/MUL/LSH/RSH/NEG dogru");
    struct seccomp_insn lsh32[3] = {
        I(SECCOMP_LD_IMM, 0, 0, 0xFFFFFFFFu),
        I(SECCOMP_ALU_LSH, 0, 0, 32),
        I(SECCOMP_END, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(lsh32, 3) == 0, "LSH32 gecerli");
    CHECK(seccomp_run(lsh32, 3, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "LSH 32 -> 0 guvenli");

    /* 3F++: DIV/MOD/ARSH + geri dallanma (adim limiti) */
    struct seccomp_insn divp[7] = {
        I(SECCOMP_LD_IMM, 0, 0, 100),
        I(SECCOMP_ALU_DIV, 0, 0, 7),      /* 14 */
        I(SECCOMP_ALU_MOD, 0, 0, 4),      /* 2 */
        I(SECCOMP_LD_IMM, 0, 0, 0x80000000u),
        I(SECCOMP_ALU_ARSH, 0, 0, 4),     /* 0xF8000000 */
        I(SECCOMP_JMP_EQ, 1, 0, 0xF8000000u),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY)
    };
    /* son talimat RET degil -> gecersiz; RET ekle */
    struct seccomp_insn divp2[8] = {
        I(SECCOMP_LD_IMM, 0, 0, 100),
        I(SECCOMP_ALU_DIV, 0, 0, 7),
        I(SECCOMP_ALU_MOD, 0, 0, 4),
        I(SECCOMP_LD_IMM, 0, 0, 0x80000000u),
        I(SECCOMP_ALU_ARSH, 0, 0, 4),
        I(SECCOMP_JMP_EQ, 1, 0, 0xF8000000u),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(divp, 7) != 0, "DIV/MOD/ARSH son RET degil red");
    CHECK(seccomp_validate(divp2, 8) == 0, "DIV/MOD/ARSH gecerli");
    CHECK(seccomp_run(divp2, 8, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "DIV 100/7=14, MOD 4=2, ARSH 4=0xF8000000");
    struct seccomp_insn div0[2] = {
        I(SECCOMP_LD_IMM, 0, 0, 1),
        I(SECCOMP_ALU_DIV, 0, 0, 0)
    };
    CHECK(seccomp_validate(div0, 2) != 0, "DIV k=0 statik red");
    struct seccomp_insn mod0[3] = {
        I(SECCOMP_LD_IMM, 0, 0, 1),
        I(SECCOMP_ALU_MOD, 0, 0, 0),
        I(SECCOMP_END, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(mod0, 3) != 0, "MOD k=0 statik red");
    /* geri dallanma: pc 1 -> 1-1 = 0 (k=-1) sonsuz dongu -> adim limiti red */
    struct seccomp_insn backloop[4] = {
        I(SECCOMP_LD_IMM, 0, 0, 0),
        I(SECCOMP_JA, 0, 0, 0xFFFFFFFDu), /* pc1: 2-3 = -1? pc+1+(-3) = -1; k=-2 => 0 */
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY),
        I(SECCOMP_END, 0, 0, SECCOMP_ACT_ALLOW)
    };
    /* k=-2 -> pc1+1-2=0 gecerli */
    backloop[1].k = 0xFFFFFFFEu;
    CHECK(seccomp_validate(backloop, 4) == 0, "geri JA (k=-2) gecerli");
    CHECK(seccomp_run(backloop, 4, 1, args, &act) != 0,
          "sonsuz geri dongu adim limitiyle red");
    struct seccomp_insn back_bad[2] = {
        I(SECCOMP_JA, 0, 0, 0xFFFFFFF0u),
        I(SECCOMP_RET, 0, 0, 0)
    };
    CHECK(seccomp_validate(back_bad, 2) != 0, "geri JA sinir disi red");

    CHECK(seccomp_run(deny_pid, 4, 3, args, 0) != 0, "NULL action red");

    /* 3F+++: stateful map deposu + map opcode'lari */
    seccomp_maps_reset();
    int mid = seccomp_map_create(SECCOMP_MAP_ARRAY, 4);
    CHECK(mid == 0, "map_create array id=0");
    CHECK(seccomp_map_kind(mid) == (int)SECCOMP_MAP_ARRAY &&
          seccomp_map_max_entries(mid) == 4, "map meta kind/max");
    CHECK(seccomp_map_count(mid) == 0, "yeni map count=0");
    CHECK(seccomp_map_update(mid, 3, 42) == 0, "array key3=42");
    uint32_t mv = 0;
    CHECK(seccomp_map_lookup(mid, 3, &mv) == 0 && mv == 42, "array lookup key3=42");
    CHECK(seccomp_map_lookup(mid, 0, &mv) == 1, "array bos key0 -> 1");
    CHECK(seccomp_map_update(mid, 4, 1) == -1, "array key4 sinir disi red");
    CHECK(seccomp_map_lookup(mid, 4, &mv) == -1, "array lookup key4 red");
    CHECK(seccomp_map_count(mid) == 1, "array count=1");
    CHECK(seccomp_map_update(mid, 0, 7) == 0 && seccomp_map_count(mid) == 2,
          "array key0 ekle count=2");
    CHECK(seccomp_map_delete(mid, 0) == 0 && seccomp_map_count(mid) == 1,
          "map delete key0 count=1");
    CHECK(seccomp_map_lookup(mid, 0, &mv) == 1, "silinen key0 yok");
    CHECK(seccomp_map_erase(mid) == 0 && seccomp_map_count(mid) == 0,
          "map erase count=0");
    int hid = seccomp_map_create(SECCOMP_MAP_HASH, 2);
    CHECK(hid == 1, "map_create hash id=1");
    CHECK(seccomp_map_update(hid, 100, 11) == 0 &&
          seccomp_map_update(hid, 200, 22) == 0, "hash 2 anahtar");
    CHECK(seccomp_map_update(hid, 300, 33) == -1, "hash dolu red");
    CHECK(seccomp_map_lookup(hid, 100, &mv) == 0 && mv == 11, "hash key100=11");
    CHECK(seccomp_map_delete(hid, 100) == 0, "hash key100 sil");
    CHECK(seccomp_map_update(hid, 300, 33) == 0 && seccomp_map_count(hid) == 2,
          "hash bosalan yere key300");
    CHECK(seccomp_map_lookup(hid, 300, &mv) == 0 && mv == 33, "hash key300=33");
    CHECK(seccomp_map_create(2, 2) == -1 && seccomp_map_create(0, 0) == -1 &&
          seccomp_map_create(0, 17) == -1, "gecersiz kind/max red");
    CHECK(seccomp_map_update(99, 0, 0) == -1 && seccomp_map_lookup(-1, 0, &mv) == -1,
          "gecersiz map id red");
    /* map doldurma: 8 map siniri */
    seccomp_maps_reset();
    for (int i = 0; i < SECCOMP_MAX_MAPS; i++)
        CHECK(seccomp_map_create(SECCOMP_MAP_HASH, 1) == i, "map create sirali");
    CHECK(seccomp_map_create(SECCOMP_MAP_HASH, 1) == -1, "9. map red");
    seccomp_map_delete(0, 0);
    CHECK(seccomp_map_erase(0) == 0, "map erase");

    /* stateful program: her cagrida map[0]++ ; 3 ve sonrasi DENY */
    seccomp_maps_reset();
    CHECK(seccomp_map_create(SECCOMP_MAP_ARRAY, 4) == 0, "stateful map id0");
    struct seccomp_insn stateful[7] = {
        I(SECCOMP_LDX_IMM, 0, 0, 0),
        I(SECCOMP_MAP_LOOKUP, 0, 0, 0),
        I(SECCOMP_ALU_ADD, 0, 0, 1),
        I(SECCOMP_MAP_UPDATE, 0, 0, 0),
        I(SECCOMP_JMP_GE, 0, 1, 3),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(stateful, 7) == 0, "stateful map program gecerli");
    CHECK(seccomp_run(stateful, 7, 5, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "stateful cagri1 ALLOW");
    CHECK(seccomp_run(stateful, 7, 5, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "stateful cagri2 ALLOW");
    CHECK(seccomp_run(stateful, 7, 5, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "stateful cagri3 DENY");
    CHECK(seccomp_run(stateful, 7, 5, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "stateful cagri4 DENY");
    CHECK(seccomp_map_lookup(0, 0, &mv) == 0 && mv == 4, "stateful map[0]=4");
    CHECK(seccomp_map_count(0) == 1, "stateful map count=1");

    /* stateful hash: syscall nr'ye gore sayac, ayni nr 2. cagrida DENY */
    seccomp_maps_reset();
    CHECK(seccomp_map_create(SECCOMP_MAP_HASH, 4) == 0, "hash stateful map id0");
    struct seccomp_insn per_nr[9] = {
        I(SECCOMP_LD_NR, 0, 0, 0),
        I(SECCOMP_ST, 0, 0, 0),
        I(SECCOMP_LDX_MEM, 0, 0, 0),
        I(SECCOMP_MAP_LOOKUP, 0, 0, 0),
        I(SECCOMP_ALU_ADD, 0, 0, 1),
        I(SECCOMP_MAP_UPDATE, 0, 0, 0),
        I(SECCOMP_JMP_GE, 0, 1, 2),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_DENY),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(per_nr, 9) == 0, "per-nr stateful program gecerli");
    CHECK(seccomp_run(per_nr, 9, 3, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "per-nr nr3 cagri1 ALLOW");
    CHECK(seccomp_run(per_nr, 9, 3, args, &act) == 0 && act == SECCOMP_ACT_DENY,
          "per-nr nr3 cagri2 DENY");
    CHECK(seccomp_run(per_nr, 9, 4, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "per-nr nr4 cagri1 ALLOW");
    CHECK(seccomp_map_lookup(0, 3, &mv) == 0 && mv == 2, "hash key3=2");
    CHECK(seccomp_map_lookup(0, 4, &mv) == 0 && mv == 1, "hash key4=1");
    CHECK(seccomp_map_count(0) == 2, "per-nr map count=2");

    /* MAP_DELETE / MAP_ERASE opcode'lari */
    seccomp_maps_reset();
    CHECK(seccomp_map_create(SECCOMP_MAP_HASH, 4) == 0, "del/erase map id0");
    CHECK(seccomp_map_update(0, 7, 99) == 0, "map key7=99");
    struct seccomp_insn delp[3] = {
        I(SECCOMP_LDX_IMM, 0, 0, 7),
        I(SECCOMP_MAP_DELETE, 0, 0, 0),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(delp, 3) == 0, "MAP_DELETE gecerli");
    CHECK(seccomp_run(delp, 3, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "MAP_DELETE calisti");
    CHECK(seccomp_map_lookup(0, 7, &mv) == 1, "key7 silindi");
    struct seccomp_insn erasep[2] = {
        I(SECCOMP_MAP_ERASE, 0, 0, 0),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_map_update(0, 1, 1) == 0 && seccomp_map_update(0, 2, 2) == 0,
          "erase oncesi 2 anahtar");
    CHECK(seccomp_validate(erasep, 2) == 0 &&
          seccomp_run(erasep, 2, 1, args, &act) == 0 && act == SECCOMP_ACT_ALLOW,
          "MAP_ERASE calisti");
    CHECK(seccomp_map_count(0) == 0, "MAP_ERASE count=0");

    /* gecersiz map programlari / calisma hatalari */
    struct seccomp_insn badmap[3] = {
        I(SECCOMP_LDX_IMM, 0, 0, 0),
        I(SECCOMP_MAP_LOOKUP, 0, 0, SECCOMP_MAX_MAPS),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(badmap, 3) != 0, "map id >= MAX static red");
    struct seccomp_insn nomap[3] = {
        I(SECCOMP_LDX_IMM, 0, 0, 0),
        I(SECCOMP_MAP_LOOKUP, 0, 0, 7),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    seccomp_maps_reset();
    CHECK(seccomp_validate(nomap, 3) == 0, "nomap static gecerli");
    CHECK(seccomp_run(nomap, 3, 1, args, &act) != 0, "kayitsiz map runtime red");
    seccomp_maps_reset();
    CHECK(seccomp_map_create(SECCOMP_MAP_ARRAY, 4) == 0, "oob array map id0");
    struct seccomp_insn oobkey[3] = {
        I(SECCOMP_LDX_IMM, 0, 0, 10),
        I(SECCOMP_MAP_LOOKUP, 0, 0, 0),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_run(oobkey, 3, 1, args, &act) != 0, "array anahtar OOB runtime red");
    seccomp_maps_reset();
    CHECK(seccomp_map_create(SECCOMP_MAP_HASH, 1) == 0 &&
          seccomp_map_update(0, 1, 5) == 0, "full hash hazir");
    struct seccomp_insn fullupd[4] = {
        I(SECCOMP_LDX_IMM, 0, 0, 2),
        I(SECCOMP_LD_IMM, 0, 0, 9),
        I(SECCOMP_MAP_UPDATE, 0, 0, 0),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_ALLOW)
    };
    CHECK(seccomp_validate(fullupd, 4) == 0 &&
          seccomp_run(fullupd, 4, 1, args, &act) != 0, "dolu hash update runtime red");
    seccomp_maps_reset();

    /* 3F++++: user-notify / trace aksiyonlari + olay kuyrugu */
    struct seccomp_insn act_notify[2] = {
        I(SECCOMP_LD_NR, 0, 0, 0),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_NOTIFY)
    };
    struct seccomp_insn act_trace[2] = {
        I(SECCOMP_LD_NR, 0, 0, 0),
        I(SECCOMP_RET, 0, 0, SECCOMP_ACT_TRACE)
    };
    CHECK(seccomp_validate(act_notify, 2) == 0, "RET NOTIFY gecerli");
    CHECK(seccomp_validate(act_trace, 2) == 0, "RET TRACE gecerli");
    struct seccomp_insn bad_act5[1] = { I(SECCOMP_RET, 0, 0, 5) };
    CHECK(seccomp_validate(bad_act5, 1) != 0, "RET action 5 red");
    CHECK(seccomp_run(act_notify, 2, 3, args, &act) == 0 && act == SECCOMP_ACT_NOTIFY,
          "notify aksiyonu doner");
    CHECK(seccomp_run(act_trace, 2, 3, args, &act) == 0 && act == SECCOMP_ACT_TRACE,
          "trace aksiyonu doner");
    seccomp_events_reset();
    CHECK(seccomp_event_count() == 0, "event reset count=0");
    struct seccomp_event ev;
    CHECK(seccomp_event_pop(&ev) == 0, "bos kuyruk pop=0");
    uint32_t eargs[3] = {11, 22, 33};
    CHECK(seccomp_event_record(0, 3, eargs, 100) == 0, "notify event kaydi");
    eargs[0] = 44; eargs[1] = 55; eargs[2] = 66;
    CHECK(seccomp_event_record(1, 5, eargs, 101) == 0, "trace event kaydi");
    CHECK(seccomp_event_count() == 2, "event count=2");
    CHECK(seccomp_event_pop(&ev) == 1 && ev.kind == 0 && ev.nr == 3 &&
          ev.args[0] == 11 && ev.args[1] == 22 && ev.args[2] == 33 && ev.pid == 100,
          "notify event FIFO icerik");
    CHECK(seccomp_event_pop(&ev) == 1 && ev.kind == 1 && ev.nr == 5 &&
          ev.args[0] == 44 && ev.pid == 101, "trace event FIFO icerik");
    CHECK(seccomp_event_count() == 0 && seccomp_event_pop(&ev) == 0, "kuyruk bosaldi");
    CHECK(seccomp_event_record(2, 1, eargs, 1) == -1, "gecersiz event kind red");
    for (int i = 0; i < SECCOMP_MAX_EVENTS; i++)
        CHECK(seccomp_event_record(0, (uint32_t)(10 + i), eargs, (uint32_t)i) == 0,
              "event doldurma");
    CHECK(seccomp_event_record(0, 99, eargs, 99) == -1, "17. event overflow red");
    seccomp_events_reset();
    CHECK(seccomp_event_count() == 0, "event reset sonrasi 0");
    /* 3F+++++: bloklayan supervisor olay kuyrugu */
    {
        struct seccomp_super_event sev;
        uint32_t id1 = 0, id2 = 0;
        seccomp_super_reset();
        CHECK(seccomp_super_mode() == 0, "super: varsayilan mod kapali");
        seccomp_super_set_mode(1);
        CHECK(seccomp_super_mode() == 1, "super: mod acik");
        CHECK(seccomp_super_next(&sev) == 0, "super: bos kuyruk");
        CHECK(seccomp_super_record(0, 3, eargs, 100, &id1) == 0 && id1 != 0,
              "super: notify kaydi id");
        eargs[0] = 7; eargs[1] = 8; eargs[2] = 9;
        CHECK(seccomp_super_record(1, 5, eargs, 101, &id2) == 0 && id2 != 0 && id2 != id1,
              "super: trace kaydi id");
        CHECK(seccomp_super_next(&sev) == 1 && sev.id == id1 && sev.kind == 0 &&
              sev.nr == 3 && sev.pid == 100, "super: ilk olay teslim");
        CHECK(seccomp_super_next(&sev) == 1 && sev.id == id2 && sev.kind == 1 &&
              sev.nr == 5 && sev.args[0] == 7 && sev.pid == 101,
              "super: ikinci olay teslim");
        CHECK(seccomp_super_next(&sev) == 0, "super: teslim sonrasi bos");
        CHECK(seccomp_super_reply(id1, SECCOMP_SUPER_ERRNO, 13) == 0,
              "super: ERRNO yaniti");
        int32_t ra = -1, rv = -1;
        CHECK(seccomp_super_result(id1, &ra, &rv) == 1 && ra == SECCOMP_SUPER_ERRNO &&
              rv == 13, "super: ERRNO sonucu");
        CHECK(seccomp_super_result(id2, &ra, &rv) == 0, "super: id2 henuz bekliyor");
        CHECK(seccomp_super_consume(id1) == 0, "super: id1 consume");
        CHECK(seccomp_super_result(id1, &ra, &rv) == -1 && seccomp_super_consume(id1) == -1,
              "super: consume sonrasi gecersiz");
        CHECK(seccomp_super_reply(id2, SECCOMP_SUPER_RETVAL, 0x1234) == 0,
              "super: RETVAL yaniti");
        CHECK(seccomp_super_result(id2, &ra, &rv) == 1 && ra == SECCOMP_SUPER_RETVAL &&
              rv == 0x1234, "super: RETVAL sonucu");
        CHECK(seccomp_super_consume(id2) == 0, "super: id2 consume");
        CHECK(seccomp_super_reply(999, SECCOMP_SUPER_ALLOW, 0) == -1,
              "super: gecersiz id yaniti red");
        uint32_t ids[SECCOMP_SUPER_MAX];
        for (int i = 0; i < SECCOMP_SUPER_MAX; i++)
            CHECK(seccomp_super_record(0, (uint32_t)(20 + i), eargs, 200, &ids[i]) == 0,
                  "super: kuyruk doldurma");
        uint32_t xid = 0;
        CHECK(seccomp_super_record(0, 99, eargs, 1, &xid) == -1,
              "super: 17. olay overflow red");
        CHECK(seccomp_super_next(&sev) == 1 && sev.nr == 20, "super: FIFO ilk");
        CHECK(seccomp_super_reply(sev.id, 9, 0) == -1, "super: gecersiz action red");
        CHECK(seccomp_super_reply(sev.id, SECCOMP_SUPER_ALLOW, 0) == 0,
              "super: ALLOW yaniti");
        CHECK(seccomp_super_result(sev.id, &ra, &rv) == 1 && ra == SECCOMP_SUPER_ALLOW,
              "super: ALLOW sonucu");
        seccomp_super_reset();
        CHECK(seccomp_super_mode() == 0 && seccomp_super_next(&sev) == 0,
              "super: reset mod+kuyruk temiz");
    }
    /* 3F++++: per-task listener + abort */
    {
        uint32_t ida = 0, idb = 0;
        struct seccomp_super_event sev;
        seccomp_super_reset();
        seccomp_super_set_mode(1);
        CHECK(seccomp_super_record_for(0, 11, eargs, 50, 777, &ida) == 0 && ida,
              "listener: A kaydi listener=777");
        CHECK(seccomp_super_record_for(1, 12, eargs, 51, 888, &idb) == 0 && idb,
              "listener: B kaydi listener=888");
        CHECK(seccomp_super_listener_of(ida) == 777 &&
              seccomp_super_listener_of(idb) == 888 &&
              seccomp_super_listener_of(999) == 0xFFFFFFFFu,
              "listener: listener_of dogru");
        CHECK(seccomp_super_next_for(999, &sev) == 0, "listener: yabanci supervisor goremez");
        CHECK(seccomp_super_next_for(777, &sev) == 1 && sev.id == ida &&
              sev.nr == 11, "listener: 777 kendi olayini alir");
        CHECK(seccomp_super_next_for(888, &sev) == 1 && sev.id == idb &&
              sev.nr == 12, "listener: 888 kendi olayini alir");
        CHECK(seccomp_super_abort(ida) == 0, "listener: delivered iptal");
        CHECK(seccomp_super_result(ida, 0, 0) == -1 && seccomp_super_reply(ida, 0, 0) == -1,
              "listener: iptal sonrasi gecersiz");
        CHECK(seccomp_super_record_for(0, 13, eargs, 52, 777, &ida) == 0,
              "listener: pending kayit");
        CHECK(seccomp_super_abort(ida) == 0, "listener: pending iptal");
        CHECK(seccomp_super_abort(ida) == -1 && seccomp_super_abort(999) == -1,
              "listener: ikinci/gecersiz abort red");
        seccomp_super_reset();
    }
    /* 3F++++++: PTRACE_PEEKUSER/POKEUSER kullanici alani + DR durumu */
    {
        CHECK(SECCOMP_USER_DR0 == 0 && SECCOMP_USER_DR1 == 4 &&
              SECCOMP_USER_DR2 == 8 && SECCOMP_USER_DR3 == 12 &&
              SECCOMP_USER_DR4 == 16 && SECCOMP_USER_DR5 == 20 &&
              SECCOMP_USER_DR6 == 24 && SECCOMP_USER_DR7 == 28 &&
              SECCOMP_USER_EFLAGS == 32 && SECCOMP_USER_EAX == 36 &&
              SECCOMP_USER_EBX == 40 && SECCOMP_USER_ECX == 44 &&
              SECCOMP_USER_EDX == 48 && SECCOMP_USER_ESI == 52 &&
              SECCOMP_USER_EDI == 56 && SECCOMP_USER_EBP == 60 &&
              SECCOMP_USER_ESP == 64 && SECCOMP_USER_EIP == 68 &&
              SECCOMP_USER_SIZE == 72,
              "user-area: offset yerlesimi DR0-7/EFLAGS/GPR/ESP/EIP");
        CHECK(seccomp_ptrace_user_off_valid(0) &&
              seccomp_ptrace_user_off_valid(16) &&
              seccomp_ptrace_user_off_valid(20) &&
              seccomp_ptrace_user_off_valid(28) &&
              seccomp_ptrace_user_off_valid(32) &&
              seccomp_ptrace_user_off_valid(36) &&
              seccomp_ptrace_user_off_valid(68),
              "user-area: gecerli 4B hizali offsetler kabul");
        CHECK(!seccomp_ptrace_user_off_valid(1) &&
              !seccomp_ptrace_user_off_valid(2) &&
              !seccomp_ptrace_user_off_valid(3) &&
              !seccomp_ptrace_user_off_valid(35) &&
              !seccomp_ptrace_user_off_valid(69) &&
              !seccomp_ptrace_user_off_valid(70) &&
              !seccomp_ptrace_user_off_valid(72) &&
              !seccomp_ptrace_user_off_valid(0xFFFFFFFFu),
              "user-area: hizasiz/sinir disi offset red");
        uint32_t didx = 99;
        CHECK(seccomp_user_dr_index(SECCOMP_USER_DR0, &didx) == 1 && didx == 0 &&
              seccomp_user_dr_index(SECCOMP_USER_DR3, &didx) == 1 && didx == 3 &&
              seccomp_user_dr_index(SECCOMP_USER_DR7, &didx) == 1 && didx == 7 &&
              seccomp_user_dr_index(SECCOMP_USER_EFLAGS, &didx) == 0 &&
              seccomp_user_dr_index(SECCOMP_USER_DR7, 0) == 0,
              "user-area: ofset -> DR indeksi 0..7");
        CHECK(seccomp_dr7_valid(0) && seccomp_dr7_valid(0x1) &&
              seccomp_dr7_valid(0x2) && seccomp_dr7_valid(0xFF) &&
              seccomp_dr7_valid(0x000D0001u) &&
              seccomp_dr7_valid((1u << 16) | (1u << 18) | 1u),
              "dr7: L/G + RW/LEN alanlari gecerli");
        CHECK(!seccomp_dr7_valid(1u << 10) &&
              !seccomp_dr7_valid(1u << 8) &&
              !seccomp_dr7_valid((1u << 10) | 1u) &&
              !seccomp_dr7_valid((1u << 8) | 1u),
              "dr7: rezerve bit10/bit8 set red");
        CHECK(!seccomp_dr7_active(0) && seccomp_dr7_active(1) &&
              seccomp_dr7_active(2) && seccomp_dr7_active(0x55) &&
              !seccomp_dr7_active(0x100),
              "dr7: yalniz L0-3/G0-3 etkinlik");
        struct task tt;
        memset(&tt, 0, sizeof(tt));
        CHECK(sizeof(tt.dbg_regs) == 32 && tt.dbg_active == 0 &&
              tt.dbg_loaded == 0, "task: dbg_regs[8] sifir baslangic");
        tt.dbg_regs[0] = 0x01001234u;
        tt.dbg_regs[1] = 0x01005678u;
        tt.dbg_regs[6] = 0;
        tt.dbg_regs[7] = 0x00010001u; /* L0 + DR0 RW/len */
        tt.dbg_active = (uint8_t)seccomp_dr7_active(tt.dbg_regs[7]);
        CHECK(seccomp_dr7_valid(tt.dbg_regs[7]) && tt.dbg_active == 1 &&
              tt.dbg_loaded == 0 && tt.dbg_regs[0] == 0x01001234u &&
              tt.dbg_regs[1] == 0x01005678u,
              "task: DR0-3 + DR7 arming durumu");
        tt.dbg_regs[7] = 0;
        tt.dbg_active = (uint8_t)seccomp_dr7_active(tt.dbg_regs[7]);
        CHECK(tt.dbg_active == 0, "task: DR7=0 -> dbg_active=0");
    }
    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
