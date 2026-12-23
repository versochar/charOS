/* Faz 4.4: demo cBPF seccomp filtresi (geri donussuz).
 * Yasak: getuid, kill, tgkill, setuid, setgid, mount, umount. */
#ifndef CHAROS_USER_SECCOMP64_H
#define CHAROS_USER_SECCOMP64_H

#include "user64/charos64.h"

static inline int seccomp64_apply_sandbox_filter(void) {
    static const struct u_seccomp_insn prog[] = {
        { U_SECCOMP_OP_LD_NR, 0, 0, 0 },
        { U_SECCOMP_OP_JMP_EQ, 0, 1, SYS_GETUID },
        { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_DENY },
        { U_SECCOMP_OP_JMP_EQ, 0, 1, SYS_KILL },
        { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_DENY },
        { U_SECCOMP_OP_JMP_EQ, 0, 1, SYS_TGKILL },
        { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_DENY },
        { U_SECCOMP_OP_JMP_EQ, 0, 1, SYS_SETUID },
        { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_DENY },
        { U_SECCOMP_OP_JMP_EQ, 0, 1, SYS_SETGID },
        { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_DENY },
        { U_SECCOMP_OP_JMP_EQ, 0, 1, SYS_MOUNT },
        { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_DENY },
        { U_SECCOMP_OP_JMP_EQ, 0, 1, SYS_UMOUNT },
        { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_DENY },
        { U_SECCOMP_OP_RET, 0, 0, U_SECCOMP_ACT_ALLOW },
    };
    return (int)u_seccomp(prog, (u32)(sizeof(prog) / sizeof(prog[0])));
}

#endif
