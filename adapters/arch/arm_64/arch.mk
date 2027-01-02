# 64-bit ARM: what is this CPU's own; the rest is in arm_common.
ARCH_DIRS = adapters/arch/arm_64 adapters/arch/arm_common adapters/arch/arch_common

CC      = aarch64-linux-gnu-gcc
# This linker lays a program out for pages of 64 KiB unless told otherwise, which pads
# the shell's 23 KiB to 90: the machine's pages are 4 KiB, as on the other machines.
LD      = aarch64-linux-gnu-ld -z max-page-size=4096
OBJCOPY = aarch64-linux-gnu-objcopy

# -mgeneral-regs-only: the kernel saves no floating-point register, so nothing may use
# one, the compiler included. -mstrict-align: no access the compiler makes is unaligned.
# ARMv8.0: what every 64-bit ARM CPU has. The one later instruction the kernel uses, for
# the user-access window, is written by its encoding where it is used.
# -mno-outline-atomics: an atomic operation is the ARMv8.0 instructions, in place. This
# compiler otherwise calls a libgcc routine for each (__aarch64_swp1_acq for the kernel
# lock), which picks a newer instruction at run time, and there is no libgcc here.
ARCH_CFLAGS = -march=armv8-a -mgeneral-regs-only -mstrict-align -mno-outline-atomics \
              -mstack-protector-guard=global

ARCH_QEMU_CPU = max
ARCH_LINKER_SCRIPT = adapters/arch/arm_64/linker.ld
include adapters/arch/arm_common/arch.mk
