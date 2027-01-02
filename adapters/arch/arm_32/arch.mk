# 32-bit ARM: what is this CPU's own; the rest is in arm_common.
ARCH_DIRS = adapters/arch/arm_32 adapters/arch/arm_common adapters/arch/arch_common
ARCH_BITS = 32

# clang and LLVM's tools, which make code for every CPU they know.
CC      = clang
LD      = ld.lld -m armelf_linux_eabi -z max-page-size=4096
OBJCOPY = llvm-objcopy

# ARMv7-A with its virtualization extensions: the CPUs that have the long-descriptor page
# tables the kernel uses, and with them a divide instruction and "hvc" (Cortex-A7, A15 and
# later). -marm: the kernel's own assembly and every frame are of the ARM instruction set,
# not Thumb. -mfloat-abi=soft -mfpu=none: nothing may use a floating-point register, the
# compiler included. -mno-unaligned-access: no access the compiler makes is unaligned.
# No tables for unwinding the stack: nothing here reads them.
ARCH_CFLAGS = --target=arm-linux-gnueabi -march=armv7ve -marm -mfloat-abi=soft -mfpu=none -mno-unaligned-access \
              -fno-unwind-tables -fno-asynchronous-unwind-tables

ARCH_QEMU_CPU = cortex-a15
ARCH_LINKER_SCRIPT = adapters/arch/arm_32/linker.ld
include adapters/arch/arm_common/arch.mk
