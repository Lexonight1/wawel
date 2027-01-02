# LEXICON

Shared names for this project. Use these terms in code, commits and discussion.

## Kernel structure

| Term | Meaning |
| :--- | :--- |
| **Core** | `core/`: hardware-independent policy and mechanisms. |
| **Port** | An interface in `ports/`. *Inbound* = the syscall ABI user code calls; *outbound* = contracts core needs from hardware (`block.h`, `smp.h`, `mmu.h`, …). |
| **Adapter** | A concrete implementation of a port: x86_64 arch code, the bootloader, or Ring-3 code. |
| **Composition root** | `kernel/main.c`: wires adapters to core. The first delegations are the architecture's (see **Boot tasks**). |
| **Kernel lock / BKL** | The one spinlock serializing all trap and syscall handling (`core/smp/kernel_lock.h`). A trap handler brackets its work with `exo_kernel_enter()` and `exo_kernel_leave()`. |
| **Trap policy** | What happens after a trap, the same on every machine (`ports/inbound/trap_policy.c`, and `exo_syscall_enter()` for syscalls): the tick, a fault in a task, a fault in the kernel. The architecture only says which trap it was. |
| **Hypercall / syscall** | An `INT 0x80` call; number in `RAX`, args in `RDI, RSI, RDX, R10`. |
| **Syscall frame** | A task's saved registers as the syscall layer sees them: a number, arguments 0–3, a result and up to three extra results, read and written only through `ports/outbound/syscall_frame.h`. Which register each one is belongs to the architecture (`adapters/arch/x86_64/include/syscall_frame_arch.h` in the kernel, `user_syscall.h` beside it for Ring 3). |
| **Syscall block** | On a 32-bit PC, the four 64-bit values in a program's own memory that hold a syscall's arguments and receive its further results; the program passes their address in `ECX`. The kernel copies them once as the syscall begins and writes the results back when the program is next resumed (`adapters/arch/x86_32/syscall_block.c`). |
| **User-access window** | The stretch of kernel code between `arch_user_access_begin()` and `arch_user_access_end()` (`ports/outbound/user_access.h`), the only place the kernel may read or write a user page. x86: `STAC`/`CLAC` under SMAP. |
| **Copy helpers** | `exo_copy_from_user()` / `exo_copy_to_user()` (`ports/inbound/syscall_internal.h`): the user-access window opened for one copy and nothing else. The way kernel code reads or writes a validated user buffer. |
| **Address space / space** | A task's page tables, named by the physical address of their root table. Outside the x86 adapter the handle is called `space`; `pml4` and `CR3` are the x86 words for it. |
| **Saved frame** | The address of a task's saved registers on its kernel stack (`task->saved_frame`), from which it resumes. |
| **User ABI** | What a user program is on one architecture (`ports/outbound/user_abi.h`): `ARCH_USER_VADDR_MAX`, one past the highest user address, `ARCH_ELF_MACHINE`, the ELF machine type the loader accepts, and `ARCH_ELF_CLASS`, whether its files are of 32 or of 64 bits. |
| **RAM window** | `ARCH_RAM_BASE`..`ARCH_RAM_LIMIT` (`ports/outbound/memory_map.h`): the physical addresses the frame allocator manages, mapped for the kernel in every address space. x86: 1 MiB to 1 GiB, mapped at its own addresses. |
| **Physical pointer** | `arch_phys_ptr(phys)` (`ports/outbound/memory_map.h`): the kernel's pointer to a physical address in the RAM window; `arch_ptr_phys()` is the way back. The only way shared code turns one into the other. |
| **Memory map** | What the architecture tells the frame allocator through `arch_memory_next()`: regions that are usable RAM or must be left alone, later ones deciding where they overlap. On a PC it is built from the BIOS E820 table. |
| **Boot tasks** | The tasks the kernel itself starts: one, init, on every machine, created and handed the machine by `exo_first_task_start()`, which each architecture's `arch_boot_tasks_start()` calls. Every other task is started from Ring 3. |
| **Console input ring** | The shared page (`struct console_ring`, `adapters/user/sdk/console_ring.h`, mapped at `USER_CONSOLE_RING_VADDR`) through which typed bytes pass to the shell. A ring has one producer and one consumer. The machine's input driver fills one: on a PC the PS/2 keyboard driver; on the RISC-V and ARM machines the virtio keyboard driver if a keyboard is attached, otherwise the serial port's driver. On a machine with a display the console task reads that ring and fills a second, which the shell reads; without a display the shell reads the input driver's. A byte below `0x80` is a character, a byte from `0x80` up a console key. |
| **Console key** | A key that types no character and means something to the console all the same (`enum console_key` in `console_ring.h`): F10, F11, F12, Page Up, Page Down. It travels in a console input ring as one byte from `0x80` up. Only a keyboard driver puts one in (`keymap.h`); a serial driver drops such bytes, so nothing a terminal sends switches consoles. The console task acts on them and passes none to the shell; a shell that reads the input driver's ring itself drops them. F11 is the **secure attention key**: because no program is given it, the console it shows is the system's own. |
| **Console task** | The built-in Ring-3 task that holds the keyboard and the display for the shell on a machine with a display (`adapters/user/drivers/console_task.c`), started by init. To the input driver it is the ring's consumer, to the display the task that writes its cells, and to the shell both an input driver and a display driver. It decides which console the display shows, and it is where one signs in: init hands it the account, and it alone checks a password. It is root and holds a right to inspect tasks of its own, to read the console log. A machine without a display has none. |
| **Shell's console / sign-in console / log's window** | The three consoles the console task switches the display between. The shell's console is the cells the shell writes, whether shown or not. The sign-in console (`console_sign_in.h`) is a picture only the console task draws and only F11 brings up: it asks for the account's password and shows a star for each character. The log's window is a picture the console task draws of the console log as it was when last read (at F12, and again at Enter): 24 rows of text, the kernel's in grey and tasks' in cyan, and a status row. F12 opens the window for who has signed in and the sign-in console for who has not; F12 again or F10 goes back; Page Up and Page Down scroll it; F11 signs out. What is typed goes to the console that is shown and to no other. |
| **Account** | What a password typed at the sign-in console is checked against (`adapters/user/sdk/exo_account.h`): a salt, a count of iterations and a verifier, 52 bytes of the filesystem's superblock, written by `tools/mkfs_exo.py --root-password`. There is one, the machine's operator's. A disk made without one has none, and nobody signs in on it. |
| **Verifier** | What PBKDF2-HMAC-SHA-256 makes of a password with the account's salt and iterations: 32 bytes. It is what is kept in place of the password, and what a typed password is made into and compared with, in time that does not depend on where the two differ. |
| **Key map** | `adapters/user/drivers/keymap.h`: from a key's number to the character it types on a US keyboard, with and without Shift. A PS/2 scan code (set 1) and a virtio keyboard's key code, which is Linux's, are the same number for these keys. |
| **Display** | A screen besides the kernel's console. Optional: a machine without one hands none and the shell prints to the console only. On every machine it is text cells: on a PC the VGA text buffer (a `CAP_MMIO`), on the RISC-V and ARM machines a frame that the display driver draws from (a `CAP_FRAME` with a doorbell). The console task holds them. The shell is handed cells of its own, a `CAP_FRAME` with the console task's doorbell, which the console task copies to the display while the shell's console is the one shown. |
| **Text cells** | 80 columns by 25 rows of 16-bit cells, the character in the low byte and its colours in the high one, as a PC's VGA adapter has them (`adapters/user/sdk/text_cells.h`). What the shell writes to show text, whatever the display is. |
| **Display driver** | The task that draws text cells on a display made of pixels: on the RISC-V machine the virtio GPU's driver. It shares the cells' frame with the shell and draws the rows that changed each time its doorbell rings. |
| **Band** | The display driver's memory for pixels: one row of text, 640 by 16 pixels, ten frames. It is the whole backing of the device's picture; a changed row is drawn there and transferred to its place. |
| **Machine syscall** | A syscall that exists for one machine's devices (`SYS_PORT_IN8`), handled in the adapter by `arch_dispatch_machine_syscall()`. |
| **Dispatcher** | A per-family `exo_dispatch_*` function. It claims a syscall number or returns `false` so the next one is tried. |

