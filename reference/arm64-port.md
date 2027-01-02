# The 64-bit ARM port: what the machine's rules are

Looked up on 2026-12-27, before planning the port to QEMU's `virt` machine for 64-bit
ARM. Six questions, each a place where a wrong assumption costs a day. Each had a
plausible answer before anything was looked up; the answers are checked here against QEMU
itself (version 11.1.3, the one installed) and its documentation, and where the plausible
answer was wrong it says so, in italics, so that the wrong version is not picked up again.

Most of this was not read but measured: QEMU was asked for its device tree
(`-machine dumpdtb=`), and a probe of sixty lines of assembly was booted on it that
prints the state it is entered in and the CPU's identification registers. The probe is
in `arm64-probe/`; to run it:

    aarch64-linux-gnu-gcc -c probe.S -o probe.o
    aarch64-linux-gnu-ld -T probe.ld probe.o -o probe.elf
    qemu-system-aarch64 -machine virt -cpu max -m 256M -display none \
        -serial file:probe.log -kernel probe.elf        # stop it after a second

## 1. How the kernel is entered

**Measured** (ELF kernel, `-machine virt`, any `-cpu`): `CurrentEL` reads 4, which is
EL1; `SPSel` is 1; `DAIF` is 0x3c0, every interrupt masked; `SCTLR_EL1` is 0x00c50838,
MMU and both caches off; the kernel is entered at its ELF entry (0x40200000 as linked).
**`x0` is 0.** The device tree is not passed in a register: it lies at the start of RAM,
where the word at 0x40000000 reads as the tree's magic number.

QEMU's page on the machine says the same (`docs/system/arm/virt.rst`):

> For guests using the Linux kernel boot protocol (this means any non-ELF file passed to
> the QEMU `-kernel` option) the address of the DTB is passed in a register (`r2` for
> 32-bit guests, or `x0` for 64-bit guests)
>
> For guests booting as "bare-metal" (any other kind of boot), the DTB is at the start of
> RAM (0x4000_0000)

and that only two addresses may be relied on, flash at 0 and RAM at 0x4000_0000: "All
other information about device locations may change between QEMU versions, so guest code
must look in the DTB."

*Not so: that `x0` holds the tree's address for an ELF kernel. It does not.*
A kernel that wants it in `x0` must be a Linux `Image` (the header is in Linux's
`Documentation/arch/arm64/booting.rst`, which also requires the MMU off, interrupts
masked and EL2 or EL1). An ELF kernel takes the tree from the start of RAM, so it must
not be linked there: 0x40200000 leaves the first 2 MiB to the tree, which QEMU pads to
1 MiB.

With `-machine virt,virtualization=on` the probe is entered at EL2 (`CurrentEL` 8). The
port is for EL1; a kernel entered anywhere else should say so and stop.

## 2. Starting the other CPUs

**From the device tree:** `/psci` has `method = "hvc"` and `cpu_on = <0xc4000003>`; every
`/cpus/cpu@N` has `enable-method = "psci"` and `reg` = N (0 to 3 for four CPUs). With
`virtualization=on` the method reads `"smc"`. So the method is read from the tree, never
assumed. The number agrees with Linux's `include/uapi/linux/psci.h`
(`PSCI_0_2_FN64_CPU_ON` = 0x84000000 + 0x40000000 + 3); its results there are 0 for
success, -2 invalid parameters, -4 already on. Arguments: the function in `x0`, the
target CPU's `reg` in `x1`, the entry address in `x2`, a value handed to the started CPU
in `x3`.

## 3. The interrupt controller

**From the device tree:** `/intc@8000000` is `compatible = "arm,cortex-a15-gic"`, which
is a GICv2, with the distributor at 0x0800_0000 and the CPU interface at 0x0801_0000,
64 KiB each. QEMU's page: "`2` GICv2. Note that this limits the number of CPUs to 8",
which is this kernel's limit too. An interrupt in the tree is three cells: 0 for a
shared line or 1 for a per-CPU one, the line's number within its kind, and its trigger.
The serial port is shared line 1, the first virtio transport shared line 16, the timer
per-CPU lines 13, 14, 11 and 10 (secure, non-secure, virtual, hypervisor). In the
controller's own numbering a shared line n is 32 + n and a per-CPU line n is 16 + n.

