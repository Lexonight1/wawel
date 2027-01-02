ARCH   ?= x86_64
# Where everything is built: build/ for the PC, which the test suites name, and a
# directory of its own under it for any other architecture, so that two architectures'
# objects never meet.
BUILD   = build$(if $(filter-out x86_64,$(ARCH)),/$(ARCH))
MAKEFLAGS += -j4
.DEFAULT_GOAL := all

# The architecture: its toolchain and code-generation flags, its kernel objects, its
# linker script, and how its bootable image is made and run. ARCH_DIRS is where its files
# are: the machine's own folder, its family's (<family>_common) and, where the machine
# uses it, arch_common. Each keeps its headers in include/.
include adapters/arch/$(ARCH)/arch.mk
ARCH_INC = $(addprefix -I,$(wildcard $(addsuffix /include,$(ARCH_DIRS))))

# Two things are said to GCC and to clang in different words: that the loop of a memset() is
# not to be made a call of memset(), and that a cast may not raise alignment. clang needs no
# word for the first beside -fno-builtin, and its plain warning for the second is the strict
# one. check-cast-align tries the second on every build.
COMPILER_CFLAGS = $(if $(findstring clang,$(CC)),-Werror=cast-align,\
                  -fno-tree-loop-distribute-patterns -Werror=cast-align -Wcast-align=strict)

CFLAGS  = $(ARCH_CFLAGS) -ffreestanding -fno-builtin \
          -nostdlib -fno-pic -fno-pie -fstack-protector-strong \
          -Wall -Wextra $(strip $(COMPILER_CFLAGS)) \
          -Werror=int-to-pointer-cast -Werror=pointer-to-int-cast -Os -MMD -MP \
          -Icore -Icore/cap -Icore/mm -Icore/sched \
          -Iports -Iports/inbound -Iports/outbound \
          -Iadapters $(ARCH_INC) \
          -Iadapters/user/sdk -Iadapters/user/drivers $(EXTRA_CFLAGS)

# The kernel's objects, in link order. Code that runs once, at boot, goes after the code
# every syscall runs: first_task.o in the middle of the syscall sources moved all that
# followed it by 333 bytes, 13 off a 16-byte boundary, and a synchronous IPC round trip
# at one CPU cost 2% more (measured against main on 2026-12-27, 24 boots a side).
# And nothing that is not on a syscall's path goes in front of it: main, stack_chk and
# console were the first three objects until the console log put 14 bytes into console.o,
# which moved every function after it and cost the doorbell round trip 2.8% (same day,
# same measure). They are behind the machine's objects now, and the list begins with the
# hot code; kmain() alone is still in front of it, as the image's first bytes.
# $(BUILD)/<name>.o comes from <name>.c in one of
# KERNEL_DIRS, from <name>.S in one of ARCH_DIRS, or from adapters/user/drivers
# for the built-in Ring-3 drivers. A name may be used once across all of them: a second
# file of the same name would replace the first one's object. check-unique-objects, which
# the kernel link depends on, refuses such a tree.
KERNEL_DIRS = kernel core/block core/cap core/console core/mm core/sched core/smp core/trace \
              ports/inbound $(ARCH_DIRS) $(ARCH_KERNEL_DIRS)
KERNEL_OBJS = $(addprefix $(BUILD)/,$(addsuffix .o, \
              cap block pmm $(ARCH_TASK_OBJS) \
              sched mailbox kernel_lock syscall trap_policy syscall_mem syscall_ipc syscall_notify syscall_sync syscall_io syscall_block_async \
              $(ARCH_MACHINE_OBJS) \
              first_task trace main stack_chk console console_log \
              $(ARCH_DRIVER_OBJS)))

ASM_OBJS     = $(addprefix $(BUILD)/,$(addsuffix .o,$(ARCH_ASM_OBJS)))
SHELL_OBJS   = $(BUILD)/shell_main.o $(BUILD)/shell_vga.o $(BUILD)/shell_fs_read.o \
               $(BUILD)/shell_fs_write.o $(BUILD)/shell_sys.o $(BUILD)/shell_ipc.o
SHELL_CFLAGS = $(CFLAGS) -Os -ffunction-sections -fdata-sections
# Built-in Ring-3 drivers: no canary state, no writable globals (see the linker script).
DRIVER_CFLAGS = $(CFLAGS) -fno-stack-protector -DEXO_BUILTIN_DRIVER

USER_APPS    = hello spinner pong ns fs_server fs_router
USER_OBJS    = $(addprefix $(BUILD)/user_,$(addsuffix .o,$(USER_APPS)))
USER_ELFS    = $(addprefix $(BUILD)/,$(addsuffix .elf,$(USER_APPS)))

all: $(BUILD)/os.img

# The compiler, the flags and the linker a Ring-3 program is built with, one per line:
# for tests that build a program of their own (tests/qemu_board.py).
.PHONY: print-user-toolchain
print-user-toolchain:
	@echo $(CC)
	@echo $(filter-out -MMD -MP,$(SHELL_CFLAGS))
	@echo $(LD)
	@echo $(ARCH_USER_LIBS)

