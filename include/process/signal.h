#ifndef CHAROS_PROCESS_SIGNAL_H
#define CHAROS_PROCESS_SIGNAL_H

#include <stdint.h>
#include <core/isr.h>
struct task;

/* 12G: Real signals */
#define SIGTERM 1
#define SIGUSR1 10
#define SIGCHLD 17
/* 3E: sabit kullanıcı sigreturn trampolini sayfası (RO+X, NX stack) */
#define SIGTRAMP_VADDR 0x1F00000u /* 3I: 16MB kernel identity disi (kod/stack/mmap arasi bos) */

#define SIG_MAX 32

typedef void (*sighandler_t)(int);

void signal_init(void);
void signal_send(int pid, int sig);
int signal_check(void);
int sys_signal_handler(int sig, uint32_t handler);
int sys_kill_handler(int pid, int sig);
int sys_sigreturn_handler(void);
int signal_has_pending(struct task* t);

/* 12G-2: trap çerçevesi üzerinden gerçek sinyal teslimi. Kullanıcı moduna
 * dönerken (regs->cs & 3 == 3) bekleyen sinyal varsa user stack'te
 * [eip][eflags][esp][ret][arg][_][mov $18,%eax][int $0x80] çerçevesi kurar.
 * Dönüş: 1 teslim edildi / 0 edilmedi. */
int signal_deliver_regs(struct registers* regs);
/* sigreturn: user stack'teki çerçeveden eip/eflags/esp geri yükler. */
int signal_sigreturn(struct registers* regs);

#endif
