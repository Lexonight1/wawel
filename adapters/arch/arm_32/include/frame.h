#ifndef _ARCH_ARM_32_FRAME_H_
#define _ARCH_ARM_32_FRAME_H_

#include <stddef.h>
#include <stdint.h>
#include "frame_layout.h"
#include "syscall_frame_arch.h"

/* The registers of whatever an exception interrupted: r0 to r12 in order, the stack
 * pointer and the link register a task had (user mode's own; the kernel's stack pointer is
 * where the frame lies), then where it was and the state to return with. trap_entry.S
 * fills and empties it. */
struct trapframe {
    uint32_t r[13];
    uint32_t sp;
    uint32_t lr;
    uint32_t unused;
    uint32_t pc;
    uint32_t pstate;  /* SPSR */
};
_Static_assert(sizeof(struct trapframe) == FRAME_SIZE && FRAME_SIZE % 8 == 0, "frame size");
_Static_assert(offsetof(struct trapframe, sp) == FRAME_SP, "sp");
_Static_assert(offsetof(struct trapframe, pc) == FRAME_PC, "pc");
_Static_assert(offsetof(struct trapframe, pstate) == FRAME_PSTATE, "pstate");

/* syscall_frame_arch.h reaches these registers by slot, without the struct. */
_Static_assert(offsetof(struct trapframe, r[0]) == ARM_FRAME_R0 * sizeof(uint32_t), "r0");
_Static_assert(offsetof(struct trapframe, r[7]) == (ARM_FRAME_R0 + 7) * sizeof(uint32_t), "r7");
_Static_assert(offsetof(struct trapframe, r[8]) == ARM_FRAME_R8 * sizeof(uint32_t), "r8");

#endif /* !_ARCH_ARM_32_FRAME_H_ */