$(BUILD):
	mkdir -p $(BUILD)

.PHONY: force_cflags test-pci-cap test-ahci-probe test-ahci-dma test-block test-block-cq test-block-async test-boot-image test-fs-bench test-boot-qemu test-cap-id test-cap-account test-dma-pin test-mmu test-pmm test-memory-map test-entropy test-virtio-blk test-virtio-task-queue test-riscv-mmu test-riscv-syscall-frame test-arm-mmu test-arm-syscall-frame test-mips-mmu test-mips-syscall-frame test-mips-count test-mips-firmware test-mips-storage test-mips-devices test-riscv-memory-map test-fdt test-spawn test-compiler-support test-tsc test-acpi test-syscall-frame test-arch-template test-fs-ring test-console-ring test-console-log test-console-text test-console-switch test-ring-races test-fs-router-pool test-fs-server-async test-fs-server-blocks test-fs-power-loss test-pbkdf2 test-sign-in test-driver-supervise test-ns test-ipc-sender test-notification test-sync-ipc test-sched-io test-sched-slices test-sched-fpu test-x86-fpu test-x86-context test-x86-32 test-x86-trap-entry test-sched-family test-syscall-io test-syscall-enter test-trap-policy test-exofs-shards test-sharded-img fuzz-spawn fuzz-exofs-mount fuzz-syscall dev-image run-dev
force_cflags:

# Host tests: Linux programs built from the kernel's own sources.
# $(call host_test,<program>,<flags and sources>[,<arguments>]) builds $(BUILD)/<program>
# and runs it. A directory of stub headers that shadows a port goes in the flags, which
# come before HOST_INC on the command line.
# make test-<name> SANITIZE=1 builds the same test with AddressSanitizer and
# UndefinedBehaviorSanitizer, and the first report ends the test.
HOST_SANITIZE = -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g
# make test-<name> BITS=32 builds it as a program of 32 bits, which is how the shared code
# is tried in the width of a 32-bit machine: tests/machine_32 has the two headers that
# stand in for such a machine. The host needs the 32-bit C library, and for SANITIZE=1
# beside it the 32-bit sanitizer libraries.
HOST_32  = $(filter 32,$(BITS))
MACHINE_32 = -Itests/machine_32
HOST_CC  = $(CC) -std=c11 -Wall -Wextra $(if $(HOST_32),-m32 $(MACHINE_32)) $(if $(SANITIZE),$(HOST_SANITIZE))
HOST_INC = -Icore -Icore/cap -Icore/mm -Icore/sched -Iports -Iports/inbound \
           -Iports/outbound -Iadapters $(ARCH_INC) -Iadapters/arch/arch_common/include -Iadapters/user/sdk
HOST_GC  = -ffunction-sections -fdata-sections -Wl,--gc-sections
SYNC_STUBS = -Itests/sync_stubs
# Where tests/memory_map_test.c expects the kernel image to be.
KERNEL_AT = -no-pie -Wl,--defsym=_kernel_start=0x200000 -Wl,--defsym=_kernel_end=0x215000
define host_test
$(HOST_CC) $(2) $(HOST_INC) -o $(BUILD)/$(1)
$(BUILD)/$(1) $(3)
endef

test-ahci-probe: | $(BUILD)
	$(call host_test,ahci_probe_test,-include tests/ahci_probe_stubs.h tests/ahci_probe_test.c adapters/arch/x86_common/ahci.c)

test-pci-cap: | $(BUILD)
	$(call host_test,pci_cap_test,-DEXO_PCI_UNIT_TEST $(HOST_GC) tests/pci_cap_test.c adapters/arch/x86_common/pci.c)

test-block-cq: | $(BUILD)
	$(call host_test,block_cq_test,tests/block_cq_test.c)

test-block-async: | $(BUILD)
	$(call host_test,block_async_test,$(HOST_GC) $(SYNC_STUBS) tests/block_async_test.c)

test-ahci-dma: | $(BUILD)
	$(call host_test,ahci_dma_test,-fno-pie -no-pie $(HOST_GC) tests/ahci_dma_test.c)
	$(call host_test,ahci_irq_test,-fno-pie -no-pie $(HOST_GC) tests/ahci_irq_test.c)

test-block: | $(BUILD)
	$(call host_test,block_test,tests/block_test.c core/block/block.c adapters/arch/x86_common/boot_volume.c)
	$(call host_test,block_override_test,-DEXO_ALLOW_UNINSPECTABLE_DISK tests/block_test.c core/block/block.c adapters/arch/x86_common/boot_volume.c)

test-boot-image:
	PYTHONDONTWRITEBYTECODE=1 python3 tests/boot_image_test.py

test-fs-bench:
	PYTHONDONTWRITEBYTECODE=1 python3 tests/fs_bench_test.py

test-boot-qemu: $(BUILD)/os.img
	PYTHONDONTWRITEBYTECODE=1 python3 tests/boot_load_qemu.py

test-cap-id: | $(BUILD)
	$(call host_test,cap_id_test,-O2 tests/cap_id_test.c)

test-cap-account: | $(BUILD)
	$(call host_test,cap_account_test,tests/cap_account_test.c core/cap/cap.c)

