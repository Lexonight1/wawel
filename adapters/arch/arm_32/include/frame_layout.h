#ifndef _ARCH_ARM_32_FRAME_LAYOUT_H_
#define _ARCH_ARM_32_FRAME_LAYOUT_H_

/* Where trap_entry.S finds things, as plain numbers an assembly file can use. frame.h
 * holds the structure and checks each number against it. */

/* struct trapframe: register rN at N * 4, the stack pointer and the link register of user
 * mode behind r12, a word of nothing, then where the task was and the state to return
 * with, which the CPU stores and loads as a pair. A multiple of 8 bytes, as the stack must
 * stay. */
#define FRAME_R(n)     ((n) * 4)
#define FRAME_SP       52
#define FRAME_PC       64
#define FRAME_PSTATE   68
#define FRAME_SIZE     72

/* struct arm_cpu: the low half of a value of 64 bits. */
#define CPU_IDLE_STACK 8

/* arm_trap() marks the frame it returns with this bit when it did not take the
 * kernel lock: the frame is resumed as it is, with no lock to give up. A frame is
 * aligned to 8 bytes, so the bit is free. */
#define FRAME_NO_LOCK  1

#endif /* !_ARCH_ARM_32_FRAME_LAYOUT_H_ */