## Machines other than the PC

| Term | Meaning |
| :--- | :--- |
| **Hart** | A RISC-V hardware thread: what the kernel calls a CPU. The firmware names each by a hart ID. |
| **SBI** | The Supervisor Binary Interface: the calls a RISC-V kernel makes into the firmware below it (OpenSBI under QEMU), with `ecall`: for the timer, for starting and interrupting other CPUs, and for the console only on a machine whose device tree names no serial port the kernel can write itself. |
| **Family** | The CPUs of one kind in their two sizes: x86, RISC-V, ARM. What they share is in the family's folder, `adapters/arch/<family>_common`; what several families share is in `adapters/arch/arch_common`. |
| **Size header** | `size_arch.h`, one in the folder of each size of a family that shares its source (RISC-V): what the width of a register and the paging mode that goes with it make different. |
| **Architecture template** | `adapters/arch/arch_template`: the files a new CPU writes, which `tools/new_arch.py` copies under the CPU's name. Not built as it is. |
| **Blank** | A line of the template that stops the build until the CPU has said what it asks for: an `#error`, a makefile's `$(error)` or a linker script's `ASSERT`, each beginning with "blank:". |
| **Device tree** | The description of the machine that the firmware hands the kernel on RISC-V and ARM, as one block of bytes (a flattened device tree, FDT). `adapters/arch/arch_common/fdt.c` reads it. |
| **Boot arguments** | The text in the device tree's `/chosen/bootargs`, which QEMU fills from `-append`. `boot_vol=<32 hex digits>` in it names the disk to boot from. |
| **Identity sector** | Sector 1 of a disk for a machine whose firmware loads the kernel: the magic `EXOVOLID` and a 16-byte ID, outside the filesystem. It is to such a disk what the Stage 2 header's volume ID is to a PC's: how the kernel knows the disk it was told to boot from, without reading a filesystem. |
| **Virtio transport** | The registers through which a virtio device is driven. The RISC-V machine's are memory-mapped ("virtio,mmio" in the device tree, eight slots on QEMU's `virt`); the kernel drives the one of VIRTIO 1.0 and later, not the legacy one QEMU defaults to. |
| **Virtqueue** | The memory a virtio device and its driver share: a table of descriptors, each naming a buffer, a ring in which the driver offers chains of them and a ring in which the device hands them back. The disk has one, of up to 256 descriptors. |
| **Slot** (virtio disk) | One request that is with the device: a chain of a header, the data in up to nine pieces and a status byte. The head of a slot's chain is the slot's number, which is what the device hands back. Up to 32, an eighth of the queue's size. |
| **Init** | The first task, and the only one the kernel starts (`adapters/user/drivers/init_task.c`). It is handed the machine (`CAP_DEVICES`, the time slices nobody holds, the boot disk, and the right to inspect tasks twice: one for whoever starts the programs, one for the console task), decides which device is the console's input and which the display, starts the drivers and the console task where there is a display, reads the shell from the boot disk and starts it (its **shell loader** step, `shell_loader.c`: a step of init's own and not a task, because a task's children end with it and the shell is to be the child of a task that stays), hands the shell everything it may still hold and spawn but for three time slices, and then sleeps until a driver it started ends, which it starts again (`driver_supervise.h`: not one that ended within two seconds of its start, and not when the three slices are used). |
| **Device list** | What the kernel says about the machine's devices for tasks: each one's kind, the page of its registers and its interrupt line (`ports/outbound/devices.h`). Init reads it with `SYS_DEVICES`; the holder of `CAP_DEVICES` can get a capability for what is on it and for nothing else. |
| **Lent frame** | A frame init mints for a driver task's virtio device and keeps for good: the device writes into it until it is reset, so it must never be given to anyone else, even after the driver is gone. |
| **Exception level** (EL) | An ARM CPU's privilege: EL0 is a program, EL1 a kernel, EL2 a hypervisor, EL3 the secure monitor. This kernel runs at EL1 and refuses to start above it. A 32-bit CPU has modes instead: user, supervisor, where the kernel runs, hypervisor, where it refuses to start, and one for each kind of exception, which the kernel leaves at once. |
| **Upper half** | On ARM, the addresses with their top bits set, translated through the kernel's root table (`TTBR1_EL1`); the lower half is translated through a task's (`TTBR0_EL1`; the 32-bit CPU's two are `TTBR1` and `TTBR0`, and its halves are 2 GiB each). The ARM kernel runs in the upper half, where physical address P is at `ARM_KERNEL_OFFSET + P`, because the machine's RAM begins where this system's programs live. An address space (`space`) on ARM is a root table of the lower half alone; the kernel's own is one with nothing in it. |
| **Refill** | On MIPS, the exception by which the CPU asks the kernel for the translation of an address it does not hold: the page tables are the kernel's own, and the CPU never reads them. `trap_entry.S` answers it. |
| **Malta** | The MIPS board QEMU emulates: a PC's devices behind a PCI bridge, and a firmware that hands the kernel strings and no device tree. |
| **PAN** | Privileged Access Never: the ARM CPU bit that makes a kernel access to a page a task can reach a fault. ARM's counterpart of SMAP and of RISC-V's `sstatus.SUM`; the user-access window clears it for a copy. A CPU of ARMv8.0 has none, and no 32-bit CPU this system runs on has it. |
| **PSCI** | The Power State Coordination Interface: the calls an ARM kernel makes into the firmware below it (the emulator, here) to start another CPU. The device tree names the function and the instruction to call it with. |
| **Call** (between CPUs) | One CPU interrupting another to have it run the scheduler or read its mailbox (`enum exo_ipi`). On a PC an inter-processor interrupt through the local APIC, on RISC-V a software interrupt raised by the firmware, on ARM one of the interrupt controller's first sixteen lines, whose number is the reason. |
| **GIC** | The ARM machine's interrupt controller (Generic Interrupt Controller, version 2 on QEMU's `virt`). It counts every line in one row: a CPU's own lines from 16, the shared ones from 32. A line whose driver is a task is held back by disabling it there until the driver has served its device. |
| **Serial receiver** | What a kind of serial port says about itself to the console's input driver (`serial_input.h`): how to have it interrupt while a byte waits, and how to take the oldest byte. The 16550 and the PL011 each have one; the driver's task is the same. |
| **Registers' page** | The 4 KiB page a device's registers are in, which is what a driver task binds when it is given the registers. The registers need not start it: the device list and the `CAP_MMIO` capability give their address, and the task adds the offset (`exo_registers_at()`). A task is given a serial port's registers and a PC's text cells, and never a virtio device's. |
| **Device queue** | The queue through which a virtio device is given its requests, kept by the kernel with the device's registers for the task that drives the device (`adapters/virtio/virtio_task_queue.c`). The task holds `CAP_DEVICE_QUEUE` and asks the kernel to begin the device, put a request in, take one back, and end (`SYS_QUEUE_BEGIN` to `SYS_QUEUE_END`). It exists because such a device reads and writes whatever address a request names. |
| **Request** (device queue) | Up to four buffers a task has a device read or write (`struct exo_queue_request`, `ports/outbound/device_queue.h`). A buffer is a range of the task's own memory within one page: the kernel pins the frame behind it until the device hands the request back, and writes the address the device is told. The first buffer may instead be a **copied buffer**: its bytes are copied into the kernel's memory, where the kernel can look at them and the task cannot change them, and the kernel writes into the copy the addresses of frames the task names. A GPU's command is always a copied buffer. |
| **PL011** | The serial port of the ARM machine: the kernel's console there, as the 16550 is on RISC-V and COM1 on a PC. |
| **Machine tree** | The device tree as the boot code shared by RISC-V and ARM reaches it: `machine_fdt()`, which each architecture supplies, with the few things that depend on its interrupt controller and its serial port (`adapters/arch/arch_common/include/machine_tree.h`). |
| **Console log** | The last 16 KiB of text the kernel's console was given, kept in the kernel in every build (`core/console/`): a ring that any CPU writes without a lock, each character with a tag for the lap it was written in, and that root reads with `SYS_CONSOLE_READ` if it holds the right to inspect tasks (the console task, for the log's window at F12; the shell's `log`, which is refused at the prompt). A character a task printed is kept with its top bit set (`EXO_CONSOLE_LOG_TASK`); the kernel's own never has it, and a task's text is reduced to ASCII before it is kept, so the bit is the kernel's word on who wrote a character. It is not the flight recorder: that one keeps events, this one keeps text. |
| **Position** (console log) | A character's number in the console's text, counted from the first character of the boot and never reused. A reader keeps the position it has read up to; one the log no longer holds is moved up to the oldest it does hold, and the difference is what the reader missed. |
| **Flight recorder** | The kernel's record of its last 4,096 events, in a build with `-DEXO_TRACE` only (`core/trace/`): one ring for all CPUs, written under the kernel lock, the oldest event overwritten by the newest. |
| **Read-out** | The recorder's events taken out by a program, oldest first (`SYS_TRACE_READ`, the shell's `trace`). It begins with a header (the counter's rate, the events lost since the last) and stops the recording until a read comes back short. |
| **Stamp** | An event a task puts into the flight recorder itself: a tag and a value (`SYS_TRACE`), in order among the kernel's own events. |
| **Before and after** | How a change that should change nothing is checked: the same commands on an untouched copy of the commit before and on the working tree, their output compared (`TESTING.md`). |
| **Boot hart** | The hart the firmware enters the kernel on. It is CPU 0 whatever its hart ID, and the only one the timer and the devices interrupt. |
| **Software interrupt** | On RISC-V, the interrupt one CPU raises on another through the firmware. One bit carries every reason, so the sender leaves the reason in the target's `ipi_reasons` first. |
| **PLIC** | The RISC-V machine's interrupt controller for devices (Platform-Level Interrupt Controller). An interrupt is claimed when taken and completed when served; a line that is claimed and not completed cannot interrupt again. |
| **Held-back line** | A device's interrupt line between firing and its driver's `SYS_IRQ_DONE`: the kernel has told the driver and left the interrupt claimed, because the line stays raised until the device is served and the driver is a task. |
| **Compiler support** | `adapters/arch/arch_common/compiler_support.c`: the functions GCC calls without being asked (`memset()`, `memcpy()`, `__ctzdi2()`), linked into the kernel and into every Ring-3 program of an architecture that needs them. `adapters/arch/arch_common/compiler_support_32.c` has the ones for 64-bit arithmetic that a CPU with registers of 32 bits needs beside them: division, shifts, a comparison. |
| **Shared capability ID** | A capability's 64-bit ID in memory two tasks share (`struct exo_shared_cap`, `adapters/user/sdk/exo_shared_cap.h`), kept as two halves and a count, because a CPU with registers of 32 bits cannot store it whole. One task names it, the other reads that ID or none. |
| **Not yet** | `adapters/arch/<arch>/not_yet.c` in a port under way: the port functions still missing, each of which stops the boot and names itself. The RISC-V port's was deleted when the last one was written. |

## Randomness

| Term | Meaning |
| :--- | :--- |
| **Entropy pool** | 128 bits in the kernel (`kernel/stack_chk.c`) that everything random at boot is folded into. It never leaves the kernel. |
| **Keyed function** | SipHash-2-4 under the entropy pool as its key: what turns a running count into the values the kernel hands out, so that a value gives away neither the pool nor another value. |
| **`SYS_ENTROPY`** | The syscall that returns 64 such bits. A Ring-3 program's stack canary comes from it on every architecture. |

## Tasks

| Term | Meaning |
| :--- | :--- |
| **Task** | A schedulable Ring-3 context with its own address space; ID `exo_task_t`, never reused before reboot. At most 16 live. |
| **Spawner** | The task that spawned another. A task's spawner pays for it and may give it more; when a task ends, the tasks it spawned end with it, and what each had goes back to the nearest spawner still there. No task may end one it descends from. The first task has no spawner. |
| **Allowance** | What a task may consume, given to it by its spawner out of the spawner's own (`SYS_ALLOWANCE`): **room** and the number of tasks it may spawn. The kernel only counts; how much each task gets is the first task's and the shell's policy (`exo_config.h`). The first task starts with all there is. |
| **Room** | How many more capabilities a task may come to hold. Each capability is on the count of its owner, except a reply capability (on the count of the task it answers to, wherever it is held), a pin (the task whose request it serves) and the kernel's own (nobody's; 128 of the 1,024 slots are kept for those). A task is spawned with room for exactly what the kernel made for it. `ps` shows a task its own. |
| **Built-in driver** | Ring-3 code linked into the kernel image (`.user_text` at `0x40000000`): init with its shell loader step, `kbd_driver`, the console task, `ahci_probe`. |
| **Standalone program** | A separate ELF64 (`shell.elf`, `apps/*.elf`) which whoever starts it loads, a page at a time, into a task it made (`exo_spawn()`, `SYS_TASK_CREATE` to `SYS_TASK_START`). |
| **Zombie** | A task that has exited or been killed but whose resources are not yet reclaimed. The reaper frees it once it is off every CPU. |
| **Blocked I/O** | `TASK_BLOCK_IO`: a task waiting on an interrupt-driven block request, resumed through a continuation keyed by `io_generation`. |
| **UID / GID** | Task credentials, stamped by the kernel on IPC. UID 0 is root; the shell drops to 1000. |