test-dma-pin: | $(BUILD)
	$(call host_test,dma_pin_test,tests/dma_pin_test.c core/cap/cap.c)
	$(call host_test,dma_pin_range_test,tests/dma_pin_range_test.c core/cap/cap.c)

# The PC's page tables: the 64-bit CPU's, then, as a program of 32 bits, the 32-bit one's.
X86_32_TEST = -m32 -Iadapters/arch/x86_32/include
test-mmu: | $(BUILD)
	$(call host_test,x86_32_mmu_test,$(X86_32_TEST) -include tests/x86_32_mmu_host_stubs.h tests/x86_32_mmu_test.c)
	$(call host_test,mmu_highhalf_test,-include tests/mmu_host_stubs.h tests/mmu_highhalf_test.c adapters/arch/x86_64/mmu.c)

# The frame allocator with the PC's RAM window, then with RAM that starts at 2 GiB.
test-pmm: | $(BUILD)
	$(call host_test,pmm_test,tests/pmm_test.c)
	$(call host_test,pmm_high_test,-Itests/pmm_high tests/pmm_test.c)

# The PC's memory map as the frame allocator is given it.
test-memory-map: | $(BUILD)
	$(call host_test,memory_map_test,$(KERNEL_AT) tests/memory_map_test.c adapters/arch/x86_common/memory_map.c)

# The kernel's entropy pool and the keyed function in front of it.
test-entropy: | $(BUILD)
	$(call host_test,entropy_test,tests/entropy_test.c)

# The virtio block driver against a model of the device.
test-virtio-blk: | $(BUILD)
	$(call host_test,virtio_blk_test,-fno-pie -no-pie tests/virtio_blk_test.c)

# The kernel's side of a virtio device that a task drives, against a model of the device
# and of the task's memory.
test-virtio-task-queue: | $(BUILD)
	$(call host_test,virtio_task_queue_test,tests/virtio_task_queue_test.c)
	$(call host_test,virtio_task_queue_syscall_test,$(SYNC_STUBS) tests/virtio_task_queue_syscall_test.c)

# The virtio keyboard driver's device logic, and the virtqueue helper under it, against
# a model of the device.
test-virtio-kbd: | $(BUILD)
	$(call host_test,virtio_kbd_test,tests/virtio_kbd_test.c)

# The virtio GPU driver's device logic against a model of the device: what the screen
# shows, pixel by pixel, against the test's own drawing of the text cells.
test-virtio-gpu: | $(BUILD)
	$(call host_test,virtio_gpu_test,tests/virtio_gpu_test.c)

# The RISC-V page tables, with the register and the TLB flushes replaced: the 64-bit
# CPU's, then, as a program of 32 bits, the 32-bit one's.
RISCV_MMU_TEST = -Iadapters/arch/riscv_common/include -include tests/riscv_mmu_host_stubs.h tests/riscv_mmu_test.c
test-riscv-mmu: | $(BUILD)
	$(if $(HOST_32),$(error test-riscv-mmu builds both sizes by itself: run it without BITS=32))
	$(call host_test,riscv_mmu_test,-Iadapters/arch/riscv_64/include $(RISCV_MMU_TEST))
	$(call host_test,riscv_32_mmu_test,-m32 -Iadapters/arch/riscv_32/include $(RISCV_MMU_TEST))

# Which saved register a syscall's number, arguments and results are in, in both sizes.
RISCV_FRAME_TEST = -Iadapters/arch/riscv_common/include tests/riscv_syscall_frame_test.c
test-riscv-syscall-frame: | $(BUILD)
	$(if $(HOST_32),$(error test-riscv-syscall-frame builds both sizes by itself: run it without BITS=32))
	$(call host_test,riscv_syscall_frame_test,-Iadapters/arch/riscv_64/include $(RISCV_FRAME_TEST))
	$(call host_test,riscv_32_syscall_frame_test,-m32 -Iadapters/arch/riscv_32/include $(RISCV_FRAME_TEST))

# The ARM page tables, with the register, the TLB flushes and where a frame is reached
# replaced: the 64-bit CPU's, then, as a program of 32 bits, the 32-bit one's.
ARM_MMU_TEST = -Iadapters/arch/arm_common/include -include tests/arm_mmu_host_stubs.h tests/arm_mmu_test.c
test-arm-mmu: | $(BUILD)
	$(if $(HOST_32),$(error test-arm-mmu builds both sizes by itself: run it without BITS=32))
	$(call host_test,arm_mmu_test,-Iadapters/arch/arm_64/include $(ARM_MMU_TEST))
	$(call host_test,arm_32_mmu_test,-m32 -Iadapters/arch/arm_32/include $(ARM_MMU_TEST))

# Which saved register a syscall's number, arguments and results are in, in both sizes.
test-arm-syscall-frame: | $(BUILD)
	$(if $(HOST_32),$(error test-arm-syscall-frame builds both sizes by itself: run it without BITS=32))
	$(call host_test,arm_syscall_frame_test,-Iadapters/arch/arm_64/include tests/arm_syscall_frame_test.c)
	$(call host_test,arm_32_syscall_frame_test,-m32 -Iadapters/arch/arm_32/include tests/arm_syscall_frame_test.c)

