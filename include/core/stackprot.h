#ifndef CHAROS_CORE_STACKPROT_H
#define CHAROS_CORE_STACKPROT_H

/* 3A: Çekirdek stack canary — derleyici (-fstack-protector-strong
 * -mstack-protector-guard=global) __stack_chk_guard okuyup karşılaştırır.
 * stack_chk_init() erken boot'ta rastgele değer atar. */
#include <stdint.h>

extern uint32_t __stack_chk_guard;
void stack_chk_init(void);
void stack_chk_selftest_word(uint32_t* inout);

#endif