## CPU time

| Term | Meaning |
| :--- | :--- |
| **First use** | A task's first floating-point instruction. The registers are off for a task until then, so it is a trap; from then on they are the task's and are saved and loaded with it (`exo_fpu_first_use()`, `ports/outbound/fpu.h`). |
| **Time slice** | One of the 32 parts (`EXO_TIME_SLICES`) the machine's CPU time is divided into, held through a `CAP_TIME_SLICE`. Its holder has one turn in every round. Free when its capability is gone: revoked, or its holder has exited. |
| **Holder** | The task that owns a slice's capability. A slice has one holder: the capability is granted on, never duplicated. |
| **Round** | The held slices in the vector's order, which every CPU walks. A slice whose holder cannot run now is passed over at once. |
| **Turn** | What a holder gets when a CPU's walk reaches its slice: the CPU, until that CPU next goes through the scheduler (the tick, 10 ms, at the latest). |
| **Share** | The part of the turns a task has: slices held over slices held by all tasks that want to run. With several CPUs it only matters when more tasks want to run than there are CPUs. |
| **Time pool** | `CAP_TIME_POOL`: the right to take a slice nobody holds (`SYS_TIME_SLICE`). One capability, never duplicated; the kernel hands it to init, which passes it on to the shell. Whoever holds it decides who gets CPU time. |
| **Directed yield** | `SYS_YIELD_TO`: the caller gives the rest of its turn to a task it names. The round does not move, so nobody gains a turn. |
| **Lent turn** | The time a task runs on after a directed yield to it. A task that holds no slice runs on lent turns only. |
| **Stranded task** | A task that can run, holds no slice, and has nobody awake to lend it a turn. The kernel names it on the console when the machine goes quiet (`[SCHED] Task ... can run but holds no time slice`). It is what a spawner that forgot to give its child a slice looks like. |