# The MIPS page tables, one source for both sizes of CPU, with RAM, the register and the
# flushes replaced; and what the entry code makes of an entry.
MIPS_TEST = -Iadapters/arch/mips_64/include -Iadapters/arch/mips_common/include
test-mips-mmu: | $(BUILD)
	$(call host_test,mips_mmu_test,$(MIPS_TEST) -include tests/mips_mmu_host_stubs.h tests/mips_mmu_test.c)

# Which saved register a syscall's number, arguments and results are in.
test-mips-syscall-frame: | $(BUILD)
	$(call host_test,mips_syscall_frame_test,$(MIPS_TEST) tests/mips_syscall_frame_test.c)

# The 64-bit count made of a counter of 32 bits, on several CPUs.
test-mips-count: | $(BUILD)
	$(call host_test,mips_count_test,-pthread tests/mips_count_test.c)

# What the board's firmware hands over: its tables of strings, good and bad.
test-mips-firmware: | $(BUILD)
	$(call host_test,mips_firmware_test,$(MIPS_TEST) $(KERNEL_AT) tests/mips_firmware_test.c adapters/arch/arch_common/named_boot_volume.c adapters/arch/arch_common/seed_entropy.c,none short long text good)

# Which disk controllers on the board's PCI bus end the boot, and which one is used.
test-mips-storage: | $(BUILD)
	$(call host_test,mips_storage_test,$(MIPS_TEST) tests/mips_storage_test.c)

# The board's interrupt controllers and the receiver of its serial port, with a driver that
# runs a step at a time while bytes arrive.
test-mips-devices: | $(BUILD)
	$(call host_test,mips_devices_test,-Iadapters/arch/mips_common/include tests/mips_devices_test.c)

# The RISC-V machine's memory map as the frame allocator is given it, from a device tree.
test-riscv-memory-map: | $(BUILD)
	$(call host_test,riscv_memory_map_test,-Iadapters/arch/riscv_common/include $(KERNEL_AT) tests/riscv_memory_map_test.c adapters/arch/arch_common/tree_memory_map.c)

# What a device-tree machine makes of its virtio transports: the kernel's disks and the
# devices for tasks, against a model of the transports.
test-tree-devices: | $(BUILD)
	$(call host_test,tree_devices_test,tests/tree_devices_test.c)

# The device-tree reader, on a tree built by the test and then damaged.
test-fdt: | $(BUILD)
	$(call host_test,fdt_test,tests/fdt_test.c)

# The program loader with the PC's programs, and with those of a machine of 32 bits.
test-spawn: | $(BUILD)
	$(call host_test,spawn_test,tests/spawn_test.c)
	$(call host_test,spawn_32_test,$(MACHINE_32) tests/spawn_test.c)

# 64-bit arithmetic as a CPU of 32 bits does it, against this host's.
test-compiler-support: | $(BUILD)
	$(call host_test,compiler_support_test,-O1 tests/compiler_support_test.c)

test-fs-ring: | $(BUILD)
	$(call host_test,fs_ring_test,tests/fs_ring_test.c)

test-console-ring: | $(BUILD)
	$(call host_test,console_ring_test,tests/console_ring_test.c)

# Each shared-memory ring's two ends on two threads, under ThreadSanitizer: it reports an
# index or a handshake field shared without an atomic operation, and an index published
# or read with too weak an ordering. Built with clang, whose sanitizer runtime is the
# one installed here.
test-ring-races: | $(BUILD)
	$(if $(HOST_32),$(error ThreadSanitizer has no programs of 32 bits: run test-ring-races without BITS=32))
	clang -std=c11 -Wall -Wextra -g -O1 -fsanitize=thread -pthread tests/ring_race_test.c core/console/console_log.c $(HOST_INC) -o $(BUILD)/ring_race_test
	$(BUILD)/ring_race_test

test-fs-server-async: | $(BUILD)
	mkdir -p $(BUILD)/fs_server_async && printf alpha > $(BUILD)/fs_server_async/a.txt && printf bravo > $(BUILD)/fs_server_async/b.txt
	python3 tools/mkfs_exo.py $(BUILD)/fs_server_async/fs.img ports/outbound/exo_config.h adapters/user/readme.txt $(BUILD)/fs_server_async/a.txt $(BUILD)/fs_server_async/b.txt > /dev/null
	$(call host_test,fs_server_async_test,tests/fs_server_async_test.c,$(BUILD)/fs_server_async/fs.img)

# A worker of one shard of eight, which is small enough to be filled, and one on a disk of
# the format before, which is only read.
test-fs-server-blocks: | $(BUILD)
	mkdir -p $(BUILD)/fs_server_blocks && head -c 9000 adapters/user/apps/fs_server.c > $(BUILD)/fs_server_blocks/long.txt
	python3 tools/mkfs_exo.py --shards 8 $(BUILD)/fs_server_blocks/fs.img ports/outbound/exo_config.h adapters/user/readme.txt > /dev/null
	python3 tools/mkfs_exo.py --format 3 $(BUILD)/fs_server_blocks/old.img ports/outbound/exo_config.h adapters/user/readme.txt $(BUILD)/fs_server_blocks/long.txt > /dev/null
	$(call host_test,fs_server_blocks_test,tests/fs_server_blocks_test.c,$(BUILD)/fs_server_blocks/fs.img $(BUILD)/fs_server_blocks/old.img $(BUILD)/fs_server_blocks/long.txt)

