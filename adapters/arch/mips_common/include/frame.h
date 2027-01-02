#ifndef _ARCH_MIPS_COMMON_FRAME_H_
#define _ARCH_MIPS_COMMON_FRAME_H_

#include <stddef.h>
#include <stdint.h>
#include "frame_layout.h"
#include "syscall_frame_arch.h"

/* The registers of whatever a trap interrupted, each at its own number ($26 and $27 are
 * the trap entry's and are not kept: a task finds them zero), then where it was and the
 * status to return with. trap_entry.S fills and empties it. */
struct trapframe {
    uintptr_t r[32];
    uintptr_t epc, status;
    uintptr_t hi, lo; /* on a CPU that has them */
};
_Static_assert(WORD == sizeof(uintptr_t), "size_arch.h is another machine's");
_Static_assert(sizeof(struct trapframe) == FRAME_SIZE && FRAME_SIZE % 16 == 0, "frame size");
_Static_assert(offsetof(struct trapframe, r[29]) == FRAME_R(29), "sp");
_Static_assert(offsetof(struct trapframe, epc) == FRAME_EPC, "epc");
_Static_assert(offsetof(struct trapframe, status) == FRAME_STATUS, "status");
_Static_assert(offsetof(struct trapframe, hi) == FRAME_HI, "hi");
_Static_assert(offsetof(struct trapframe, lo) == FRAME_LO, "lo");

enum { FRAME_SP = 29 };

#endif /* !_ARCH_MIPS_COMMON_FRAME_H_ */