## Capabilities

| Term | Meaning |
| :--- | :--- |
| **Capability (cap)** | A kernel table entry granting a task rights over one resource. User code holds only its `cap_id_t`. |
| **Cap ID** | `(generation << 10) \| slot`; `0` is `EXO_INVALID_CAP`. |
| **Generation (capability)** | Per-slot 47-bit counter bumped on revoke, so stale IDs fail lookup. Starts at 1 and skips 0 when it wraps. With the 16-bit slot index it forms the 64-bit `cap_id_t`. |
| **Rights** | `READ`, `WRITE`, `EXEC`, `GRANT` bits. Can only be attenuated when passed on. |
| **Mint** | Create a new capability. |
| **Grant** | Transfer ownership of a capability (with attenuated rights). |
| **Dup** | Create a second capability to the same shared resource for another task. |
| **Revoke** | Destroy a capability; unmaps it and frees the frame when no reference remains. |
| **Bind / Unbind** | Map / unmap a `CAP_FRAME` or `CAP_MMIO` page into a task's address space. |
| **Delegate** | General word for handing authority to another task (grant, dup or send). |
| **DMA pin** | `CAP_DMA_PIN`: a kernel-owned reference keeping a frame alive while a device may access it. |
| Cap types | `CAP_FRAME`, `CAP_MMIO`, `CAP_IRQ`, `CAP_DISK`, `CAP_INSPECT`, `CAP_REPLY`, `CAP_ENDPOINT`, `CAP_SYNC_REPLY`, `CAP_NOTIFICATION`, `CAP_DOORBELL`, `CAP_DMA_PIN`, `CAP_DEVICES`, `CAP_TIME_SLICE`, `CAP_TIME_POOL`; test-only `CAP_PCI_CONFIG`. |