test-fs-power-loss: | $(BUILD)
	mkdir -p $(BUILD)/fs_power_loss && for f in a b d e f g; do printf "file $$f" > $(BUILD)/fs_power_loss/$$f.txt; done
	python3 tools/mkfs_exo.py $(BUILD)/fs_power_loss/fs.img ports/outbound/exo_config.h adapters/user/readme.txt $(foreach f,a b d e f g,$(BUILD)/fs_power_loss/$(f).txt) > /dev/null
	$(call host_test,fs_power_loss_test,tests/fs_power_loss_test.c,$(BUILD)/fs_power_loss/fs.img)

test-tsc: | $(BUILD)
	$(call host_test,tsc_test,tests/tsc_test.c)

test-acpi: | $(BUILD)
	$(call host_test,acpi_test,tests/acpi_test.c adapters/arch/x86_common/acpi.c)

test-syscall-frame: | $(BUILD)
	$(call host_test,syscall_frame_test,tests/syscall_frame_test.c)

# The template for a new CPU: made into one, blanks out, built in both sizes.
test-arch-template:
	python3 tests/arch_template_test.py

test-fs-router-pool: | $(BUILD)
	$(call host_test,fs_router_pool_test,tests/fs_router_pool_test.c)

test-pbkdf2: | $(BUILD)
	$(call host_test,pbkdf2_test,-O2 tests/pbkdf2_test.c)

# The two images are the image tool's own: what it writes is what the test reads.
test-sign-in: | $(BUILD)
	python3 tools/mkfs_exo.py --root-password wawel --root-salt 000102030405060708090a0b0c0d0e0f $(BUILD)/sign_in_account.img ports/outbound/exo_config.h adapters/user/readme.txt > /dev/null
	python3 tools/mkfs_exo.py $(BUILD)/sign_in_none.img ports/outbound/exo_config.h adapters/user/readme.txt > /dev/null
	$(call host_test,sign_in_test,-O2 tests/sign_in_test.c,$(BUILD)/sign_in_account.img $(BUILD)/sign_in_none.img)

test-driver-supervise: | $(BUILD)
	$(call host_test,driver_supervise_test,tests/driver_supervise_test.c)

test-ns: | $(BUILD)
	$(call host_test,ns_test,tests/ns_test.c)

test-ipc-sender: | $(BUILD)
	$(call host_test,ipc_sender_test,tests/ipc_sender_test.c ports/inbound/syscall_ipc.c)

test-notification: | $(BUILD)
	$(call host_test,notification_test,$(SYNC_STUBS) tests/notification_test.c ports/inbound/syscall_notify.c)

test-sync-ipc: | $(BUILD)
	$(call host_test,sync_ipc_test,$(SYNC_STUBS) tests/sync_ipc_test.c ports/inbound/syscall_sync.c)

test-sched-io: | $(BUILD)
	$(call host_test,sched_io_test,$(HOST_GC) tests/sched_io_test.c)

# The flight recorder's ring (a build with -DEXO_TRACE has it; the test defines the flag).
test-trace: | $(BUILD)
	$(call host_test,trace_test,tests/trace_test.c)

test-console-log: | $(BUILD)
	$(call host_test,console_log_test,tests/console_log_test.c)

test-console-text: | $(BUILD)
	$(call host_test,console_text_test,tests/console_text_test.c)

test-console-switch: | $(BUILD)
	$(call host_test,console_switch_test,tests/console_switch_test.c)

test-sched-slices: | $(BUILD)
	$(call host_test,sched_slices_test,$(HOST_GC) tests/sched_slices_test.c core/cap/cap.c)

test-sched-fpu: | $(BUILD)
	$(call host_test,sched_fpu_test,$(HOST_GC) tests/sched_fpu_test.c core/cap/cap.c)

# The PC's floating-point registers themselves, this host's, in both sizes: the switch is
# stubbed.
X86_FPU_TEST = -mgeneral-regs-only -include tests/x86_fpu_host_stubs.h tests/x86_fpu_test.c
test-x86-fpu: | $(BUILD)
	$(if $(HOST_32),$(error test-x86-fpu builds both sizes by itself: run it without BITS=32))
	$(call host_test,x86_fpu_test,$(X86_FPU_TEST))
	$(call host_test,x86_32_fpu_test,$(X86_32_TEST) $(X86_FPU_TEST))

# What a task of the PC begins with, in both sizes.
test-x86-context: | $(BUILD)
	$(if $(HOST_32),$(error test-x86-context builds both sizes by itself: run it without BITS=32))
	$(call host_test,x86_context_test,tests/x86_context_test.c)
	$(call host_test,x86_32_context_test,$(X86_32_TEST) tests/x86_32_context_test.c)

