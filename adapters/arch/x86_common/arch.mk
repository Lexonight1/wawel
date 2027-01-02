# The PC, booted by a BIOS: what its CPUs share of the build. The machine's own arch.mk
# includes this file. Another family supplies the same variables and functions.

CC      = gcc
LD      = ld
OBJCOPY = objcopy
NASM    = nasm

# Kernel sources outside adapters/arch: the devices a PC shares with other boards.
ARCH_KERNEL_DIRS = adapters/pc

# The machine's kernel objects, from its own folder and the family's. They are linked in two places, where they always were:
# ARCH_TASK_OBJS after core's memory code, ARCH_MACHINE_OBJS after the syscall layer. The
# split has no meaning beyond keeping the kernel binary byte for byte what it was.
ARCH_TASK_OBJS    = mmu context
ARCH_MACHINE_OBJS = cpu gdt exception i8259 timer clock com1_console start memory_map boot_volume boot_tasks devices \
                    machine_syscall acpi smp ata_pio pci ahci ahci_dma fpu
ARCH_ASM_OBJS     = trap_entry ap_trampoline
# The built-in Ring-3 drivers this machine boots with, from adapters/user/drivers.
ARCH_DRIVER_OBJS  = init_task init_pc kbd_driver shell_loader ahci_probe console_task
# The boot loader, and the disk image a BIOS boots: Stage 1, Stage 2, the kernel, the shell
# and the filesystem at the fixed sectors of ports/outbound/exo_config.h.
ARCH_BOOT_PARTS = $(BUILD)/stage1.bin $(BUILD)/stage2.bin
ARCH_IMAGE_TOOL = tools/mkboot_image.py

$(BUILD)/stage1.bin: adapters/boot/stage1.asm adapters/boot/boot.inc adapters/boot/bios_io.inc | $(BUILD)
	$(NASM) -f bin -Iadapters/boot/ $< -o $@

$(BUILD)/stage2.bin: adapters/boot/stage2.asm adapters/boot/boot.inc adapters/boot/bios_io.inc | $(BUILD)
	$(NASM) -f bin -Iadapters/boot/ -DX86_BITS=$(or $(ARCH_BITS),64) $< -o $@

# $(call arch_boot_image,<image>,<filesystem image>): assemble a bootable disk image.
arch_boot_image = python3 $(ARCH_IMAGE_TOOL) $(1) $(2) --build $(BUILD)