## IPC

| Term | Meaning |
| :--- | :--- |
| **Mailbox** | Per-task FIFO of capability IDs (`SYS_CAP_SEND` / `SYS_CAP_RECV`), stamped with the sender's task, UID and GID. A task puts in only capabilities it owns: handed over with rights, or named without any. Four slots: any one sender has one of them at a time, and what the task did not ask for leaves one free, so that a reply (which comes by a reply capability of the task's own) is never shut out; the task's spawner is held to neither. |
| **Reply capability** | `CAP_REPLY`: a one-shot return channel bound to its creator, used by mailbox IPC. |
| **Endpoint** | `CAP_ENDPOINT`: send authority to a server for synchronous IPC. |
| **Sync IPC** | `sendrec` / `receive` / `reply`: a 64-byte kernel-staged message. The caller blocks until a `CAP_SYNC_REPLY` answers it. |
| **Notification** | `CAP_NOTIFICATION`: sticky event bit latched by `SYS_CAP_NOTIFY`, waited on with `SYS_CAP_WAIT_ANY`. |
| **Doorbell** | `CAP_DOORBELL`: a coalescing wake-up token for a task's mailbox, separate from the mailbox slots. |
| **Peer-exit bit** | Doorbell-word bit telling a waiter that a peer task exited. |
| **Core mailbox** | Experimental per-CPU message slot delivered by IPI (`core/smp/mailbox`). Not task IPC. Compiled only with `-DEXO_MAILBOX_TEST`: nothing else uses it yet. |
| **Name service (ns)** | `ns.elf`: maps service names to task IDs, 16 of them. A name is its task's while the task runs; the name of a task that is gone is not handed out and is free for anyone, unless root held it: a name root has held is root's alone to take again, which is how a system service that is started again gets its name back and why no program can take it meanwhile. A task holds two names at most, and the last four free entries are root's. |