# The PC's trap entry itself, in both sizes: $(call trap_entry_object,<size>,<program>).
trap_entry_object = $(NASM) -f elf$(1) -DX86_BITS=$(1) adapters/arch/x86_$(1)/trap_entry.S -o $(BUILD)/$(2)_entry.o
test-x86-trap-entry: | $(BUILD)
	$(if $(HOST_32),$(error test-x86-trap-entry builds both sizes by itself: run it without BITS=32))
	$(call trap_entry_object,64,x86_trap_entry_test)
	$(call host_test,x86_trap_entry_test,-no-pie -z noexecstack tests/x86_trap_entry_test.c $(BUILD)/x86_trap_entry_test_entry.o)
	$(call trap_entry_object,32,x86_32_trap_entry_test)
	$(call host_test,x86_32_trap_entry_test,$(X86_32_TEST) -no-pie -z noexecstack tests/x86_trap_entry_test.c $(BUILD)/x86_32_trap_entry_test_entry.o)

# The 32-bit PC's syscall convention, the program's half against the kernel's, and its
# segment descriptors.
test-x86-32: | $(BUILD)
	$(call host_test,x86_32_syscall_test,-O2 $(X86_32_TEST) tests/x86_32_syscall_test.c)
	$(call host_test,x86_32_gdt_test,$(X86_32_TEST) -include tests/x86_32_gdt_host_stubs.h tests/x86_32_gdt_test.c)

test-sched-family: | $(BUILD)
	$(call host_test,sched_family_test,$(HOST_GC) tests/sched_family_test.c core/cap/cap.c)

test-syscall-io: | $(BUILD)
	$(call host_test,syscall_io_test,$(HOST_GC) $(SYNC_STUBS) tests/syscall_io_test.c)

test-syscall-enter: | $(BUILD)
	$(call host_test,syscall_enter_test,tests/syscall_enter_test.c)

test-trap-policy: | $(BUILD)
	$(call host_test,trap_policy_test,tests/trap_policy_test.c)

test-exofs-shards: | $(BUILD)
	$(call host_test,exofs_shards_test,tests/exofs_shards_test.c)
	python3 tests/mkfs_shards_test.py

# Fuzz targets: make fuzz-<name> [FUZZ_SECONDS=<n>] runs tests/fuzz/<name>_fuzz.c under
# clang's libFuzzer with both sanitizers for that long and fails on the first report,
# leaving the input that caused it in $(BUILD)/fuzz/<name>/. The same file built with
# -DFUZZ_SEED is the program that writes the seeds a run starts from. What a run finds
# worth keeping stays in $(BUILD)/fuzz/<name>/corpus, and the next run starts from that too.
# $(call fuzz,<name>,<the seed program's arguments after the seed directory>,
#        <libFuzzer options>,<files to add to the seeds>,<compiler flags>)
FUZZ_CC      = clang -std=c11 -Wall -Wextra -g -O2 -fsanitize=address,undefined -fno-sanitize-recover=all
FUZZ_SECONDS = 60
define fuzz
rm -rf $(BUILD)/fuzz/$(1)/seeds && mkdir -p $(BUILD)/fuzz/$(1)/seeds $(BUILD)/fuzz/$(1)/corpus
$(FUZZ_CC) $(5) -DFUZZ_SEED tests/fuzz/$(1)_fuzz.c $(HOST_INC) -o $(BUILD)/fuzz/$(1)/write_seeds
$(BUILD)/fuzz/$(1)/write_seeds $(BUILD)/fuzz/$(1)/seeds $(2)
$(if $(4),cp $(4) $(BUILD)/fuzz/$(1)/seeds)
$(FUZZ_CC) $(5) -fsanitize=fuzzer tests/fuzz/$(1)_fuzz.c $(HOST_INC) -o $(BUILD)/fuzz/$(1)/fuzz
$(BUILD)/fuzz/$(1)/fuzz -max_total_time=$(FUZZ_SECONDS) -artifact_prefix=$(BUILD)/fuzz/$(1)/ $(3) $(BUILD)/fuzz/$(1)/corpus $(BUILD)/fuzz/$(1)/seeds
endef

# Any bytes as a program to spawn: a minimal image and the built programs as seeds, and
# a dictionary of the address map's boundaries. With BITS=32 the images are those of a
# machine of 32 bits, and the minimal one is the only seed.
fuzz-spawn: $(USER_ELFS) $(BUILD)/shell.elf
	$(call fuzz,spawn,$(BUILD)/fuzz/spawn/dictionary,-dict=$(BUILD)/fuzz/spawn/dictionary,$(if $(HOST_32),,$(USER_ELFS) $(BUILD)/shell.elf),$(if $(HOST_32),$(MACHINE_32)))

# Any bytes as the metadata sectors of a filesystem to mount: one seed per format and
# shard count.
fuzz-exofs-mount:
	$(call fuzz,exofs_mount)

# Any bytes as what a handful of tasks do: the kernel's whole syscall layer, with memory,
# page tables and two CPUs stood in for. The seeds are short lives of the first task.
fuzz-syscall:
	$(call fuzz,syscall,,-max_len=2048,,$(SYNC_STUBS))

