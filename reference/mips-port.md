# The MIPS port: what the machine's rules are

Looked up on 2027-01-02, before and while writing the port to QEMU's Malta board for
64-bit MIPS. Almost all of it is read from QEMU 11.1.4's own source, the version
installed here (GPL-2.0-or-later: read, nothing copied), and some from Linux's code for
the same board (GPL-2.0, its `master` of that day: likewise); both are in `papers/qemu-mips/`, and a line number below is a line of
the file there. Where the kernel was later seen to agree, that is said at the end, under
"Seen on the machine".

## 1. How the kernel is entered, and what it is told

QEMU loads the kernel's ELF file and puts a stand-in for the firmware in front of it
(`hw_mips_malta.c`). It enters the kernel in kernel mode with four registers set: the
number of arguments, two tables of 32-bit pointers to strings, and the size of RAM below
256 MiB (lines 671 to 681). The tables and the strings lie at physical `0x2000` (line 65),
in 16 entries with 256 bytes for each string (lines 67, 68).

* The kernel's command line is the second argument (lines 924 to 933).
* The environment is pairs of strings, a name and then its value: `memsize`, `ememsize`,
  `modetty0`, `rngseed` (lines 935 to 950).
* **`rngseed` is 64 hexadecimal digits of fresh randomness**, made anew at each reset
  (lines 944 to 956). So a kernel needs no seed on its command line.

It also moves the PCI bridge's registers to `0x1BE00000` and opens its window of I/O
ports at `0x18000000` (lines 628 to 645), where the kernel then finds them.

## 2. Processors

* `I6400` is release 6 of the 64-bit architecture (`target_mips_cpu-defs.c.inc`, line
  744). It can keep a page from being read or executed (`RXI`), can empty its translation
  buffer with one instruction (`IE` 3), and has six spare registers for a kernel
  (`KScrExist` 0xFC). The bits that turn the page protection on are set from the start and
  cannot be changed (`CP0_PageGrain`, and only `ELPA` in its mask).
* **The page tables are the kernel's.** The CPU has a buffer of translations and raises an
  exception for every address that is not in it. There is nothing like the access window
  of other CPUs (`SMAP`, `PAN`, `SUM`): the kernel can always reach a task's pages.
* **The emulator runs the CPUs of a 64-bit guest one after the other on one thread of the
  host**: `mttcg_supported = TARGET_LONG_BITS == 32` (`target_mips_cpu.c`, line 653). So a
  race between two CPUs shows less readily here than on the other machines, and how much
  of the host a guest uses does not say on how many CPUs its tasks run.
* With more than one CPU the board is built around a "coherent processing system" (line
  1067): a register block that says how many cores there are, a power controller that
  starts one, and an interrupt controller for calls between them. With one CPU there is
  none of it, and a read of where it would be is a bus error
  (`target_mips_tcg_op_helper.c`, lines 344 to 358).

## 3. Time

The CPU's counter has 32 bits and goes at half the CPU's rate; that rate is 320 MHz here
(`hw_mips_malta.c`, line 1270), and nothing tells the kernel. Here it is measured against
the PC's timer chip. Every CPU's counter goes at one rate but begins at 1 when that CPU is
reset (`target_mips_cpu.c`, line 385), so a CPU started later is behind. What all CPUs read
alike is the counter of the interrupt controller, which a board with several CPUs has: 100 MHz
here, its low 32 bits only (`hw_timer_mips_gictimer.c`, `mips_gictimer_get_sh_count()`).

## 4. Devices

* The disks are behind a PC's IDE controller (PIIX4) on the PCI bus, at a PC's ports. Its
  chip has a USB controller too, which the property `has-usb` takes away
  (`hw_isa_piix.c`, lines 357 and 417).
* Interrupts go through a PC's two 8259s, whose one output is an input of the CPU, or line
  3 of the interrupt controller when there is more than one CPU (`hw_mips_malta.c`, lines
  1041 and 1060). Which line it was is asked with the 8259's poll command
  (`hw_intc_i8259.c`, lines 247 and 327 to 335).
* The console is the first serial port, a 16550 at a PC's port `0x3F8`, line 4. All I/O
  ports lie in one stretch of memory, the disk's in the same page as the serial port's,
  so a task cannot be given the serial port's alone.

## 5. What was concluded for this kernel

* The seed is read from the environment, once, and the text is overwritten.
* No address-space numbers: every change of a page or of a space empties the translation
  buffer. Nothing has been measured.
* The console is typed at on the serial port. The board has a PC's keyboard controller as
  well, but no display that this system drives, and nobody types where there is nothing to
  read.
* A controller the kernel cannot look behind ends the boot, as on a PC, so the emulator is
  started without the USB controller.

## Seen on the machine

On QEMU 11.1.4, 2027-01-02.

* The seed, the command line and the memory size are where section 1 says; with 2 GiB of
  memory as with 64 MiB.
* **The status register's `UX` is kept only if `SX` is set, and `SX` only if `KX` is**, on a
  CPU of release 6 (`target_mips_system_cp0.c`, `cpu_mips_store_status()`). The port had
  set the first and the last, and its first task's first instruction, a 64-bit one, was
  refused. Not looked up before: nothing read had named the rule.
* **Two CPUs' counters do not agree** (section 3). That was written here as "computed from one
  clock", which is so and beside the point: each has its own beginning. The kernel checked
  it, and stopped.
* The floating-point control register reads as `0x000C0000` when nothing is set: two bits
  that say how NaNs are written (`target_mips_cpu-defs.c.inc`, `CP1_fcr31`).
* The counter's rate comes out at 159 to 160 cycles a microsecond, the interrupt
  controller's at 99 to 100.
* One host thread runs all CPUs: see section 2. The suites that stumbled over it are named in
  `TESTING.md`.