## Storage

| Term | Meaning |
| :--- | :--- |
| **Block port** | `ports/outbound/block.h`: `struct block_ops` implemented by each disk backend. |
| **Backend** | A block-port implementation: **ATA PIO** (legacy IDE) or **AHCI** (SATA over PCI, DMA). |
| **Candidate** | A disk found at boot that might be the boot disk. |
| **Boot volume ID** | The ID Stage 2 carries in its header and leaves in `boot_info`; `mkboot_image.py` writes it, taking the filesystem's volume ID if there is one and a random ID otherwise. On a PC the boot disk is the single candidate whose Stage 2 has it. |
| **Volume ID** | Optional 16-byte identity in a superblock, from `EXOFS003` on (`volume_id`), written by `mkfs_exo.py --volume-id`. Not read by anything yet. |
| **Boot disk check** | The architecture's answer to "is this candidate the disk the kernel was booted from?" (`arch_boot_disk_check()`): match, other, or unreadable. The block layer decides what to do with the answers. |
| **Uninspectable device** | Storage the kernel detects but cannot fingerprint (NVMe, USB, ATAPI, …). Its presence fails boot closed. |
| **Sync I/O** | `block_sync_io`: blocking transfer, called without the kernel lock. |
| **IRQ I/O** | Interrupt-driven AHCI transfer with MSI; the task blocks and is resumed on completion. |
| **Async block I/O / CQ** | `SYS_BLOCK_SUBMIT` with a user-bound 64-entry completion queue page and a doorbell (`block_cq.h`). |
| **Per-CQ quota** | `BLOCK_PER_CQ_LIMIT` (32): the most requests one completion queue may have in flight. |
| **Kernel clock** | Monotonic microseconds from the calibrated TSC (`arch_clock_us()`). Runs with interrupts off; used to bound hardware waits by time. Not the tick. |
| **Tick** | 1/`EXO_TICK_HZ` second (10 ms): the unit of `SYS_TICKS`, which is read from the kernel clock, and the period of the PIT interrupt that drives time slices. `exo_deadline_ms()` turns milliseconds into a tick deadline. |
| **Backend name** | Mode of the selected disk backend, printed at boot. On the PC: `ata-pio`, `ahci-polled`, `ahci-irq` (interrupt-driven, one command at a time) or `ahci-ncq` (interrupt-driven, reads queued). On a machine with a virtio disk: `virtio-blk` (polled) or `virtio-blk-irq` (interrupt-driven, reads queued). |
| **NCQ tag** | Command slot number of a queued AHCI read (`READ FPDMA QUEUED`); one request per tag, up to the depth the drive reports in `IDENTIFY`. |
| **Bounce frame** | Per-port kernel frame for sector ranges that are not aligned to a user page. |
| **Staging page** | Temporary kernel page used when a user buffer has no pinnable frame capability. |
| **Quarantine** | AHCI port disabled after an error or a 30 s watchdog timeout. |
| **ExoFS** | The project filesystem: its superblock and tables in LBA 137..392, its files in the data area from LBA 2048. `EXOFS004` (v4: files in blocks, a block map, 64 files) is the writable format; `EXOFS003` (v3), `EXOFS002` (v2) and `EXOFS1` (v1) mount read-only. |
| **Table copy** | One of a shard's two on-disk copies of its table, from `EXOFS003` on: a header sector, the inode sectors and, in `EXOFS004`, the shard's part of the block map. |
| **Data area** | LBA 2048..34815: where the files of `EXOFS004` lie. With the tables' area it is all of the disk a task may write (`block_write_allowed()`). |
| **Block** | 4 KiB of the data area, the unit a file's room is counted in. Blocks are numbered from the area's first, across all shards. Not a disk's sector (512 bytes), and not the block layer's request. |
| **Block map** | For each block, which one follows it in its file, or that it is a file's last, or free. |
| **Cut** | Ending a file at an offset before its end (`FS_OP_WRITE_END` with no bytes). |
| **Generation (table)** | Counter in a table copy's header. The valid copy with the highest generation is the **live** one; a commit writes generation + 1 over the other. |
| **Commit** | Writing a shard's complete new table as the next generation (`commit_directory()`). The only way ExoFS metadata changes on disk. |
| **Shard** | A partition of ExoFS served by its own worker. Filenames are routed to shards by hash. |
| **Worker** | An `fs_server.elf` instance serving one shard. |
| **Router** | `fs_router.elf`: multiplexes client requests to workers over a channel. |
| **Channel / pool** | Shared page with request/reply rings (`exo_fs_ring.h`), plus 28 pre-mapped data pages (pool slots). |

