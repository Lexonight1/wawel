#ifndef _ARCH_MIPS_COMMON_FRAME_LAYOUT_H_
#define _ARCH_MIPS_COMMON_FRAME_LAYOUT_H_

/* Where trap_entry.S finds things, as plain numbers an assembly file can use. frame.h and
 * cpu_local.h hold the structures and check each number against them. */
#include "size_arch.h"

/* struct trapframe, in registers: register n is number n, and register 0, which is always
 * zero, is not stored; then where it was, its status, and HI and LO. */
#define FRAME_R(n)     ((n) * WORD)
#define FRAME_EPC      (32 * WORD)
#define FRAME_STATUS   (33 * WORD)
#define FRAME_HI       (34 * WORD)
#define FRAME_LO       (35 * WORD)
#define FRAME_SIZE     (36 * WORD)

/* struct mips_cpu */
#define CPU_KERNEL_SP  0
#define CPU_IDLE_STACK (1 * WORD)

/* mips_trap() marks the frame it returns with this bit when it did not take the kernel
 * lock: the frame is resumed as it is, with no lock to give up. A frame is aligned to 16
 * bytes, so the bit is free. */
#define FRAME_NO_LOCK  1

#endif /* !_ARCH_MIPS_COMMON_FRAME_LAYOUT_H_ */