## 4. Page tables

Not measured yet; nothing was built that turns paging on. What is known from the
architecture: two table roots, `TTBR0_EL1` for addresses whose top bits are zero and
`TTBR1_EL1` for those whose top bits are one, the split set in `TCR_EL1`. RAM begins at
0x4000_0000, which is where this system's programs live, so the kernel cannot have RAM
at its own addresses as it does on the PC and on RISC-V: it goes in the upper half, with
`arch_phys_ptr()` adding the offset, and each task's root is the lower half alone.
Flushing the whole TLB on every switch of task goes with that if every task shares one
address-space ID; it is a cost to measure, not a rule.

## 5. The user-access window

**Measured, which CPU has it:** `ID_AA64MMFR1_EL1` bits 23 to 20 say whether the CPU has
PAN, the bit that forbids the kernel a task's pages.

| `-cpu` | the field | PAN |
|---|---|---|
| `max` | 3 | yes |
| `cortex-a76` | 2 | yes |
| `neoverse-n1` | 2 | yes |
| `cortex-a57` | 0 | no |
| `cortex-a72` | 0 | no |

*Not so: that `cortex-a72` is a CPU with PAN. It has none.* `SCTLR_EL1` is
entered with bit 23 (SPAN) set, so PAN is not raised on entry to the kernel until the
kernel clears that bit. The window is then `msr pan, #0` to open and `msr pan, #1` to
close. As on the PC, where the window is SMAP if the CPU has it, the port uses PAN if the
CPU has it; the tests run on `-cpu max`, where it does, and where the emulator enforces
it, which it does not for SMAP on the PC.

## 6. Randomness at boot

**From the device tree:** `/chosen` has `rng-seed`, 32 bytes, on a machine started with
no random-number device at all. QEMU's page: `dtb-randomness` "Set `on`/`off` to pass
random seeds via the guest DTB rng-seed and kaslr-seed nodes ... The default is `on`."
That is the source the RISC-V port uses, so the two ports are alike. *Not so: that the
seed needs a virtio random-number device. It is there without one.*

**Measured, which CPU has the instruction:** `ID_AA64ISAR0_EL1` bits 63 to 60 say
whether the CPU has `RNDR`. Only `max` has it (1); `cortex-a57`, `cortex-a72`,
`cortex-a76` and `neoverse-n1` read 0. *Not so: that `cortex-a76` and `neoverse-n1`
have it. Neither does.*

## Also measured, for the plan

* The counter's frequency, `CNTFRQ_EL0`: 1,000,000,000 on `max`, 62,500,000 on the
  Cortex models. It is read, not assumed.
* `-append` reaches `/chosen/bootargs` for an ELF kernel, so the boot disk can be named
  with `boot_vol=` as on RISC-V.
* The virtio devices sit behind the last transports, not the first: a disk, a keyboard
  and a display given in that order are at 0x0a00_3e00, 0x0a00_3c00 and 0x0a00_3a00, of
  32 transports from 0x0a00_0000, 0x200 apart. The kernel finds a device by asking each
  transport, as it does on RISC-V.
* The serial port is a PL011 at 0x0900_0000, not a 16550: the console and the serial
  input driver are new.
* The CPU nodes say `compatible = "arm,cortex-a57"` whatever `-cpu` was given.

## Measured while writing the first stage (2026-12-27)

The kernel's first slice (`adapters/arch/arm_64`, boot to the storage check) was booted
with a few lines added in a scratch copy to print what it had set up. What that showed:

