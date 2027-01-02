# 64-bit MIPS: what is this CPU's own; the rest is in mips_common.
ARCH_DIRS = adapters/arch/mips_64 adapters/arch/mips_common adapters/arch/arch_common

# Release 6 of the architecture, whose CPUs can keep a page from being executed. The N64
# convention: pointers of 64 bits.
ARCH_SIZE_CFLAGS = --target=mips64el-linux-gnuabi64 -march=mips64r6 -mabi=64
ARCH_LD_EMULATION = elf64ltsmip

ARCH_QEMU     = qemu-system-mips64el
ARCH_QEMU_CPU = I6400
ARCH_LINKER_SCRIPT = adapters/arch/mips_64/linker.ld
include adapters/arch/mips_common/arch.mk
