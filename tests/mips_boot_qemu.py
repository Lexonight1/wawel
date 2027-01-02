#!/usr/bin/env python3
"""The MIPS system on QEMU's Malta board, on one to eight CPUs, with its serial console.

It builds the system (make ARCH=mips_64) and boots it: the kernel in the cached view of
physical memory, its memory, random seed and boot volume from the strings the firmware
leaves, the cycle counter's rate measured against the board's timer chip, its boot disk
found behind the PC chip's IDE controller, paging by its own tables, traps and interrupts,
the other CPUs, and from there the shell with its filesystem services, typed at through the
serial port. It boots on two models of CPU and with different amounts of memory; with no
disk, and with the wrong one; and with what the kernel cannot look at, where it must refuse,
because a second boot disk might be there: a disk in any place but the first, a USB
controller, a second disk controller, a CD. Then three test builds: a fault in the kernel on purpose
(-DEXO_KERNEL_FAULT_TEST), messages passed between the CPUs (-DEXO_MAILBOX_TEST), and the
kernel clock timed against the host's (-DEXO_CLOCK_TEST). It leaves the normal build in place
and does not touch the other machines'.

That nothing ticks at the idle prompt is tests/idle_qemu.py's to show, and that tasks run on
several CPUs tests/trace_qemu.py's: the emulator runs this machine's CPUs in turn on one
thread, so how much of the host it uses says nothing of that.
"""
import os
import subprocess
import tempfile

os.environ.setdefault("ARCH", "mips_64")
from qemu_board import ARCH, IMAGE, MALTA, QEMU, BUILD, make, malta_options  # noqa: E402  (after ARCH is said)
from riscv_boot_qemu import make_disk, volume_of  # noqa: E402
from serial_guest import ALARMS, SerialGuest  # noqa: E402

REFUSED = b"[BLOCK] FATAL: refusing disk access."
NO_MATCH = b"[BLOCK] No matching boot disk."
UNNAMED = b"[BLOCK] Invalid boot volume identity."
INCOMPLETE = b"[BLOCK] Incomplete boot disk discovery or read failure"
SELECTED = b"[BLOCK] Boot disk selected."
BACKEND = b"[BLOCK] Backend: ata-pio"
INPUT_SERIAL = b"[init] Console input: com1_driver."
NO_DISPLAY = b"[shell.elf] No display on this machine; console output only."
PROMPT = b"exo> "
CLOCK_TOLERANCE = (0.97, 1.20)  # never early; late by at most what a busy host adds
CPU_COUNTS = (1, 4)
USUAL, OTHER = "I6400", "I6500"
# What a write to the address EXO_KERNEL_FAULT_TEST_ADDR (exception.c) is reported as.
KERNEL_FAULT = (b"(Page fault (store))", b"address=0x0000000010000000")
# The four places of a disk: first and second on each of the controller's two channels.
PLACES = ("the first disk", "the second", "the first of the second channel", "the second of it")


def build(flags=""):
    make(f"EXTRA_CFLAGS={flags}", stdout=subprocess.DEVNULL)


class Guest(SerialGuest):
    """One boot of the system on the Malta board."""

    def __init__(self, bootargs=None, memory="256M", cpu=USUAL, disks=(), cpus=1, usb=False, more=(),
                 alarms=ALARMS):
        """`disks` are images in the four places, None for an empty one. `more` are further
        options of the emulator's."""
        command = [QEMU, *malta_options(cpu, memory, usb), "-smp", str(cpus), "-kernel", f"{BUILD}/kernel.elf",
                   "-display", "none", "-serial", "stdio", "-monitor", "none", "-no-reboot", *more]
        if bootargs is not None:
            command += ["-append", bootargs]
        for place, image in enumerate(disks):
            if image:  # a snapshot: nothing a boot writes reaches the image
                command += ["-drive", f"if=ide,index={place},media=disk,format=raw,file={image},snapshot=on"]
        super().__init__(command, alarms)


def online(cpus):
    return f"[SMP] CPUs online: 0x{cpus:016X}".encode()


def boot_reaches_the_shell(volume, memory="256M", cpu=USUAL, cpus=1):
    """Every line of a boot, in order, to the prompt."""
    with Guest(f"boot_vol={volume}", memory, cpu, [IMAGE], cpus) as guest:
        for line in (b"=== Exokernel Booted ===", b"[CPU] ", b"[CPU] Paging by the kernel's own tables",
                     b"[CLOCK] ", SELECTED, online(cpus), BACKEND, INPUT_SERIAL, NO_DISPLAY,
                     b"[fs_router.elf] Router ready", PROMPT):
            guest.wait_for(line, 60)
        if b"[SMP] A CPU did not start" in guest.output:
            raise RuntimeError("the kernel could not start a CPU the machine has")
    print(f"boots to the shell on {cpu} with {memory} of memory and {cpus} CPU(s)")