* **A Linux image is handed the tree somewhere else.** Behind the 64-byte header of a
  Linux arm64 image (`papers/linux-6.6-arm64-booting.rst`, "Call the kernel image"),
  QEMU loads the flat kernel at RAM's start plus the header's `text_offset` and enters
  it with `x0` = 0x4800_0000 at 256 MiB of RAM: the device tree's address, and not the
  start of RAM. For an ELF image `x0` is 0 and the tree is at 0x4000_0000, as section 1
  says. QEMU took a `text_offset` of 0x1F_FFC0, which is no multiple of 2 MiB; the
  protocol does not promise that of a loader.
* **The PL011 comes out of reset disabled, and QEMU's sends anyway.** `UARTCR` read
  0x300 before the kernel touched it: transmitter and receiver enabled, the port itself
  (bit 0) not. The line the entry stub prints above EL1, which enables nothing, appears
  all the same. The PL011's manual has a disabled port send nothing, so the kernel sets
  the bit; no real one has been tried.
* **After set-up:** `PSTATE.PAN` reads set on `max`; `SCTLR_EL1` 0x45183D (paging and
  both caches on, bit 23, SPAN, clear); `TCR_EL1` 0x5_B519_3599 (both halves 39 bits,
  physical addresses 48 bits, bit 7, EPD0, set).
* **The lower half is closed.** A kernel write to 0x4020_0000, the kernel's own load
  address, where the stub had run a moment before: data abort in the kernel (class
  0x25), `FAR_EL1` 0x4020_0000, syndrome 0x9600_0044 (a write, translation fault at
  level 0).
* **Atomic operations are library calls unless told otherwise.** This GCC
  (`aarch64-linux-gnu-gcc`) compiles `__atomic_test_and_set()` to a call to
  `__aarch64_swp1_acq` in libgcc, which picks an ARMv8.1 instruction at run time if the
  CPU has it. There is no libgcc in the kernel: the link failed, loudly.
  `-mno-outline-atomics` makes each the ARMv8.0 load-exclusive and store-exclusive pair
  in place.
* **Without a device tree the stop is the entropy pool's.** `kmain()` asks for hardware
  randomness before it asks the architecture about the CPU, and on this machine that is
  the tree's seed: a kernel that cannot find its tree halts with `SECURITY PANIC`, before
  the line that would say there is no tree. Loud either way. The order is `kmain()`'s,
  which RISC-V shares; it was seen on ARM only.

## Before and after: code moved out of the RISC-V adapter for the port

Two moves made RISC-V's device-tree code the code of every machine with a device tree.
Each should change nothing on RISC-V, and that is what was checked. The second was
asked for as a comparison of the results before and after (2026-12-27),
and that is now how such a move is checked: `TESTING.md`, "Before and after", has the
method.

**The memory map, the random seed and the boot volume** (`1981fb7`, stage 0). Checked
after the move only: RISC-V's suite and the router suite at 4 CPUs passed, as they had on
the commit before. No run of the commit before was made beside it, and no output was
compared.

**The virtio disk discovery** (`adapters/arch/riscv_64/storage.c` to
`adapters/arch/arch_common/tree_storage.c`; the interrupt line a node names is now read by a
function the architecture supplies, `machine_interrupt_line()`). Before is an untouched
copy of `112ff96` (`git archive`), after the working tree; the same commands on each, one
after the other, on 2026-12-27:

| | Before | After |
| :--- | :--- | :--- |
| `make ARCH=riscv_64` | exit 0, no warning | exit 0, no warning |
| `python3 tests/riscv_boot_qemu.py` | passed, 71.7 s | passed, 71.4 s |
| `ARCH=riscv_64 python3 tests/fs_router_qemu.py --cpus 4 --normal-build` | passed, 8.4 s | passed, 8.4 s |
| `kernel.elf`: text, data, bss | 53,484, 64, 262,384 | 53,532, 64, 262,384 |
| the suite's clock test, a 1 s delay and a 1 s timed-out wait | 1.000 s, 1.000 s | 1.000 s, 1.000 s |

The suite prints 67 lines. With the times masked, 61 are the same on both sides. The six
that differ:

