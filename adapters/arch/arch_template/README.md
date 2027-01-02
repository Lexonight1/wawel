# A CPU with the blanks still in it

A new CPU begins as a copy of this folder:

```bash
python3 tools/new_arch.py mips --chip gic --uart ns16550 --sizes 64 32
make ARCH=mips_64
```

That makes `mips_common` from `common/`, and `mips_64` and `mips_32` from `size/`. Every line that says `blank:` is something the CPU has to say: in C and assembly an `#error`, in a makefile an `$(error)`, in a linker script an `ASSERT`. The build stops at each, and `make -k` names them all. Where a value or a `return` stands under a blank, it only keeps the file whole: it goes with the blank.

Nothing here is built as it is. `make test-arch-template` makes a CPU from it that does not exist, takes the blanks out, and builds the kernel, every program and the disk in 64 and in 32 bits; so what the kernel asks of a machine and what is here cannot drift apart. It cannot show that a blank asks for the right thing.

## The files

| `common/`, what the sizes of a family share | |
|---|---|
| `boot_entry.S` | the first instructions, on the boot CPU and on every other |
| `cpu.c` | which CPU it is, paging on, the other CPUs, interrupts on and off |
| `trap_entry.S` | every way into the kernel, and the three ways out |
| `exception.c` | which trap it was; what follows is shared code |
| `context.c`, `fpu.c`, `include/frame.h` | a task's registers |
| `mmu.c` | page tables |
| `timer.c`, `include/counter_arch.h` | the tick, and the counter the kernel's clock reads |
| `newchip.c`, `newuart_console.c` | the interrupt controller and the console, named after the chip |
| `include/<job>_arch.h` | the inline half of a header in `ports/outbound` |
| `arch.mk`, `kernel.ld` | the build |

| `size/`, what the width of a register changes | |
|---|---|
| `include/size_arch.h` | that width, and the paging mode |
| `include/syscall_frame_arch.h`, `include/ecall_arch.h` | the two halves of the syscall convention |
| `arch.mk`, `linker.ld` | the instruction set, the emulator, and where the kernel is entered |

A family whose two sizes have little in common keeps a file in each size's folder instead (`x86_64`, `arm_64`). A file is the family's or the machine's: the build refuses two of one name.

## What is not a blank

The template is for a machine that describes itself with a device tree and whose disk, keyboard and display are virtio devices. What such machines do alike is in `arch_common` and named in `arch_common/virt.mk`. A machine without one of these writes what stands beside it, with the contract in the port's header; `x86_common` has done so for all of them.

| Shared code | needs | and answers |
|---|---|---|
| `clock.c` | a counter of a stated rate | `clock.h`, `arch_entropy_counter()` |
| `tree_memory_map.c` | a device tree | `arch_memory_next()` |
| `tree_chosen.c` | a tree with `/chosen` | `boot_arguments.h`: the kernel's arguments and a random seed, for the next two |
| `seed_entropy.c` | a seed from the firmware (`machine_random_seed()`) | `arch_entropy_hardware()`, without which the kernel does not boot |
| `named_boot_volume.c` | the kernel's arguments (`machine_boot_arguments()`) | `arch_boot_identity_present()`, `arch_boot_disk_check()` |
| `tree_storage.c`, `virtio_blk.c` | virtio disks | `arch_storage_discover()` |
| `tree_devices.c`, `tree_syscall.c` | virtio devices | `arch_device_next()`, `arch_devices_task_exit()`, `arch_dispatch_machine_syscall()` |
| `boot_tasks.c` | | `arch_boot_tasks_start()` |
| `compiler_support.mk` | `ARCH_BITS` | the functions a compiler calls of its own accord |

## The order that has worked

1. The console, and `kmain()`'s first line on it.
2. `arch_cpu_init()` with paging, the clock, memory, entropy. Give `mmu.c` a host test first, as `tests/riscv_mmu_test.c` is: what is wrong in a page table shows on a machine as silence.
3. Traps, the tick and the first task. A host test for the syscall convention (`tests/riscv_syscall_frame_test.c`).
4. The disk, then the input, then the display, then the other CPUs.
5. Outside this folder: the machine's part of init and a driver for its serial port's receiver, if it is not a 16550 (`adapters/user/drivers/init_arm_virt.c`, `pl011_driver.c`; then their names in `arch.mk` and `kernel.ld`).
6. `tests/qemu_board.py` learns the machine, and `tests/regression.sh` runs the suites on it. Link every `tests/*_app.c` for it before that: the compiler accepts what only the linker refuses, such as an atomic operation on 8 bytes on a CPU of 32 bits.

Each new test is tried against broken copies of its code (`tests/broken_versions/`). `ARCHITECTURE.md` has the rules every machine keeps, and among the known issues what none does yet: make code a program's spawner has written visible to the instruction fetch of a CPU with separate caches.
