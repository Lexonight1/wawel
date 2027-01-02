# The ARM virt machine, of either size, entered by the emulator's loader with a device tree:
# what its CPUs share of the build. The machine's own arch.mk includes this file; see the
# PC's (x86_common) for what each variable is.
ARCH_TASK_OBJS    = mmu context
ARCH_MACHINE_OBJS = cpu pl011_console clock timer gic $(VIRT_BOOT_OBJS) \
                    exception fault $(VIRT_OBJS) fpu
ARCH_ASM_OBJS     = boot_entry trap_entry
# The built-in user-mode drivers this machine boots with, from adapters/user/drivers.
ARCH_DRIVER_OBJS  = init_task init_arm_virt pl011_driver $(VIRT_DRIVERS)
ARCH_QEMU    = qemu-system-aarch64
ARCH_MACHINE = -machine virt -cpu $(ARCH_QEMU_CPU) -m 256M

include adapters/arch/arch_common/virt.mk