def shell_session(volume, cpus):
    """Everything between a task and the kernel, in use: typed input through the serial
    port's interrupt, the filesystem services, the disk, program loading, time slices."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], cpus=cpus) as guest:
        guest.wait_for(online(cpus))
        guest.wait_for(PROMPT, 60)
        guest.type("help", b"Commands: help, ls, cat", PROMPT)
        guest.type("ls", b"readme.txt", b"hello.elf", b"fs_router.elf", PROMPT)
        guest.type("cat readme.txt", b"Welcome to ExoFS!", PROMPT)
        # A program's own lines, then its end: not the prompt, which comes back before both.
        guest.type("run hello.elf", b"Hello from a standalone ELF binary loaded via ExoFS!",
                   b"(clean SYS_EXIT")
        guest.type("touch note.txt", b"Created note.txt", PROMPT)
        # The shell's write ends the text with a newline: 13 characters, 14 bytes.
        guest.type("write note.txt typed-on-mips", b"Wrote 14 bytes to note.txt", PROMPT)
        guest.type("cat note.txt", b"typed-on-mips", PROMPT)
        guest.type("rm note.txt", b"Removed note.txt", PROMPT)
        guest.type("cat note.txt", b"File not found or unreadable: note.txt", PROMPT)
        # A task that never yields: the shell still answers (on one CPU because the tick
        # takes the CPU from it), and the task still gets its turn.
        guest.type("bg spinner.elf", b"Background Task", PROMPT)
        guest.type("mem", b"Free 4 KiB frames:", PROMPT)
        guest.wait_for(b"] beat #2", 60)
        guest.type("cat readme.txt", b"Welcome to ExoFS!", PROMPT)
    print(f"shell session with {cpus} CPU(s), typed through the serial port: files read, a program run, a file "
          "written and removed, a busy task and the shell side by side")


def lines_typed_at_once(volume):
    """More than the serial port holds, sent without waiting: nothing of it is lost."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE]) as guest:
        guest.wait_for(PROMPT, 60)
        for number in range(6):
            guest.type(f"cat no-such-file-{number}.txt")
        for number in range(6):
            guest.wait_for(f"File not found or unreadable: no-such-file-{number}.txt".encode())
    print("six lines typed at once all arrive, in order and whole")


def cpus_exchange_messages(volume):
    """The kernel's own test of one CPU calling another: each of the other three is sent
    messages and must answer every one, without the kernel lock."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], cpus=4) as guest:
        guest.wait_for(online(4))
        guest.wait_for(b"[MAILBOX TEST] PASS")
        guest.wait_for(PROMPT, 60)
    print("four CPUs exchange mailbox messages")


def exit_ends_the_input_driver(volume):
    """The shell exits: the console's input driver, which it wakes to tell, exits too."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE]) as guest:
        guest.wait_for(PROMPT, 60)
        guest.type("exit", b"Shutting down system services")
        for _ in range(2):
            guest.wait_for(b"(clean SYS_EXIT")
        if b"WARNING" in guest.output[guest.output.find(b"Shutting down"):]:
            raise RuntimeError("the shell could not wake its input driver")
    print("exit: the shell and its input driver end cleanly")


def boot_volume_argument(bootargs, verdict):
    """The kernel's verdict on its arguments: was a boot volume named at all? The cases of
    a malformed name are make test-mips-firmware's."""
    with Guest(bootargs, disks=[IMAGE]) as guest:
        guest.wait_for(verdict)
    print(f"{bootargs!r}: {verdict.decode()}")


def disks_give(what, volume, disks, *expected, **guest_options):
    """Boot with these disks attached and require these console lines, in order. A boot
    that is refused must stop there."""
    with Guest(f"boot_vol={volume}", disks=disks, **guest_options) as guest:
        for line in expected[:-1]:
            guest.wait_for(line)
        if expected[-1] == REFUSED:
            guest.stops_with(REFUSED)
        else:
            guest.wait_for(expected[-1], 60)
    print(f"{what}: {expected[-2].decode()}")


