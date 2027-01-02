# Wawel: a capability exokernel

Named for Wawel, the castle hill in Kraków.

![The shell on the RISC-V machine's display: help, ls, writing and reading a file, running a program](docs/shell.png)

*The shell on the RISC-V machine, as its display driver draws it.*

Wawel is a small operating system kernel, written from scratch in C and assembly with no library underneath it. It boots under QEMU to a shell on seven machines: a PC with its CPU in 64-bit mode and in 32-bit mode, RISC-V in 64 bits and in 32, ARM in 64 and in 32, and MIPS in 64, each on one to eight CPUs.

**What works today**

- **Everything is held through a capability.** Memory frames, interrupt lines, device registers, the disk, CPU time and the right to inspect tasks are each a capability that cannot be forged. The kernel starts one task and hands it the machine; drivers, the filesystem, the name service, the console and the shell are ordinary user-mode tasks.
- **A filesystem that survives a power cut.** ExoFS is served by user-mode workers over shared-memory rings and commits every change atomically. The disk is interrupt-driven: AHCI with queued reads on the PCs, virtio on RISC-V and ARM (on the MIPS board it is a polled IDE disk).
- **One system, seven machines.** The kernel's core, the syscall layer and every program are the same source on all seven, whether a register has 64 bits or 32; only what touches the CPU and its interrupt controller differs.
- **Tested from both sides.** Host unit tests, each tried against deliberately broken copies of the code it tests, two fuzz targets, and QEMU suites on all seven machines, all run by one script (`tests/regression.sh`).

**Try it**

```bash
make run                 # the PC, in a QEMU window (needs KVM); the kernel's console is on this terminal
make ARCH=x86_32 run     # the same PC with its CPU in 32-bit mode
make ARCH=riscv_64 run    # RISC-V, on this terminal; ARCH=riscv_32 for the 32-bit one
make ARCH=arm_64 run    # ARM, on this terminal; ARCH=arm_32 for the 32-bit one
make ARCH=mips_64 run   # MIPS, on this terminal
```

Type `help` at the `exo>` prompt. On a machine with a display, F11 shows the sign-in console (the password of an image the build makes is `wawel`), F12 then shows the kernel's console log, and F10 goes back to the shell. What you need installed is under [Building & Running](#building--running).

Wawel is source-available, not open source: it may be read and run for a noncommercial purpose, and not passed on or changed, without a licence from its author. See [Licence](#licence). It runs under QEMU only and is not in production use. Bug reports are welcome; patches are not accepted for now ([CONTRIBUTING.md](CONTRIBUTING.md)), and a security hole is reported privately ([SECURITY.md](SECURITY.md)).

The rest of this file is reference: how the source is laid out, the design's main points, the memory and disk layout, the system calls, the ports, the shell's commands and the AHCI driver. The rules the code is built to, each with its reason, its date and the test that holds it, and what is known not to work yet, are in [ARCHITECTURE.md](ARCHITECTURE.md).

---

## Hexagonal Directory Structure

```text
├── core/                       # Pure policy & hardware-independent mechanisms
│   ├── block/                  # Block backend registry & boot-disk selection
│   ├── cap/                    # Generation-tagged capability table, rights, revocation & DMA pins
│   ├── console/                # The console log: the last 16 KiB of console text, written without a lock
│   ├── exofs/                  # Filesystem format, validation, shard geometry and access policy
│   ├── mm/                     # Physical frame bitmap allocator (PMM)
│   ├── sched/                  # Preemptive round-robin scheduler, blocking states & zombie reaper
│   ├── smp/                    # The kernel lock, and experimental per-core mailboxes
│   └── trace/                  # The flight recorder, in a build with -DEXO_TRACE only
├── ports/                      # Boundary contracts & hypercall ABI
│   ├── inbound/                # INT 0x80 hypercall dispatchers (mem, cap/IPC, sync IPC, notify, io, async block)
│   └── outbound/               # Hardware contracts (block.h, block_cq.h, smp.h, mmu.h, memory_map.h, console.h, exo_config.h)
├── adapters/                   # Concrete hardware & Ring-3 implementations
│   ├── arch/x86_64/            # What is the 64-bit PC's own: GDT, IDT frame, MMU, trap entry (likewise x86_32/, riscv_64/, riscv_32/, arm_64/, arm_32/, mips_64/)
│   ├── arch/x86_common/        # What the PC's CPUs share: protections, PIC, PIT, SMP, PCI, ATA PIO, AHCI (likewise riscv_common/, arm_common/, mips_common/)
│   ├── arch/arch_common/       # What several families share: the device tree
│   ├── pc/                     # A PC's devices that the MIPS board has too: IDE disk, interrupt controller, serial port
│   ├── virtio/                 # The virtio disk, and the queues of devices that tasks drive (RISC-V, ARM)
│   ├── boot/                   # Two-stage BIOS MBR bootloader (stage1.asm, stage2.asm)
│   └── user/
│       ├── sdk/                # Ring-3 SDK headers (exo_user.h, exo_ipc.h, exo_ns.h, exo_fs*.h, ...) and the program loader (exo_spawn.h)
│       ├── drivers/            # Built-in Ring-3 tasks: init (which loads the shell), the device drivers
│       ├── shell/              # Interactive Ring-3 shell & ExoFS client
│       └── apps/               # Standalone ELF64 programs (hello, spinner, pong, ns, fs_server, fs_router)
├── kernel/                     # Composition root (main.c, console.c, stack_chk.c), and what compilers call (compiler_support*.c)
├── tests/                      # Host unit tests, QEMU guest tests & guest test apps (see TESTING.md)
├── tools/                      # Image builders (mkfs_exo.py, mkboot_image.py)
└── Makefile                    # Shared build; adapters/arch/<arch>/arch.mk and linker.ld are the machine's
```

---

## Architecture Highlights

* **Hardware Protections (`adapters/arch/x86_common/cpu.c`)**: Enables `EFER.NXE` (No-Execute), `CR4.SMEP`, `CR4.SMAP` (with explicit `STAC`/`CLAC` user-buffer access brackets), `CR0.WP`, and randomized stack canaries (`-fstack-protector-strong`) seeded via hardware `RDRAND` (fail-closed by default; override with `-DALLOW_WEAK_ENTROPY` for lab testing).
* **Preemptive Multitasking & Fault Containment (`core/sched/`)**: Driven by 100 Hz PIT interrupts on the BSP, which sends reschedule IPIs to online APs. Per-task isolated `CR3` page tables, separate Ring-0 trap stacks, Ring-3 exception containment, and deferred task reclamation keep tasks safe as they move between CPUs.
* **SMP Task Scheduling (`ports/outbound/smp.h`, `adapters/arch/x86_common/smp.c`)**: Discovers local APIC CPUs through ACPI, starts APs with INIT/SIPI, and schedules independent Ring-3 tasks across CPUs. A big-kernel lock serializes kernel trap/syscall handling; tasks communicate through capability IPC rather than shared-address-space threads. Systems without a local APIC continue on the BSP.
* **Experimental Per-Core Mailboxes (`core/smp/mailbox.h`, built only with `-DEXO_MAILBOX_TEST`)**: Bounded inboxes and a dedicated IPI provide an initial inter-core messaging mechanism. Each source has one slot per target; a full or offline target is reported to the sender. A registered handler runs on the target without the big-kernel lock, so it must not touch state protected by that lock. Self-messages require polling with interrupts disabled. This is not yet a multikernel or a replacement for existing capability IPC.
* **Zero-Copy Capability IPC & Name Service (`ports/inbound/syscall_ipc.c`, `adapters/user/apps/ns.c`)**: Tasks exchange shared `CAP_FRAME` buffers and one-shot `CAP_REPLY` capabilities via FIFO mailboxes. The kernel records sender task, UID and GID when each message is enqueued; the name service only accepts registrations and removals from the named service itself.
* **Allowances (`core/cap/cap.c`, `core/sched/sched.c`)**: What a task may consume is what its spawner gave it out of its own: room in the 1,024-slot capability table and tasks it may spawn, of 16. The kernel counts and the first task and the shell decide (a program gets room for 64 capabilities and up to 4 tasks). A reply capability is on the count of the task it answers to, so a client pays for its own requests; a capability becomes another task's only from its spawner, by a message or by a reply; a task's children end with it; and one sender has one slot of a mailbox at a time, with one of the four kept for replies. `tests/exhaust_qemu.py` runs a program that takes all it can.
* **Synchronous IPC (`ports/inbound/syscall_sync.c`)**: A task can create a `CAP_ENDPOINT` bound to itself, then explicitly delegate a copy to a client. `sys_ipc_sendrec` sends a kernel-staged 64-byte payload and blocks until a server receives it and responds with its one-shot synchronous reply capability. The kernel stamps task, UID and GID on requests and replies. `sys_ipc_receive` can select a sender or `EXO_IPC_ANY`; queued senders are FIFO. Wait chains are checked for cycles, and peer exit or reply-capability revocation wakes affected waiters with `EXO_IPC_EPIPE`. The API has no timeout, so a live server can still leave a caller waiting. Existing mailbox IPC and services are unchanged.
* **Experimental Notifications and Mailbox Doorbells (`ports/inbound/syscall_notify.c`)**: A task can mint an event or mailbox doorbell bound to itself and delegate a write-only copy. Doorbell tokens coalesce in a kernel bitmap independent of the four capability-mailbox slots. Mailbox waits atomically check tokens and optionally queued capabilities; peer exit also produces a doorbell token. Selective capability waits wake if the expected peer exits. A task can have up to 32 live doorbell identities and 32 notification identities.
* **Ring-3 Drivers & `ExoFS` (`adapters/user/drivers/`, `adapters/user/shell/`)**: `kbd_driver` handles `IRQ 1` in Ring 3 and writes keystrokes to a shared ring buffer; init reads `shell.elf` from the disk itself (`shell_loader.c`), starts it, completes a one-shot `CAP_REPLY` handshake, and delegates `CAP_DISK` (writes only to the filesystem: `LBA 137..392` and `2048..34815`) for persistent user-space filesystem operations. A driver that ends (a fault, a kill) is started again by init, up to three times in a boot; one that ends within two seconds of its start is left (`driver_supervise.h`).
* **ExoFS Disk Formats**: Fresh images use `EXOFS004`: a file lies in blocks of 4 KiB, in one piece or not, and is as large as its shard has room for (16 MiB with one shard). The superblock is written once, by the formatter. The inodes and the map of blocks are a table kept in two copies, each with a checksum over all of it: a change is written whole over the older copy, so that after a power loss the filesystem is as it was before the change or after it. A program's write of more than one block is several such changes. The formatter gives `.elf` files owner 0/mode `0644` and other initial files owner 1000/mode `0600`. New files receive their authenticated creator's UID/GID and mode `0600`. Images of `EXOFS003`, `EXOFS002` and `EXOFS1` mount read-only (the last with owner 0/mode `0444`, since it has neither); there is no upgrade utility yet.
* **Experimental Filesystem Router (`adapters/user/apps/fs_router.c`)**: The shell starts one Ring-3 router after the filesystem services. Each authorized worker shares a descriptor channel and 28 pre-mapped data pages with the router; coalesced mailbox doorbells wake idle peers. The router multiplexes requests, fans listings out across shards, and fails affected requests if a worker exits. The router stamps each request with the kernel-supplied UID/GID; direct filesystem IPC uses its own kernel-supplied credentials instead. Both paths enforce owner/group/other mode bits and filter directory listings. Unsharded images use one worker; opt-in sharded images route filenames to separate workers. A worker on an interrupt-driven disk has several reads at the disk at once, and one write at a time, which the disk does by itself.

The temporary bootstrap shell starts as UID 0 and drops to UID 1000 after services are ready. Children inherit credentials; only UID 0 may change them or spawn under another UID. Signing in at F11 opens the log's window and changes no task's identity, and there is no user-management service, so applications launched by the shell normally share UID 1000 and are **not isolated from each other**. Root services are trusted. These checks do not encrypt the disk or protect against physical access. After dropping privileges, the shell can inspect only its own task and capabilities, and can terminate only tasks with its UID.

`sys_cap_recv_identity` reports the sender task and the UID/GID captured at enqueue
time; it does not trust fields in the request frame. An empty receive returns an
invalid capability. Task IDs are not reused until reboot.

Test commands are in [TESTING.md](TESTING.md).

---

## Disk & Virtual Memory Layout

Defined centrally in `ports/outbound/exo_config.h`.

### Raw Disk Image (`build/os.img`)

| LBA Range | Sectors | Size | Component |
| :--- | :--- | :--- | :--- |
| `0` | 1 | 512 B | Stage 1 MBR Boot Sector (`stage1.bin`) |
| `1 .. 8` | 8 | 4 KiB | Stage 2 Long-Mode Loader (`stage2.bin`) |
| `9 .. 72` | 64 | 32 KiB | First 32 KiB of the exokernel binary |
| `137 .. 392` | 256 | 128 KiB | `ExoFS` superblock and tables |
| `393 .. 1352` | Variable | Up to 480 KiB | Remaining exokernel binary sectors, when needed |
| `1408 .. 2047` | 640 | 320 KiB | Standalone Ring-3 Shell (`shell.elf`) |
| `2048 .. 34815` | 32,768 | 16 MiB | `ExoFS` files, in blocks of 4 KiB (`readme.txt`, `hello.elf`, `spinner.elf`, `pong.elf`, `ns.elf`, user files) |

`tools/mkboot_image.py` patches each image's Stage 2 header with the actual kernel sector count
and a fresh random boot-volume ID. Stage 2 passes that ID and the first 16 bytes of the ExoFS
superblock to the kernel; it halts if the BIOS cannot read the superblock. A disk made
before `EXOFS004` has its files behind its tables and mounts read-only. For a replacement image, `--boot-volume-id-from OLD_IMAGE` explicitly
preserves an ID from an image with the new header; it does not copy guest data. Do not use
the old and replacement images simultaneously: clones share an ID. Older boot images have
no ID and are not modified automatically. The ID is not an authenticity guarantee.
The kernel fingerprints the primary-master IDE disk and supported AHCI SATA disks before
creating `CAP_DISK`. Exactly one must match; a missing ID, unreadable candidate, duplicate
match or detected uninspectable device fails closed. Extra IDE devices, unsupported AHCI
devices, NVMe and USB controllers are among the devices reported as uninspectable.
Discovery is limited to legacy IDE and PCI at boot; it does not establish uniqueness against
storage hidden from those probes or subsequently hot-plugged.
Stage 2 loads the two kernel extents in up to 64-sector reads into low memory before copying
them to 1 MiB. The kernel is limited to 512 KiB and may be rejected at boot if BIOS conventional
memory or the EBDA leaves insufficient space. Existing
`dev-os.img` files are not updated automatically; preserve their filesystem data before rebuilding
or replacing them, and do not install a larger kernel without the matching Stage 2 and tail.
New images are 17 MiB, most of it holes in the image file; existing
smaller development images are not resized. Back up existing images and test any expansion on a copy.

### Virtual Address Space (Per-Task `CR3`)

| Virtual Address Range | Constant (`exo_config.h`) | Mapping / Purpose |
| :--- | :--- | :--- |
| `0x00000000` – `0x3FFFFFFF` | — | Kernel identity map (`1 GiB`, Supervisor-only, `NX` on data) |
| `0x40000000`+ | `USER_CODE_BASE` | User ELF `PT_LOAD` segments (`.text` `R-X`, `.data`/`.bss` `RW- NX`) |
| `0x50000000` – `0x50001000` | `USER_STACK_VADDR` | User Ring-3 stack (`4 KiB`, `RW- NX`); a program may grow it downwards to 256 pages (`exo_stack_grow()`) |
| `0x60000000` | `USER_CONSOLE_RING_VADDR` | Console input ring, filled by the input driver (PS/2 keyboard on a PC; `CAP_FRAME`). The console task maps the ring it fills for the shell one page above |
| `0x61000000` | `USER_LOADER_BUF_VADDR` | Init's staging buffer for `shell.elf` |
| `0x70000000` | `USER_FS_BUF_VADDR` | `ExoFS` sector read/write scratch buffer |
| `0x71000000` | `USER_SCRATCH_VADDR` | General Ring-3 scratch & IPC client buffer |
| `0x72000000` | `USER_WORKER_VADDR` | Background worker scratch page (`spinner.elf`) |
| `0x73000000` | `USER_IPC_VADDR` | IPC server incoming request page (`ns.elf`, `pong.elf`) |
| `0x74000000` | `USER_FS_RING_VADDR` | Experimental router-to-filesystem shared channel |
| `0x75000000` | `USER_FS_POOL_VADDR` | Router-to-worker shared data pages (28 pool slots per worker) |
| `0x76000000` | `USER_BLOCK_CQ_VADDR` | Filesystem worker's block completion queue page |
| `0x77000000` | `USER_VGA_MMIO_VADDR` | Text cells. In the console task: the VGA text framebuffer (`0xB8000`, `CAP_MMIO`, uncached `PCD`/`PWT`), and the shell's cells one page above. In the shell: its own frame of cells (`CAP_FRAME`) |

---

## Hypercall (`INT 0x80`) Reference

Arguments follow the System V AMD64 ABI (`RAX` = syscall number, `RDI`, `RSI`, `RDX`, `R10` = arguments, `RAX` = return value).
Disk read/write calls return 0 on success, -1 for invalid requests, and `EXO_DISK_EIO` (-5) for backend I/O errors; reads are limited to the 28-bit LBA range.

| ID | Name | Arguments | Description |
| :--- | :--- | :--- | :--- |
| `0` | `SYS_PRINT` | `rdi = user_str` | Print NUL-terminated user string (`<= 512` B) on the kernel's console. A task's text is printable ASCII, new line, tab and backspace; any other byte is printed as `?` |
| `1` | `SYS_EXIT` | `rdi = exit_code` | Terminate current task and reclaim all capabilities |
| `2` | `SYS_CAP_MINT` | `rdi = type, rsi = res, rdx = rights` | Mint a zero-scrubbed `CAP_FRAME`, `CAP_REPLY`, or own `CAP_ENDPOINT` |
| `3` | `SYS_CAP_BIND` | `rdi = cap, rsi = vaddr, rdx = rights` | Map a `CAP_FRAME` or `CAP_MMIO` page into caller's `CR3` |
| `4` | `SYS_CAP_REVOKE` | `rdi = cap_id` | Unmap and destroy a capability; revoking a synchronous reply wakes its caller |
| `5` | `SYS_CAP_GRANT` | `rdi = cap, rsi = dest, rdx = rights` | Transfer ownership and attenuate rights |
| `6` | `SYS_YIELD` | — | Voluntarily yield remaining CPU time slice |
| `7` | `SYS_CAP_UNBIND` | `rdi = cap_id` | Unmap page from `CR3` without freeing physical frame |
| `8` | `SYS_CAP_SEND` | `rdi = dest, rsi = cap, rdx = rights` | Put one of the caller's capabilities in a mailbox: handed over if `rdx != 0`, only named if 0 |
| `9` | `SYS_CAP_RECV` | `rdi = expected_cap (0 = any)` | FIFO pop from caller's mailbox (supports selective ID match) |
| `10` | `SYS_IRQ_WAIT` | `rdi = irq_cap` | Return pending IRQ count for `CAP_IRQ` |
| `11` | `SYS_PORT_IN8` | `rdi = irq_cap, rsi = port` | Read 1 byte from authorized I/O port (`0x60`/`0x64`) |
| `12` | `SYS_CAP_DUP` | `rdi = cap, rsi = dest, rdx = rights` | Duplicate an eligible shared resource or endpoint capability |
| `13` | `SYS_MEM_INFO` | — | Return free 4 KiB PMM frame count |
| `14` | `SYS_DISK_READ` | `rdi = disk, rsi = lba, rdx = cnt, r10 = buf` | Read sectors through the selected boot disk backend |
| `17` | `SYS_PS` | `rdi = inspect, rsi = buf, rdx = max` | List active tasks (`CAP_INSPECT` required) |
| `18` | `SYS_CAPS` | `rdi = inspect, rsi = buf, rdx = max` | Inspect global or caller-owned capability table |
| `19` | `SYS_GETPID` | — | Return caller's task ID (`exo_task_t`) |
| `20` | `SYS_CAP_REPLY` | `rdi = reply, rsi = payload, rdx = rights` | Return capability via one-shot `CAP_REPLY`; `-11` means recipient mailbox full |
| `21` | `SYS_KILL` | `rdi = inspect, rsi = target_tid` | Terminate target task and reclaim resources (`CAP_INSPECT`) |
| `22` | `SYS_WRITE` | `rdi = fd (1), rsi = buf, rdx = len` | Atomic length-bounded console write (`<= 512` B), reduced as `SYS_PRINT`'s text is |
| `23` | `SYS_DISK_WRITE` | `rdi = disk, rsi = lba, rdx = cnt, r10 = buf` | Write sectors of the filesystem (`LBA 137..392` or `2048..34815`) |
| `24` | `SYS_CAP_RECV_FROM` | `rdi = expected_cap (0 = any)` | Like `SYS_CAP_RECV`; also returns the sender task in `rdx` |
| `25` | `SYS_CAP_RECV_IDENTITY` | `rdi = expected_cap (0 = any)` | Like `SYS_CAP_RECV`; returns sender task in `rdx` and its UID/GID in `r8`/`r9` |
| `26` | `SYS_SET_IDENTITY` | `rdi = uid, rsi = gid` | Change the caller's credentials (UID 0 only) |
| `28` | `SYS_TASK_ALIVE` | `rdi = tid` | Return 1 if the task is active, otherwise 0 |
| `29` | `SYS_IPC_SENDREC` | `rdi = endpoint, rsi = message` | Send a staged request and block for its reply |
| `30` | `SYS_IPC_RECEIVE` | `rdi = sender (0 = any), rsi = message` | Receive a request or block until one arrives |
| `31` | `SYS_IPC_REPLY` | `rdi = reply_cap, rsi = message` | Reply once to the waiting caller without blocking |
| `32` | `SYS_CAP_NOTIFY` | `rdi = notification_cap` | Latch a notification and wake its waiting owner |
| `33` | `SYS_CAP_WAIT_ANY` | `rdi = cap_array, rsi = count, rdx = include_mailbox` | Wait for a notification or mailbox arrival |
| `34` | `SYS_CAP_WAIT_FOR` | `rdi = expected_cap, rsi = peer_tid` | Wait for a specific mailbox capability or peer exit |
| `35` | `SYS_DOORBELL_SEND` | `rdi = doorbell_cap` | Send a coalesced mailbox doorbell token |
| `36` | `SYS_MAILBOX_TAKE_DOORBELLS` | — | Consume doorbell tokens and peer-exit bits |
| `37` | `SYS_MAILBOX_WAIT` | `rdi = include_caps` | Wait for a doorbell, mailbox space, or optionally a capability |
| `38` | `SYS_CAP_REPLY_VALIDATE` | `rdi = reply_cap, rsi = target_tid` | Check reply authority and expected recipient |
| `42` | `SYS_BLOCK_BIND_CQ` | `rdi = disk, rsi = cq_page, rdx = doorbell` | Register the caller's block completion queue and doorbell |
| `43` | `SYS_BLOCK_SUBMIT` | `rdi = disk, rsi = user_block_req` | Queue an asynchronous block request |
| `56`–`61` | `SYS_QUEUE_BEGIN`, `_CONFIG`, `_GO`, `_SUBMIT`, `_TAKE`, `_END` | `rdi = queue_cap`, then the call's own | Drive a device through its queue, which the kernel keeps (`CAP_DEVICE_QUEUE`; RISC-V and ARM): begin, the device's own registers, go, put a request in, take one back, end. The registers in this table are the PC's; the PC has no such device and answers `-1` |
| `62` | `SYS_ALLOWANCE` | `rdi = a task the caller spawned`, `rsi = capabilities`, `rdx = tasks` | Give that task part of what the caller may still hold in the capability table and of the tasks it may still spawn. A task is spawned with room for what the kernel made for it and nothing more |
| `63` | `SYS_TASK_CREATE` | `rdi = name, rsi = name_len, rdx = uid, r10 = gid` | Make a task of the caller's with a stack and nothing else, which does not run yet; its name is the first 15 printable characters. `uid = -1` is the caller's own identity, any other is UID 0's to give |
| `64` | `SYS_TASK_MAP` | `rdi = task, rsi = frame_cap, rdx = vaddr, r10 = rights` | Give a page of the caller's to a task it made and has not started, mapped at `vaddr` |
| `65` | `SYS_TASK_START` | `rdi = task, rsi = entry` | Start such a task; it runs once it holds a time slice or is lent a turn |
| `66` | `SYS_TASK_DROP` | `rdi = task` | End such a task, which never ran |
| `55` | `SYS_CONSOLE_READ` | `rdi = inspect_cap, rsi = position_ptr, rdx = buf, r10 = max` | Read console text back out of the kernel's console log (UID 0 with `CAP_INSPECT` only) |

IDs `39` (`SYS_SET_AFFINITY`, `EXO_BENCH` builds) and `40`–`41` (`SYS_PCI_CONFIG_READ`,
`SYS_AHCI_PROBE_MMIO`, `EXO_AHCI_PROBE_TEST` builds) exist only in those builds. `15` and
`27` started a program from an ELF image in the caller's memory; a program is now loaded by
whoever starts it (`adapters/user/sdk/exo_spawn.h`), with calls `63` to `66`.

---

## Building & Running

### Prerequisites
* `gcc` (x86_64 freestanding target support), `ld`, `objcopy`
* `nasm`
* `python3` (for `tools/mkfs_exo.py`, `tools/mkboot_image.py` and the QEMU tests)
* `qemu-system-x86_64`

### Build & Boot in QEMU
```bash
make clean && make run
```
*(To boot on CPUs or QEMU configurations without hardware `RDRAND`, build with `make EXTRA_CFLAGS=-DALLOW_WEAK_ENTROPY`.)*

Building `build/fs.img` or `build/os.img` regenerates those files; back up any guest data first.
For a separate persistent development disk, run `make dev-image` once and `make run-dev` to boot `dev-os.img`. It starts with a fresh filesystem and survives `make clean`. Re-running `make dev-image` never overwrites it, but also does **not** install later kernel or program builds; back up guest data before manually replacing the image.

---

### The same PC in 32-bit mode
```bash
make ARCH=x86_32          # builds into build/x86_32/
make ARCH=x86_32 run
```
The same machine and devices with the CPU left in 32-bit protected mode: the boot loader sets that mode up instead of long mode, and `adapters/arch/x86_32/` holds what differs (page tables of the PAE kind, whose entries can forbid execution, the trap entry, the descriptors and the syscall convention). This mode has too few registers for four arguments of 64 bits, so a syscall's arguments lie in the calling program's memory and the kernel copies them once. The same compiler builds it, with `-m32`; running it needs `qemu-system-i386` and a CPU with PAE and NX. It passes the test suites the 64-bit PC passes, with `ARCH=x86_32`, under QEMU, emulated and under KVM.

---

## The Same System on 64-bit RISC-V

Everything above describes the PC. The same kernel, shell, filesystem services and programs also run on 64-bit RISC-V, on QEMU's `virt` machine with one to eight CPUs. Nothing under `core/`, `ports/` or `kernel/` is specific to either machine: the RISC-V machine is `adapters/arch/riscv_64/` and `adapters/arch/riscv_common/` (C and GNU assembler), a device-tree reader (`adapters/arch/arch_common/`) and virtio drivers (`adapters/virtio/`, `adapters/user/drivers/virtio_*`). It has run under QEMU only, and only under emulation (TCG).

```bash
make ARCH=riscv_64          # builds into build/riscv_64/: kernel.elf, which the firmware loads, and os.img
make ARCH=riscv_64 run      # boots it with the shell on this terminal
```

It needs `riscv64-linux-gnu-gcc` with its binutils and `qemu-system-riscv64`, which brings the firmware (OpenSBI); the tests also need `fdtput` from the `dtc` package.

| | PC | RISC-V `virt` |
| :--- | :--- | :--- |
| Boot | two-stage BIOS loader on the disk | OpenSBI loads `kernel.elf`; the machine is described by a device tree |
| Boot disk named by | a volume ID in the boot loader | `boot_vol=<32 hex digits>` in the kernel's arguments, matched against an identity sector on the disk |
| Paging | four levels | Sv39 |
| Syscall | `int 0x80` | `ecall` |
| Disk | ATA PIO or AHCI, in the kernel | a virtio block device, in the kernel: interrupt-driven, up to 32 reads at the device |
| Kernel console | COM1 | the machine's 16550, written by the kernel itself |
| Keyboard | PS/2, a Ring-3 driver | a virtio keyboard, a Ring-3 driver that reaches its device through a queue the kernel keeps; without one, the serial port's receiver |
| Display | VGA text memory, written by the console task | a virtio GPU: a Ring-3 driver draws 80×25 text cells, which the console task writes, with an 8×16 font, through a queue the kernel keeps |
| Interrupt controller | PIC and local APICs | PLIC, and the firmware for timer and cross-CPU interrupts |

`make ARCH=riscv_64 run` starts the machine with a disk and a serial console only. A keyboard and a display are devices to add (`-device virtio-keyboard-device -device virtio-gpu-device`), as the tests do: `tests/riscv_boot_qemu.py` boots the machine 56 times in about a minute, and the PC's test suites run on it unchanged with `ARCH=riscv_64` in the environment, for example `ARCH=riscv_64 python3 tests/fs_router_qemu.py --cpus 4 --normal-build`. `TESTING.md` lists them.

The display driver's font is Spleen 8x16 by Frederic Cambus, under the BSD 2-Clause licence, whose text is kept with the glyphs in `adapters/user/drivers/font_8x16.h`.

## And on 32-bit RISC-V

`make ARCH=riscv_32` builds the same system for a RISC-V CPU with registers of 32 bits, into `build/riscv_32/`, and `make ARCH=riscv_32 run` boots it. It is the machine above in every respect but the CPU: nearly all of its source is the 64-bit one's, in `adapters/arch/riscv_common/`, and `adapters/arch/riscv_32/` holds what the width of a register changes. Paging is Sv32, two levels of table with 4 MiB for the kernel's own pages. A syscall's arguments and results are 64 bits wide as everywhere, and each takes two registers. The same compiler builds it; running it needs `qemu-system-riscv32`. It passes the test suites the 64-bit machine passes, with `ARCH=riscv_32`, under QEMU and under emulation only.

## And on 64-bit ARM

The system also runs on 64-bit ARM, on QEMU's `virt` machine with one to eight CPUs: the port is `adapters/arch/arm_64/` and `adapters/arch/arm_common/`, and it shares the device-tree code, the virtio disk, keyboard and display drivers and the test suites with the RISC-V machine. Under QEMU only, and only under emulation.

```bash
make ARCH=arm_64          # builds into build/arm_64/: kernel.elf, which QEMU loads, and os.img
make ARCH=arm_64 run      # boots it with the shell on this terminal
```

It needs `aarch64-linux-gnu-gcc` with its binutils and `qemu-system-aarch64`. What differs from the RISC-V machine:

| | RISC-V `virt` | ARM `virt` |
| :--- | :--- | :--- |
| Entered | by OpenSBI, in supervisor mode | by QEMU's loader, at EL1; the kernel refuses to start above EL1 |
| Where the kernel runs | at RAM's own addresses | in the upper half of the address space, because RAM begins where programs live |
| Kernel's access to a task's memory | closed outside one window (`sstatus.SUM`) | the same with PAN, on a CPU that has it (`-cpu max`); a CPU of ARMv8.0 has none, and the kernel says so |
| Syscall | `ecall` | `svc` |
| Kernel console | a 16550 | a PL011 |
| Interrupt controller | PLIC, and the firmware | GICv2, and the CPU's own timer |
| Other CPUs | started and interrupted through the firmware (SBI) | started through the firmware (PSCI), interrupted through the GIC |

**Eight virtio devices share a page of registers on this machine, and no task maps it.** A virtio device reads and writes whatever address a request names, so its registers and its queue are kept by the kernel on both machines: a driver holds a capability for its device's queue, names each buffer by where it lies in its own memory, and the kernel pins that frame and writes the address the device is told. The disk's registers, which lie in the same page as the keyboard's and the display's here, are reachable by neither driver.

## And on 32-bit ARM

`make ARCH=arm_32` builds the same system for an ARM CPU with registers of 32 bits, into `build/arm_32/`, and `make ARCH=arm_32 run` boots it. It is the machine above in every respect but the CPU, which must have the long-descriptor page tables (ARMv7 with LPAE: Cortex-A7, A15 and later): the page tables, the CPUs' start and the drivers are the 64-bit one's source, in `adapters/arch/arm_common/`, and `adapters/arch/arm_32/` holds what the width of a register changes, the entry of a trap and the syscall convention among it. The kernel runs in the upper 2 GiB and a program in the lower. A syscall's arguments and results are 64 bits wide as everywhere, and each takes two registers. It is built with `clang`, `ld.lld` and LLVM's `llvm-objcopy` and `llvm-nm`, and runs on `qemu-system-aarch64`, which has the 32-bit CPUs too. This CPU cannot forbid the kernel a task's memory, and the kernel says so at boot. It passes the test suites the 64-bit machine passes, with `ARCH=arm_32`, under QEMU and under emulation only.

## And on MIPS

`make ARCH=mips_64` builds the system for a 64-bit MIPS CPU (release 6, little-endian) into `build/mips_64/`, and `make ARCH=mips_64 run` boots it on QEMU's Malta board, with the console on your terminal. The board is unlike the other two in most respects: it does not describe itself, its disk and its serial port are a PC's and are driven by the PC's code (`adapters/pc/`), and it has neither keyboard nor display here, so the shell is typed at on the serial port. The CPU has no page tables of its own: for each address it has not seen lately it asks the kernel, which looks it up. It cannot forbid the kernel a task's memory, and the kernel says so at boot. It is built with `clang`, `ld.lld` and LLVM's tools and runs on `qemu-system-mips64el`, which runs all CPUs of the guest in turn on one thread. It passes the test suites the other machines pass but for those about a display and virtio devices, under QEMU and under emulation only. `reference/mips-port.md` says what was looked up for it.

---

## Interactive Shell (`shell.elf`) Commands

| Command | Description |
| :--- | :--- |
| `help` | Display available shell commands |
| `ls` | List files, byte sizes, and starting LBAs in `ExoFS` |
| `cat <file>` | Read and print a file from `ExoFS` |
| `touch <file>` | Create a new empty file on `ExoFS` |
| `write <file> <text>` | Write text persistently to a file on `ExoFS` |
| `rm <file>` | Remove a file entry from `ExoFS` |
| `run <prog.elf>` | Load and run an ELF64 executable from `ExoFS` |
| `bg <prog.elf>` | Spawn an ELF64 service in the background (e.g., `bg ns.elf`, `bg pong.elf`) |
| `ipc <service\|tid> <msg>` | Send a zero-copy capability IPC message by service name or TID |
| `kill <tid>` | Terminate a background task and reclaim its capabilities and `CR3` |
| `ps` | List active tasks and states, with the time slices each holds, the capabilities it may still come to hold and the tasks it may still spawn (at the prompt the shell is shown itself only) |
| `caps` / `mycaps` | Inspect all system capabilities (`CAP_INSPECT`) or shell-owned capabilities |
| `log` | Print the kernel's console log, the last 16 KiB of console text. The kernel gives it to root only, and the shell at its prompt is an ordinary user, so there it is refused. Signing in at F11 opens the log on the display at F12 (below), not this command |
| `mem` | Display free physical 4 KiB frames and MiB available |
| `alloc` | Mint, zero-verify, bind, write, and revoke a test `CAP_FRAME` |
| `clear` | Clear the VGA text screen |
| `exit` | Shut down the shell; the console task and the input driver then exit cleanly |

### Consoles on the display

On a machine with a display, a built-in Ring-3 task, the console task, holds the keyboard and the display for the shell and switches the display between three consoles: the shell's, the sign-in console, and a window on the kernel's console log. The shell is not told: it writes its own text cells whether they are shown or not.

| Key | What it does |
| :--- | :--- |
| `F11` | Show the sign-in console. Pressed by who has signed in, at any console: sign out |
| `F12` | For who has signed in: a window on the kernel's console log, the last 24 rows of it as it is at that moment, and a status row; pressed again, back to the shell. For who has not: the sign-in console |
| `F10` | Back to the shell's console |
| `Page Up` / `Page Down` | In the log's window: scroll by 23 rows |
| `Enter` or `r` | In the log's window: read the log again and show its end |
| `Enter` | At the sign-in console: check the password typed |

![The window on the console log, at F12](docs/console-log.png)

What is typed goes to the console that is shown and to no other. A serial terminal has no such keys, and a machine without a display has one console.

**Signing in.** No program is ever given F11, and only the console task draws the console it shows. So press F11 before typing a password: a program can make the shell print the word `Password:`, and cannot make that console appear. A star is shown for each character. After a wrong password the next one is not read until a second has passed, then two, four, and so on up to 64; one typed sooner is refused unread, and the console says how long is left.

There is one account, the machine's operator's. It lies in the filesystem's superblock, under its checksum: a 16-byte salt, a count of iterations, and what PBKDF2-HMAC-SHA-256 makes of the password with them (10,000 iterations unless the image tool is told more; `adapters/user/sdk/exo_pbkdf2.h` and `exo_account.h`). The password itself is on no disk. `tools/mkfs_exo.py --root-password TEXT` writes the account, the build passes it `ROOT_PASSWORD` (`make ROOT_PASSWORD=...`; `wawel` unless said), and an image made without the option has no account: nobody signs in on it, and its log is shown to nobody. The first task reads the account from the disk and hands it to the console task. A program holds no right to the disk and cannot read it; the filesystem's servers hold the disk and could, and whoever has the disk image has the verifier to guess against.

What signing in opens today is the log's window, in which the kernel's own text is grey and what tasks printed is cyan: the log keeps of each character whether a task wrote it, so a line a task printed to read like the kernel's does not look like one there. Signing in does not make the shell root, and the serial port carries the console's text to whoever reads it, signed in or not.

## Experimental AHCI

The kernel discovers AHCI over PCI, enables memory decoding and, for usable controllers,
bus mastering. It maps validated 32-bit BAR5 registers into supervisor-only uncacheable
memory and registers supported SATA disks as boot candidates. Boot discovery uses polled
slot-0 DMA. After interrupt-controller initialization, a selected AHCI disk with MSI is
driven by interrupts, through a FIFO that keeps requests in the order they were submitted;
otherwise it remains polled. On such a disk reads are queued at the drive with NCQ
(`READ FPDMA QUEUED`, one tag a request, up to the depth both the controller and the drive
support). A write is not queued: it has the drive to itself, in command slot 0, and
completes only after `FLUSH CACHE EXT`, because the drive does not advertise FUA. So does
a read that needs the bounce frame. Queued and non-queued commands are never outstanding
together. Build with `EXO_BLOCK_POLL_ONLY` to force polling, or with `EXO_AHCI_NO_NCQ` to
keep the interrupt-driven port to one command at a time. The boot log names the mode in
use: `[BLOCK] Backend: ata-pio`, `ahci-polled`, `ahci-irq` (one command at a time) or
`ahci-ncq` (on RISC-V and ARM, `virtio-blk` or `virtio-blk-irq`).

Interrupt-driven syscalls pin user frames where possible and use a per-port bounce frame
for unaligned sector boundaries. Buffers without pinnable frame capabilities use temporary
kernel staging pages, with read copy-out when the task resumes. The watchdog quarantines
ports on errors or a 30-second command timeout. If the command engine cannot be stopped,
the active request and its frames remain retained until the engine stops.

`sys_block_bind_cq` registers one writable, page-aligned frame and a caller-owned mailbox
doorbell per task. `sys_block_submit` accepts a `user_block_req` from
`ports/outbound/block_cq.h`, checks disk rights and bounds, and pins up to eight sectors in
one frame. Each accepted request reserves space in the 64-entry completion ring; consumers
drain it after a doorbell, which can coalesce. A task may have at most 32 requests in flight
(`BLOCK_PER_CQ_LIMIT`), and the kernel pool holds that quota for each of the 8 possible
filesystem workers, so one worker cannot starve another. A full ring, a task at its quota
or an exhausted pool returns `-EAGAIN`, and
PIO or non-MSI AHCI returns `-ENOTSUP`. The CQ and DMA pins survive task exit until their
requests finish or the port is safely quiesced. Writes complete after the flush. Reads
that map to whole sectors in aligned frames are with the drive several at a time; a write
waits until the drive holds nothing and holds back what follows it.

This is tested with QEMU, not physical hardware. Hot-plug is not implemented, and only
reads are queued. Only the selected boot disk is interrupt-driven.

AHCI test commands are in [TESTING.md](TESTING.md#ahci).

---

## Licence

Copyright (c) 2026 David J. Siembab.

This system is **source-available**, under the [PolyForm Strict License 1.0.0](LICENSE). You may read it, build it and run it for a noncommercial purpose, as that licence defines one. You may not distribute it, and you may not make changes or new works based on it. It is not open source.

**For a commercial licence, or a licence to distribute or change the code**, see [COMMERCIAL.md](COMMERCIAL.md): what needs one, what does not, and how to ask. The copyright notice is in [NOTICE](NOTICE).

One part is not under those terms: the glyphs of the display driver's font (`adapters/user/drivers/font_8x16.h`) are Spleen 8x16 by Frederic Cambus, under the BSD 2-Clause licence, whose text is kept in that file.