## Build & test

| Term | Meaning |
| :--- | :--- |
| **Normal build** | `make build/os.img` with no `EXTRA_CFLAGS`. |
| **Build directory** | `$(BUILD)` in the Makefile: `build/` for the PC, `build/<arch>/` for any other architecture. |
| **Test build** | Built with an `EXO_*_TEST` flag. Must be followed by a normal build. |
| **Host test** | A C unit test compiled for Linux (`make test-*`). |
| **Sanitized host test** | The same host test built with AddressSanitizer and UndefinedBehaviorSanitizer (`make test-* SANITIZE=1`). The first report ends it. |
| **Fuzz target** | A file `tests/fuzz/<name>_fuzz.c` that hands generated bytes to one piece of kernel or SDK code and checks what comes back (`make fuzz-*`, clang's libFuzzer with both sanitizers). |
| **Seed** | A valid input a fuzz run starts from. Each fuzz target writes its own when built with `-DFUZZ_SEED`. |
| **Broken version** | A copy of the code under test with one check removed, made in a scratch directory to see whether a test or fuzz target notices. Never committed. |
| **QEMU test** | A `tests/*_qemu.py` script that boots the image and checks serial-log markers. |
| **Dev image** | `dev-os.img`: persistent disk for manual use, never overwritten by `make`. |
