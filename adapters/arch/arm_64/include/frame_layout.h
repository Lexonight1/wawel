#ifndef _ARCH_ARM64_FRAME_LAYOUT_H_
#define _ARCH_ARM64_FRAME_LAYOUT_H_

/* Where trap_entry.S finds things, as plain numbers an assembly file can use. frame.h
 * holds the structure and checks each number against it. */

/* struct trapframe: register xN at N * 8, then the interrupted stack pointer, where it
 * was and the state to return with. A multiple of 16 bytes, as the stack must stay. */
#define FRAME_X(n)     ((n) * 8)
#define FRAME_SP       248
#define FRAME_PC       256
#define FRAME_PSTATE   264
#define FRAME_SIZE     272

/* struct arm_cpu */
#define CPU_IDLE_STACK 8

/* arm_trap() marks the frame it returns with this bit when it did not take the
 * kernel lock: the frame is resumed as it is, with no lock to give up. A frame is
 * aligned to 16 bytes, so the bit is free. */
#define FRAME_NO_LOCK  1

#endif /* !_ARCH_ARM64_FRAME_LAYOUT_H_ */