* Five quote the disk's volume ID, which the Makefile draws at random for every image.
* One is a count: "1561 bytes printed, 5 calls into the firmware" before, 6 after. The
  count is of the kernel's calls into OpenSBI during one boot to the prompt ("the clock,
  the other CPUs", says the suite's comment). Ten boots of each side: before 5, 6 and 7
  calls (4, 5 and 1 boots), after 5 and 6 (5 and 5). It varies on one kernel; the two
  sides overlap. Which call it is that a boot makes once more or less was not looked at;
  the tick is set through the firmware each time it is wanted, which would do it.

The 48 bytes of code are the new function and its call, where the read was inline.
Not compared: the suites on the PC, which do not build the moved file, and the other
RISC-V suites of the regression, which run at the end of the group.

**The same move, corrected** (the transport's address need not start a page; see the
next section for why). Before is commit `5266b4a`, whose output is the "after" column
above; after is the corrected tree, the same two commands:

| | Before (`5266b4a`) | After |
| :--- | :--- | :--- |
| `python3 tests/riscv_boot_qemu.py` | passed | passed |
| the router suite on RISC-V, 4 CPUs | passed | passed |
| `kernel.elf`: text, data, bss | 53,532, 64, 262,384 | 53,540, 64, 262,384 |

The suite's 67 lines are the same with the times, the volume IDs and the count of
firmware calls masked (6 calls in this run). The 8 bytes are the page test that
RISC-V's list of devices for tasks now makes itself.

**The hand-over to the first task** (`ports/inbound/first_task.c`: one function,
`exo_first_task_start()`, where the PC's and RISC-V's boot code each had the same dozen
lines, which ARM would have had a third time). Before is an untouched copy of `fbfbbe0`,
after the working tree, 2026-12-27:

| | Before | After |
| :--- | :--- | :--- |
| PC: `fs_router_qemu.py --cpus 4 --normal-build --ahci --ahci-irq --kvm` | passed | passed |
| PC: `fs_router_qemu.py --cpus 1 --no-apic --normal-build` | passed | passed |
| PC: `ahci_probe_qemu.py --cpus 1`, a test build that starts a second task in that code | passed | passed |
| RISC-V: `riscv_boot_qemu.py` | passed | passed |
| RISC-V: the router suite, 4 CPUs | passed | passed |
| PC `kernel.elf` text | 51,216 | 51,232 |
| RISC-V `kernel.elf` text | 53,540 | 53,552 |

Each suite prints the same lines on both sides, with the times and volume IDs masked,
but for the count of firmware calls again: 5 against 6 in the ordinary boot, 1,799
against 1,800 in the boot that prints through the firmware. In the PC's probe build the
second task is now created after init has been handed its capabilities, where it was
created between the two steps; the test's output is the same. Not compared: the PC's
`EXO_AHCI_MSI_TEST` build, which was only built.

**The console's input driver and init** (stage 3: the body of RISC-V's 16550 driver is
`adapters/user/drivers/serial_input.h` now, shared with ARM's PL011 driver; init asks
whether a device is a serial port of either kind; `ports/outbound/devices.h` has one kind
of device more). Before is an untouched copy of `44a0ce6`, after the working tree,
2026-12-27:

| | Before | After |
| :--- | :--- | :--- |
| PC: `fs_router_qemu.py --cpus 4 --normal-build --ahci --ahci-irq --kvm` | passed | passed |
| PC: `fs_router_qemu.py --cpus 1 --no-apic --normal-build` | passed | passed |
| RISC-V: `riscv_boot_qemu.py`, which types through the 16550 driver | passed | passed |
| RISC-V: the router suite, 4 CPUs | passed | passed |
| PC `kernel.elf` text | 51,232 | 51,242 |
| RISC-V `kernel.elf` text | 53,552 | 53,592 |

Every suite prints the same lines on both sides (67 for the RISC-V suite), with the
times, the volume IDs and the counts of firmware calls masked.