def disk_selection(directory, volume):
    """Which disk the kernel boots from: the first one, which is all its driver reads, if it
    carries the ID, and none if there is anything it cannot look at, which might be another
    with that ID."""
    other = make_disk(directory, "other.img", "ffeeddccbbaa99887766554433221100")
    disks_give("no disk", volume, [], NO_MATCH, REFUSED)
    disks_give("a disk with another ID", volume, [other], NO_MATCH, REFUSED)
    unread = (b"[BLOCK] Uninspectable IDE disk.", INCOMPLETE, REFUSED)
    for place, name in enumerate(PLACES[1:], 1):
        alone = [None] * place + [IMAGE]
        disks_give(f"the boot disk in the place of {name}", volume, alone, *unread)
        disks_give(f"another disk in the place of {name}", volume, [IMAGE, *alone[1:-1], other], *unread)
    disks_give("four disks", volume, [IMAGE, other, other, other], *unread)
    disks_give("a USB controller", volume, [IMAGE],
               b"[BLOCK] Uninspectable USB controller.", INCOMPLETE, REFUSED, usb=True)
    disks_give("a second disk controller", volume, [IMAGE],
               b"[BLOCK] Uninspectable PCI storage controller.", INCOMPLETE, REFUSED,
               more=["-device", "ich9-ahci"])
    disks_give("a CD in its drive", volume, [IMAGE],
               b"[BLOCK] Uninspectable ATAPI device or medium.", INCOMPLETE, REFUSED,
               more=["-drive", f"if=ide,index=2,media=cdrom,format=raw,file={other},readonly=on"])


def kernel_fault_is_reported(volume, cpus):
    """The first syscall of the first task writes to an unmapped kernel address."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], alarms=(), cpus=cpus) as guest:
        for text in (b"*** KERNEL RING-0 EXCEPTION ***", *KERNEL_FAULT):
            guest.wait_for(text)
        # Every other CPU stops too: nothing more is printed, and no shell comes up.
        guest.stops_with(b"System halted.")
    print(f"a fault in the kernel with the kernel lock held is reported and stops {cpus} CPU(s)")


def clock_agrees_with_the_host(volume, cpu):
    markers = (b"[CLOCK TEST] start", b"[CLOCK TEST] delayed", b"[CLOCK TEST] timed out")
    with Guest(f"boot_vol={volume}", cpu=cpu, disks=[IMAGE]) as guest:
        seen = [guest.wait_for(marker) for marker in markers]
        for name, start, end in (("delay", seen[0], seen[1]), ("timed-out wait", seen[1], seen[2])):
            elapsed = end - start
            print(f"{cpu} {name}: {elapsed:.3f}s on the host for 1s in the guest")
            if not CLOCK_TOLERANCE[0] <= elapsed <= CLOCK_TOLERANCE[1]:
                raise RuntimeError(f"{name} took {elapsed:.3f}s, outside {CLOCK_TOLERANCE} of 1s")


def main():
    if not MALTA:
        raise SystemExit(f"ARCH={ARCH}: this suite is about mips_64")
    build()
    volume = volume_of(IMAGE)
    with tempfile.TemporaryDirectory(prefix=f"exo-{ARCH}-") as directory:
        # 2G is more than the 256 MiB of RAM the kernel can reach at its own addresses.
        for memory in ("256M", "64M", "2G"):
            boot_reaches_the_shell(volume, memory)
        boot_reaches_the_shell(volume, cpu=OTHER)
        for cpus in (2, 4, 8):
            boot_reaches_the_shell(volume, cpus=cpus)
        boot_reaches_the_shell(volume, cpu=OTHER, cpus=4)
        for cpus in CPU_COUNTS:
            shell_session(volume, cpus)
        lines_typed_at_once(volume)
        exit_ends_the_input_driver(volume)
        disk_selection(directory, volume)
    boot_volume_argument(f"quiet boot_vol={volume.upper()} debug", SELECTED)
    boot_volume_argument(None, UNNAMED)
    try:
        build("-DEXO_KERNEL_FAULT_TEST")
        for cpus in CPU_COUNTS:
            kernel_fault_is_reported(volume_of(IMAGE), cpus)
        build("-DEXO_MAILBOX_TEST")
        cpus_exchange_messages(volume_of(IMAGE))
        build("-DEXO_CLOCK_TEST")
        for cpu in (USUAL, OTHER):
            clock_agrees_with_the_host(volume_of(IMAGE), cpu)
    finally:
        build()
    print(f"MIPS system tests passed ({ARCH})")


if __name__ == "__main__":
    main()