# What the objects were built with, the linker and its options included: a program linked
# another way is not relinked for that alone, but one whose objects are rebuilt is. (On
# 2026-12-27 a page size given to the ARM linker left programs standing that had been
# linked without it, too large for the filesystem.)
$(BUILD)/.cflags: force_cflags | $(BUILD)
	@printf '%s\n%s\n%s\n' "$(CFLAGS)" "$(SHELL_CFLAGS)" "$(LD)" | cmp -s - $@ || printf '%s\n%s\n%s\n' "$(CFLAGS)" "$(SHELL_CFLAGS)" "$(LD)" > $@

$(KERNEL_OBJS) $(SHELL_OBJS) $(USER_OBJS): $(BUILD)/.cflags
$(SHELL_OBJS) $(USER_OBJS): adapters/user/sdk/exo_util.h ports/outbound/exo_config.h

# --- Kernel objects ---
vpath %.c $(KERNEL_DIRS)
vpath %.S $(ARCH_DIRS)
# The canary code cannot itself be guarded by the canary.
CFLAGS_stack_chk = -fno-stack-protector

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) $(CFLAGS_$*) -c $< -o $@

# ARCH_DRIVER_FINISH is what a machine does to a driver's object once it is compiled.
$(BUILD)/%.o: adapters/user/drivers/%.c | $(BUILD)
	$(CC) $(DRIVER_CFLAGS) -c $< -o $@
	$(ARCH_DRIVER_FINISH)

