# What QEMU's virt machines share of the build, whatever their CPU: they describe
# themselves with a device tree, their disk, keyboard and display are virtio devices, and
# something else loads the kernel. The family's or the machine's arch.mk includes this
# file and says ARCH_QEMU and ARCH_MACHINE, the emulator and its options.

# Kernel sources outside adapters/arch: the virtio drivers.
ARCH_KERNEL_DIRS = adapters/virtio
# What the boot takes from the tree, and what else such a machine has in the kernel.
VIRT_BOOT_OBJS = tree_chosen seed_entropy tree_memory_map named_boot_volume tree_storage tree_devices
VIRT_OBJS      = boot_tasks tree_syscall fdt virtio_blk compiler_support virtio_task_queue virtio_task_queue_syscall
VIRT_DRIVERS   = virtio_kbd_driver virtio_gpu_driver shell_loader console_task
include adapters/arch/arch_common/compiler_support.mk

$(BUILD)/%.o: %.S | $(BUILD)
	$(CC) $(ARCH_CFLAGS) $(ARCH_INC) -MMD -MP -c $< -o $@

# The firmware or the emulator loads the kernel's ELF file itself, so there is no boot loader of ours: the
# disk holds the shell and the filesystem, where every disk of this system has them.
ARCH_BOOT_PARTS =
ARCH_IMAGE_TOOL = tools/mkdisk_image.py

# $(call arch_boot_image,<image>,<filesystem image>): assemble the machine's disk.
arch_boot_image = python3 $(ARCH_IMAGE_TOOL) $(1) $(2) --shell $(BUILD)/shell_disk.bin
# $(call arch_run,<image>): boot the kernel in QEMU with that disk and the console on this
# terminal. The kernel is told which volume to boot from; the Makefile's images carry a
# random ID, so read it back from the image's identity sector (16 bytes at 8 in sector 1).
arch_run = $(ARCH_QEMU) $(ARCH_MACHINE) -smp 1 -nographic \
           -global virtio-mmio.force-legacy=false -kernel $(BUILD)/kernel.elf \
           -drive file=$(1),format=raw,if=none,id=disk0 -device virtio-blk-device,drive=disk0 \
           -append "boot_vol=$$(od -An -tx1 -j $$((512 + 8)) -N 16 $(1) | tr -d ' \n')"