**A device's registers need not start a page** (stage 4: `exo_cap_bind_page()` maps the
page a `CAP_MMIO` capability's address is in; init and the two virtio drivers add the
offset with `exo_registers_at()`; the list of virtio devices for tasks is
`adapters/arch/arch_common/tree_devices.c` and init's part for them `init_virtio.h`, both
taken out of RISC-V's files; the display driver fills a rectangle a field at a time).
Before is an untouched copy of `164e09f`, after the working tree, 2026-12-27:

| | Before | After |
| :--- | :--- | :--- |
| PC: `fs_router_qemu.py --cpus 4 --normal-build --ahci --ahci-irq --kvm` | passed | passed |
| PC: `fs_router_qemu.py --cpus 1 --no-apic --normal-build` | passed | passed |
| PC: `user_fault_qemu.py --cpus 4 --kvm`, which builds a program with the reported linker | passed | passed |
| PC: `ipc_sender_qemu.py --cpus 4 --kvm` | passed | passed |
| RISC-V: `riscv_boot_qemu.py`, with its keyboard and display cases | passed | passed |
| RISC-V: the router suite, 4 CPUs, typed on the virtio keyboard with the display | passed | passed |
| RISC-V: `user_fault_qemu.py --cpus 1` | passed | passed |
| RISC-V: `exofs_sharded_qemu.py --cpus 4` | passed | passed |
| PC `kernel.elf` text | 51,242 | 51,260 |
| RISC-V `kernel.elf` text | 53,592 | 53,748 |

Every suite prints the same lines on both sides (67 for the RISC-V suite), with the
times, the volume IDs and the counts of firmware calls masked. Run before the runner's
new alarm and the device-list host test were written; those were then tried on a sample
of suites on all three machines.

## Measured while writing the second stage (2026-12-27)

Page tables for tasks, all of RAM mapped, and the virtio disk.

* **A transport does not start a page here.** The 32 virtio transports are 0x200 apart
  from 0x0a00_0000 (written in "Also measured, for the plan" above, before any code).
  The disk search taken over from RISC-V refused a transport whose registers did not
  start a page, which on RISC-V's machine none fails: on ARM 28 of the 32 were refused
  with `[BLOCK] A virtio transport could not be examined.`, the disk's (0x0a00_3e00)
  among them, and the boot stopped, loudly, as incomplete. The number was in this note
  and was not connected to the check when the code was moved. The check now asks what
  the kernel's driver needs (registers it has mapped, aligned for a 32-bit word);
  RISC-V's list of devices for tasks asks for the page itself, because a page is what a
  task is handed.
* **Eight transports share a page, which matters once drivers are tasks.** A disk, a
  keyboard and a display attached in that order are at 0x0a00_3e00, 0x0a00_3c00 and
  0x0a00_3a00: one page. A task that is handed the page of its keyboard's registers has
  the disk's registers too. Nothing is handed out yet; the question is the next stage's
  to decide.
* **The order disks are examined in.** QEMU fills the transports from the last one
  down; the tree lists them upwards, and so the kernel examines the disk attached last
  first. With nine disks the one attached first is the ninth, which the block layer has
  no room to keep apart.
* **The kernel's own tables, read back** (a scratch copy with a few lines added, 256 MiB
  and 2 GiB): `TTBR1_EL1` 0x4023_A000 and `TTBR0_EL1` 0x4023_9000, the addresses of the
  kernel's two tables; `TCR_EL1` 0x5_B519_3519, bit 7 clear again. With 2 GiB the last
  byte of RAM, 0xBFFF_FFFF, reads through the upper half, which the entry stub's table
  could not reach. A kernel write to 0x4020_0000 in the lower half: data abort, syndrome
  0x9600_0045 (a write, translation fault at the root, which the manual calls level 1).
  A read one byte past RAM's last gigabyte, at 0xFFFF_FF80_C000_0000: data abort,
  syndrome 0x9600_0005, the same fault on a read.
* **What the lists of broken versions found.** `tests/broken_versions/arm_mmu.py`,
  45 versions: 43 caught on the first run. The two missed took the range check out of
  the lookup and out of the unmap; the test had tried an address outside the half only
  where its low 39 bits name an unmapped page. RISC-V's page-table test has the same
  shape and missed the same two; both tests have the case now.