# --- Kernel Binary ---
KERNEL_SOURCES = $(wildcard $(addsuffix /*.c,$(KERNEL_DIRS)) $(addsuffix /*.S,$(ARCH_DIRS)) \
                 adapters/user/drivers/*.c)
DUPLICATE_OBJECTS = $(strip $(foreach name,$(sort $(basename $(notdir $(KERNEL_SOURCES)))), \
                    $(if $(word 2,$(filter %/$(name).c %/$(name).S,$(KERNEL_SOURCES))),$(name))))

.PHONY: check-unique-objects
check-unique-objects:
	@if [ -n "$(DUPLICATE_OBJECTS)" ]; then \
		echo "ERROR: more than one kernel source file is named: $(DUPLICATE_OBJECTS)"; exit 1; fi

# The built-in drivers are linked into the kernel and run from the part of it that tasks
# may execute. A call from one of them to anything else in the kernel links without a
# word and faults when it is made, and the compiler makes such calls of its own accord
# (memset() and memcpy() for a structure it clears or copies). So what the driver objects
# leave undefined must be defined among themselves: tools/check_driver_symbols.py refuses
# the link otherwise.
DRIVER_OBJS = $(addprefix $(BUILD)/,$(addsuffix .o,$(ARCH_DRIVER_OBJS)))
NM          = $(patsubst %objcopy,%nm,$(OBJCOPY))

# A cast that raises alignment is refused (-Werror=cast-align -Wcast-align=strict in
# CFLAGS): what it points at may not lie where the type must, and on a machine that
# insists on alignment that is a fault at run time. The two flags only work in that
# order. Written the other way round, the first asks for the strict check and the second,
# which implies the plain one, puts it back: on a PC, where the plain check never fires,
# the build then accepts every such cast without a word (found 2026-12-27 by trying it).
# So the check is itself checked on every build: the compiler must refuse the probe, and
# for that reason.
.PHONY: check-cast-align
check-cast-align:
	@$(CC) $(filter-out -MMD -MP,$(CFLAGS)) -fsyntax-only tools/cast_align_probe.c 2>&1 | \
		grep -q "error: cast .*increases required alignment" || { \
		echo "ERROR: $(CC) accepts a cast that raises alignment (tools/cast_align_probe.c):"; \
		echo "       the flags in CFLAGS do not do what they are there for"; exit 1; }

.PHONY: check-driver-symbols
check-driver-symbols: $(DRIVER_OBJS)
	@python3 tools/check_driver_symbols.py $(NM) $(DRIVER_OBJS)

# Every kernel source file is compiled with the one include path above, the
# architecture's folders and the user programs' among it, so the compiler accepts a
# file of core/ that includes a machine header. tools/check_dependencies.py reads the
# #include lines of core/, ports/ and kernel/, finds each file as the compiler would with
# these directories, and refuses a build in which an inner layer reaches outward.
.PHONY: check-dependencies
check-dependencies:
	@python3 tools/check_dependencies.py $(patsubst -I%,%,$(filter -I%,$(CFLAGS)))

# Order-only: the checks run on every build without forcing a relink. The makefiles
# are prerequisites because the order of the objects is theirs: the same objects in
# another order are another kernel, and nothing else would say so.
$(BUILD)/kernel.elf: $(KERNEL_OBJS) $(ASM_OBJS) $(ARCH_LINKER_SCRIPT) $(wildcard $(addsuffix /kernel.ld,$(ARCH_DIRS))) $(filter Makefile %.mk,$(MAKEFILE_LIST)) | check-unique-objects check-driver-symbols check-cast-align check-dependencies
	$(LD) -z noexecstack -T $(ARCH_LINKER_SCRIPT) $(KERNEL_OBJS) $(ASM_OBJS) -o $@

$(BUILD)/kernel.bin: $(BUILD)/kernel.elf Makefile
	$(OBJCOPY) -O binary $< $@
	@sz=$$(wc -c < $@); \
	if [ "$$sz" -eq 0 ] || [ "$$sz" -gt 524288 ]; then \
		echo "ERROR: $@ ($$sz bytes) must be between 1 and 524288 bytes!"; \
		rm -f $@; \
		exit 1; \
	fi

# --- Ring-3 Shell & Apps ---
$(BUILD)/shell_%.o: adapters/user/shell/%.c | $(BUILD)
	$(CC) $(SHELL_CFLAGS) -c $< -o $@

# ARCH_USER_LIBS, from the machine's arch.mk, is what it links into every Ring-3 program
# besides the program's own objects: the functions its compiler calls of its own accord.
$(BUILD)/shell.elf: $(SHELL_OBJS) $(ARCH_USER_LIBS) adapters/user/user.ld
	$(LD) -s --gc-sections -z noexecstack -T adapters/user/user.ld $(SHELL_OBJS) $(ARCH_USER_LIBS) -o $@
	@sz=$$(wc -c < $@); \
	if [ "$$sz" -gt 327680 ]; then \
		echo "ERROR: $@ ($$sz bytes) exceeds the 327680 bytes of its place on the disk!"; \
		rm -f $@ $(BUILD)/shell_disk.bin; \
		exit 1; \
	fi

$(BUILD)/shell_disk.bin: $(BUILD)/shell.elf
	cp $< $@
	truncate -s 327680 $@

$(BUILD)/user_%.o: adapters/user/apps/%.c | $(BUILD)
	$(CC) $(SHELL_CFLAGS) -c $< -o $@

$(BUILD)/%.elf: $(BUILD)/user_%.o $(ARCH_USER_LIBS) adapters/user/user.ld
	$(LD) -s --gc-sections -z noexecstack -T adapters/user/user.ld $< $(ARCH_USER_LIBS) -o $@

# The password of the image's operator account, which the sign-in console (F11) asks for.
# This one is for images that are tried out; an image of your own is built with another:
# make ROOT_PASSWORD='...'. The image holds what the password is checked against, not it.
ROOT_PASSWORD ?= wawel

$(BUILD)/fs.img: tools/mkfs_exo.py ports/outbound/exo_config.h adapters/user/readme.txt $(USER_ELFS)
	python3 tools/mkfs_exo.py --volume-id random --root-password '$(ROOT_PASSWORD)' $@ ports/outbound/exo_config.h adapters/user/readme.txt $(USER_ELFS)

$(BUILD)/fs-sharded.img: tools/mkfs_exo.py ports/outbound/exo_config.h adapters/user/readme.txt $(USER_ELFS)
	python3 tools/mkfs_exo.py --volume-id random --root-password '$(ROOT_PASSWORD)' --shards 2 $@ ports/outbound/exo_config.h adapters/user/readme.txt $(USER_ELFS)

$(BUILD)/sharded-os.img: $(ARCH_BOOT_PARTS) $(BUILD)/kernel.bin $(BUILD)/shell_disk.bin $(BUILD)/fs-sharded.img $(ARCH_IMAGE_TOOL)
	$(call arch_boot_image,$@,$(BUILD)/fs-sharded.img)

test-sharded-img: $(BUILD)/sharded-os.img
	@echo "Created $(BUILD)/sharded-os.img; boot tests use QEMU snapshot mode."

$(BUILD)/os.img: $(ARCH_BOOT_PARTS) $(BUILD)/kernel.bin $(BUILD)/shell_disk.bin $(BUILD)/fs.img $(ARCH_IMAGE_TOOL)
	$(call arch_boot_image,$@,$(BUILD)/fs.img)

dev-os.img: | $(ARCH_BOOT_PARTS) $(BUILD)/kernel.bin $(BUILD)/shell_disk.bin $(USER_ELFS)
	@set -eu; \
	tmp=$$(mktemp -d ./.dev-image.XXXXXX); \
	trap 'rm -f "$$tmp/fs.img" "$$tmp/os.img"; rmdir "$$tmp"' EXIT; \
	python3 tools/mkfs_exo.py --volume-id random --root-password '$(ROOT_PASSWORD)' "$$tmp/fs.img" ports/outbound/exo_config.h adapters/user/readme.txt $(USER_ELFS); \
	$(call arch_boot_image,"$$tmp/os.img","$$tmp/fs.img"); \
	ln "$$tmp/os.img" $@; \
	echo "Created $@ with a fresh filesystem."

dev-image: dev-os.img
	@echo "dev-os.img is preserved; existing images are not automatically updated."

run-dev: dev-image
	$(call arch_run,dev-os.img)

run: $(BUILD)/os.img
	$(call arch_run,$(BUILD)/os.img)


-include $(wildcard $(BUILD)/*.d)

clean:
	rm -rf build
