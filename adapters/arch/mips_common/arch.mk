# The MIPS Malta board, little-endian, its kernel loaded by the emulator: what its CPUs
# share of the build. The machine's own arch.mk includes this file; see the PC's
# (x86_common) for what each variable is.

# clang and LLVM's tools, which make code for every CPU they know.
CC      = clang
LD      = ld.lld -m $(ARCH_LD_EMULATION) -z max-page-size=4096
OBJCOPY = llvm-objcopy

# Code generation, for the kernel and for user programs alike: nothing may use a
# floating-point register, the compiler included; no access it makes is unaligned; code
# that runs where it is linked and calls functions by their addresses, without the table
# of addresses ($gp) that programs of other systems go through; no tables for unwinding.
ARCH_CFLAGS = $(ARCH_SIZE_CFLAGS) -msoft-float -mno-abicalls -G0 -mno-unaligned-access \
              -fno-unwind-tables -fno-asynchronous-unwind-tables

# Kernel sources outside adapters/arch: the board's devices are a PC's.
ARCH_KERNEL_DIRS  = adapters/pc
ARCH_TASK_OBJS    = mmu context
ARCH_MACHINE_OBJS = cpu com1_console clock counter timer i8259 cps devices firmware seed_entropy memory_map \
                    named_boot_volume storage ata_pio boot_tasks machine_syscall exception compiler_support fpu
ARCH_ASM_OBJS     = boot_entry trap_entry
# The built-in user-mode drivers this machine boots with, from adapters/user/drivers.
ARCH_DRIVER_OBJS  = init_task init_malta com1_driver shell_loader console_task
include adapters/arch/arch_common/compiler_support.mk

$(BUILD)/%.o: %.S | $(BUILD)
	$(CC) $(ARCH_CFLAGS) $(ARCH_INC) -MMD -MP -c $< -o $@

# The emulator loads the kernel's ELF file itself, so there is no boot loader of ours: the
# disk holds the shell and the filesystem, where every disk of this system has them.
ARCH_BOOT_PARTS =
ARCH_IMAGE_TOOL = tools/mkdisk_image.py

# The board, without the USB controller of its PC chip, behind which the kernel cannot
# look for a disk, and without a display adapter, which it does not drive.
ARCH_MACHINE = -machine malta -cpu $(ARCH_QEMU_CPU) -m 256M -nic none -vga none -global piix4-isa.has-usb=off

# $(call arch_boot_image,<image>,<filesystem image>): assemble the machine's disk.
arch_boot_image = python3 $(ARCH_IMAGE_TOOL) $(1) $(2) --shell $(BUILD)/shell_disk.bin
# $(call arch_run,<image>): boot the kernel in QEMU with that disk and the console on this
# terminal. The kernel is told which volume to boot from; the Makefile's images carry a
# random ID, so read it back from the image's identity sector (16 bytes at 8 in sector 1).
arch_run = $(ARCH_QEMU) $(ARCH_MACHINE) -smp 1 -nographic -kernel $(BUILD)/kernel.elf \
           -drive file=$(1),format=raw,if=ide,index=0,media=disk \
           -append "boot_vol=$$(od -An -tx1 -j $$((512 + 8)) -N 16 $(1) | tr -d ' \n')"