## Measured while writing the third stage (2026-12-27)

Traps from user mode, the interrupt controller, the timer, the first task, and from
there the whole system on one CPU with a serial console.

* **It came up on the first boot,** once it built. What did not build, or built wrongly,
  is the list that follows; nothing in the kernel had to be found by debugging.
* **The linker lays a program out for 64 KiB pages.** `aarch64-linux-gnu-ld` aligns a
  program's segments in the file to its maximum page size, 64 KiB: the shell came out
  at 90,880 bytes, most of it padding, and the build's 32 KiB limit refused it. With
  `-z max-page-size=4096` it is 29,440 (25,224 on the PC, 25,328 on RISC-V).
* **A changed linker option relinked nothing.** After that option was added, `make`
  left standing the programs it had already linked the old way (70,320 bytes each where
  8,880 was right), and the filesystem image was refused as full. The build's record of
  what its objects were made with now includes the linker and its options.
* **The built-in image is out of reach of a nearby address.** The kernel is linked at
  0xFFFF_FF80_4020_0000 and the image the first task runs from at 0x4000_0000. The
  kernel's one reference into it is read from a word of data (`boot_tasks.c`); it
  linked without complaint that way and was not tried the other way.
* **PAN works as the kernel's SMAP does.** With the two instructions of the user-access
  window taken out, the kernel's first write to a task's memory faulted: data abort in
  the kernel, address 0x5000_0E00 (the new task's stack page), syndrome 0x9600_004F, a
  write refused for permission at the last level of the table. With the window whole,
  every boot of the suite runs with PAN on (`-cpu max`).
* **An interrupt line that a task serves is held back by disabling it.** Without that
  the suite stops at the first typed line: the port's receiver keeps its line up until
  the driver, a task, has read the byte, and the line interrupts again the moment the
  kernel says it is done with it.
* **A tick not asked for again is an interrupt storm,** as is an interrupt never said to
  be served: both stop the boot before the router is ready.
* **On one CPU the controller ignores where a shared line is sent.** The boot ran
  identically with that register never written. With four CPUs in the machine, of
  which the kernel uses one, the disk's first interrupt never arrives without it.
* **An idle prompt takes no interrupt:** 0 in three seconds by the emulator's record of
  exceptions, against 296 for a copy whose paused tick went on. A whole boot to the
  prompt and six idle seconds took 1,681 syscalls and 44 interrupts.
* **Not measured:** whether QEMU's devices raise their lines as levels or as edges. The
  tree says edge for the virtio transports and level for the serial port; the
  controller is left as it is at reset, and both work. Which is why is not established.

## Measured while writing the fourth stage (2026-12-27)

The keyboard and the display on ARM, under the decision on the shared page, and the
PC's suites.

* **Three devices in one page.** With a disk, a keyboard and a display attached, init
  drives the keyboard at 0x0a00_3c00 and the display at 0x0a00_3a00, each through the
  page at 0x0a00_3000 that also holds the disk's registers at 0x0a00_3e00. It booted to
  the prompt on the first try once the registers' offset was added in three places.
* **A boot takes a third of a second.** The worker-crash suite, which builds a program,
  makes a filesystem and a disk, boots, and waits for a worker to be killed and
  reported, takes 0.30 s of wall time on ARM. The twelve suites together take about
  two minutes, most of it keys held down.
* **For ARM alone the compiler calls `memcpy()` for a 16-byte rectangle** assigned from a
  constant in the display driver (`bl memcpy` with a length of 16 from `.rodata`). On
  RISC-V and on the PC the same line is copied in place.
* **A display's driver that cannot find its device does not stop the boot.** It prints
  `[virtio gpu] ERROR: The device is not a GPU this driver can drive.`, exits with
  status 1, and init, which has its doorbell by then, goes on to say
  `[init] Display: virtio_gpu.`; the shell writes cells nobody draws. Loud on the
  console and, since this stage, a failure of every suite; the system itself still
  carries on. Written down as an open item.

## Measured while writing the fifth stage (2026-12-27)

The other CPUs.

* **They came up on the first boot:** 4 and 8 CPUs online, and the prompt. A started CPU
  enters at the address the kernel is loaded at with paging off, as the boot CPU did,
  and reuses the entry stub's lower table for the step up; that table still maps the
  gigabyte at its own addresses long after the boot CPU has stopped using it.
* **Each started CPU, read back** (a scratch copy with one line added, four CPUs):
  `PSTATE.PAN` set; `SCTLR_EL1` 0x45183D and `TCR_EL1` 0x5_B519_3519, as the boot CPU
  has them; `TTBR0_EL1` and `TTBR1_EL1` the kernel's two tables; and the bit the
  interrupt controller names it by, 2, 4 and 8 for CPUs 1, 2 and 3. No test can see
  PAN on a started CPU: a kernel that leaves it off there passes everything.
* **On a machine with one CPU the controller names no CPU.** The register a CPU reads
  its own bit from reads 0. The first version took that for "no way to call another
  CPU" and said so on every one-CPU boot, where there is none to call. It speaks now
  only when the tree lists a CPU it cannot start.
* **Three busy tasks on four CPUs keep 2.98 host CPUs busy.** With calls between CPUs
  broken in any of four ways they keep 0.99 to 1.01: the other CPUs never learn there is
  work. The emulator runs each guest CPU on a host thread of its own for this guest.
* **The check for this already existed.** "At least 2.5 host CPUs busy across 3 tasks"
  is `tasks_run_on_several_cpus()` in `tests/riscv_boot_qemu.py` (`BUSY_FLOOR`). The
  working notes said for a while that no such test had been looked for; it had not, and
  it existed.
* **An idle prompt on four CPUs takes no interrupt on any of them** in three seconds.

## The group against `main`: the regression, and one file in the wrong place (2026-12-27)

**The full regression on `554d3c7`:** 186 of 186 steps in 24 min 16 s, on the PC, RISC-V
and ARM.

**The syscall and IPC microbenchmark against `main`** (`tests/ipc_bench_against.py main`,
KVM, cycles, median and range). No line of the syscall path was changed by the port; it
was run because a new kernel object moves the code after it.

| | `main` | `554d3c7` | with the object moved |
| :--- | :--- | :--- | :--- |
| 1 CPU, `sync_ipc`, 2 rounds | 4018 (4005-4065) | 4087 (4081-4105), apart | |
| 1 CPU, `sync_ipc`, 6 rounds | 4004 (3984-4056) | 4088 (4065-4165), apart | |
| 1 CPU, `sync_ipc`, 6 rounds | 4007 (3988-4051) | | 4024 (4006-4042), overlapping |
| 4 CPUs, `sync_ipc`, 6 rounds | 35396 (34769-35895) | 35376 (34389-36982) | 35210 (34599-36111) |

Every other operation's ranges overlapped in all three runs. What was found, in order:

* The placement test (`TESTING.md`: each kernel linked at four placements 16 bytes apart)
  did not explain it: `main`'s four medians for `sync_ipc` at 1 CPU were 3986 to 4034 and
  the branch's 4053 to 4092. The other operations' sets overlapped.
* The two kernels' symbol tables did. From `exo_user_string_length` on, which is the
  first function of the syscall sources, every function was 333 bytes further on than
  in `main`'s kernel: `first_task.o`, the hand-over to the first task, had been named
  in `KERNEL_OBJS` just before them. 333 is 13 more than a multiple of 16, which a
  placement test in 16-byte steps keeps as it is.
* Named after the machine's objects, the file leaves the syscall sources 16 bytes from
  where `main` has them (the 16 are `cap.c`'s new mask), and the difference is gone.
* The first try at that measured nothing: the same objects in another order did not
  make `make` relink the kernel. The symbol table, read before the benchmark was run,
  showed the old layout. The kernel now depends on the two makefiles.
