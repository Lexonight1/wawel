#!/usr/bin/env python3
"""The ARM system on QEMU's virt machine, on one to eight CPUs, with a serial console.

It builds the system (make ARCH=arm_64, or with ARCH=arm_32 in the environment the 32-bit
one) and boots it: the kernel in the upper half of
the address space, its console, random seed and memory map from the device tree, its
boot disk found among the machine's virtio transports, traps and interrupts, the first
task, and from there the shell with its filesystem services, typed at through the
serial port. It boots on two models of CPU, in 64 bits one with PAN and one
without, with different amounts of memory, above EL1, where the kernel must refuse, and as
a Linux kernel is started, where the device tree's address arrives in a register; with no disk, the wrong disk, two right ones,
more disks than the kernel keeps apart and a disk it cannot drive. On four CPUs it
runs the shell session again, three tasks that never yield, which must each have a CPU,
and the idle prompt, at which none may take an interrupt. Then four test builds: a disk
that is only ever polled (-DEXO_BLOCK_POLL_ONLY), a fault in the kernel on purpose
(-DEXO_KERNEL_FAULT_TEST), messages passed between the CPUs (-DEXO_MAILBOX_TEST), and
the kernel clock timed against the host's (-DEXO_CLOCK_TEST). It leaves the normal ARM
build in place and does not touch the other machines'. About 30 seconds.

The keyboard and the display are covered by the PC's suites, run with the same ARCH
(TESTING.md); this suite types through the serial port.
"""
import os
import selectors
import shutil
import struct
import subprocess
import sys
import tempfile
import time

# A disk image is made and read the same way for every machine whose firmware loads the kernel.
from riscv_boot_qemu import make_disk, volume_of

QEMU = "qemu-system-aarch64"
ARCH = os.environ.get("ARCH", "arm_64")
if ARCH not in ("arm_64", "arm_32"):
    sys.exit(f"ARCH={ARCH}: this suite is about arm_64 and arm_32")
BITS = 32 if ARCH == "arm_32" else 64
KERNEL = f"build/{ARCH}/kernel.elf"
KERNEL_FLAT = f"build/{ARCH}/kernel.bin"
IMAGE = f"build/{ARCH}/os.img"
# Console text that means something went wrong, whatever else was printed.
ALARMS = (b"FAULT CONTAINMENT", b"KERNEL RING-0 EXCEPTION", b"not written yet",
          b"SECURITY PANIC", b"[BOOT] FATAL")
REFUSED = b"[BLOCK] FATAL: refusing disk access."
NO_MATCH = b"[BLOCK] No matching boot disk."
UNNAMED = b"[BLOCK] Invalid boot volume identity."
INCOMPLETE = b"[BLOCK] Incomplete boot disk discovery or read failure"
SELECTED = b"[BLOCK] Boot disk selected."
PAGING = b"[CPU] Paging: RAM and devices in the upper half, the lower half empty until a task runs"
ABOVE_EL1 = b"[BOOT] FATAL: entered above EL1; this kernel runs at EL1 only."
BACKEND = b"[BLOCK] Backend: "
IRQ_BACKEND = b"virtio-blk-irq"  # the normal build: requests are waited for by interrupt
POLLED_BACKEND = b"virtio-blk"   # a build with -DEXO_BLOCK_POLL_ONLY
IRQ_OBSERVED = b"[VIRTIO] IRQ completion observed."
INPUT_SERIAL = b"[init] Console input: pl011_driver."
NO_DISPLAY = b"[shell.elf] No display on this machine; console output only."
PROMPT = b"exo> "
CLOCK_TOLERANCE = (0.97, 1.20)  # never early; late by at most what a busy host adds
CPU_COUNTS = (1, 4)
BUSY_SECONDS = 2.0
BUSY_FLOOR = 2.5                # host CPUs that three busy guest CPUs must keep busy
IDLE_SECONDS = 3.0
IDLE_LIMIT = 0.05               # of one host CPU, for the whole guest at an idle prompt
IDLE_INTERRUPTS = 2             # taken in those seconds; a tick left running takes 300
INTERRUPT_TAKEN = "Taking exception 5 [IRQ]"  # the emulator's record of one (-d int)
# The two models of CPU the boots are made on. Of the 64-bit ones "max" has every feature the
# emulator knows, PAN among them, and counts time at 1 GHz; cortex-a72 is ARMv8.0, without
# PAN, and counts at 62.5 MHz, which is no whole number of ticks a microsecond, as both
# 32-bit ones do, which have no PAN either.
NO_PAN = b"[CPU] This CPU has no PAN"
AT_62_MHZ = b"[CLOCK] Counter cycles per microsecond: 0x000000000000003E"
if BITS == 64:
    USUAL = ("max", b"[CPU] Kernel access to user pages: off outside the access window (PAN)",
             b"[CLOCK] Counter cycles per microsecond: 0x00000000000003E8")
    OTHER = ("cortex-a72", NO_PAN, AT_62_MHZ)
else:
    USUAL = ("cortex-a15", NO_PAN, AT_62_MHZ)
    OTHER = ("cortex-a7", NO_PAN, AT_62_MHZ)
# What a write to the address EXO_KERNEL_FAULT_TEST_ADDR (size_arch.h) is reported as.
KERNEL_FAULT = ((b"(Data abort in the kernel)", b"address=0xFFFFFFBF00000000") if BITS == 64 else
                (b"(Data abort)", b"address=0x0000000010000000"))


def build(flags=""):
    subprocess.run(["make", f"ARCH={ARCH}", f"EXTRA_CFLAGS={flags}"], check=True, stdout=subprocess.DEVNULL)


def found(count):
    return f"[BLOCK] virtio disks found: 0x{count:016X}".encode()


class Guest:
    """One boot of the system under QEMU: what it has printed so far, and its serial
    port's input."""

    def __init__(self, bootargs=None, memory="256M", cpu=USUAL[0], machine="virt", kernel=KERNEL,
                 disks=(), legacy_transport=False, alarms=ALARMS, cpus=1, trap_log=None):
        """`disks` are images, each behind a virtio transport of its own, which is the
        legacy one only if asked for. The machine attaches them from its last transport
        down, eight transports to a page. `trap_log` is a file for the emulator's record
        of every exception the guest takes."""
        command = [QEMU, "-machine", machine, "-cpu", cpu, "-smp", str(cpus), "-m", memory,
                   "-kernel", kernel, "-display", "none", "-serial", "stdio", "-monitor", "none",
                   "-no-reboot",
                   "-global", f"virtio-mmio.force-legacy={'true' if legacy_transport else 'false'}"]
        if bootargs is not None:
            command += ["-append", bootargs]
        if trap_log:
            command += ["-d", "int", "-D", trap_log]
        for number, image in enumerate(disks):
            # A snapshot: nothing a boot writes reaches the image, and one image can be
            # attached twice.
            command += ["-drive", f"file={image},format=raw,if=none,id=disk{number},snapshot=on",
                        "-device", f"virtio-blk-device,drive=disk{number}"]
        self.alarms = alarms
        self.output = bytearray()
        self.read_to = 0  # wait_for() looks for its text after this point
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        assert self.process.stdin is not None and self.process.stdout is not None  # pipes were asked for
        self.keys = self.process.stdin
        self.console = self.process.stdout.fileno()
        self.selector = selectors.DefaultSelector()
        self.selector.register(self.console, selectors.EVENT_READ)

    def __enter__(self):
        return self

    def __exit__(self, kind, error, traceback):
        if kind is not None:
            print(self.output.decode(errors="replace"))
        self.process.kill()
        self.process.wait(timeout=10)

    def read(self, patience):
        """Take in what the guest has printed, waiting at most `patience` seconds for some."""
        if self.selector.select(patience):
            self.output.extend(os.read(self.console, 4096))

    def wait_for(self, text, seconds=30):
        """Read the console until `text` appears after what was last waited for; the
        host's time when it did."""
        deadline = time.monotonic() + seconds
        while (at := self.output.find(text, self.read_to)) < 0:
            for alarm in self.alarms:
                if alarm in self.output:
                    raise RuntimeError(f"guest printed {alarm.decode()!r}")
            if time.monotonic() > deadline or self.process.poll() is not None:
                raise RuntimeError(f"guest did not print {text.decode()!r}")
            self.read(0.01)
        self.read_to = at + len(text)
        return time.monotonic()

    def stops_with(self, line, seconds=1.0):
        """`line` is printed, though it be an alarm, and nothing after it for `seconds`:
        the kernel has stopped there, and said so once."""
        self.alarms = tuple(alarm for alarm in self.alarms if alarm not in line)
        self.wait_for(line + b"\r\n")  # the whole line, its end included
        printed = len(self.output)
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            self.read(0.05)
        if len(self.output) != printed:
            raise RuntimeError(f"guest went on printing: {bytes(self.output[printed:])!r}")
        if self.output.count(line) != 1:
            raise RuntimeError(f"guest printed {line.decode()!r} more than once")

    def type(self, line, *expected):
        """Type a line at the shell through the serial port and wait for these texts, in order."""
        self.keys.write(line.encode() + b"\r")  # what a terminal sends for Enter
        self.keys.flush()
        for text in expected:
            self.wait_for(text)

    def host_cpu_seconds(self):
        """Host CPU time the emulator has used so far, all its threads together."""
        with open(f"/proc/{self.process.pid}/stat", encoding="ascii") as stat:
            fields = stat.read().rsplit(")", 1)[1].split()
        return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")  # utime + stime


def online(cpus):
    return f"[SMP] CPUs online: 0x{cpus:016X}".encode()


def boot_reaches_the_shell(volume, memory, cpu_model, kernel=KERNEL, how="loaded as an ELF image", cpus=1):
    """Every line of a boot, in order, to the prompt."""
    cpu, protection, clock_rate = cpu_model
    with Guest(f"boot_vol={volume}", memory, cpu, kernel=kernel, disks=[IMAGE], cpus=cpus) as guest:
        for line in (b"=== Exokernel Booted ===", f"[CPU] {BITS}-bit ARM, main ID register 0x".encode(),
                     protection, PAGING, clock_rate, found(1), SELECTED, online(cpus),
                     BACKEND + IRQ_BACKEND, INPUT_SERIAL, NO_DISPLAY, b"[fs_router.elf] Router ready", PROMPT):
            guest.wait_for(line)
        # The shell and its services were read from the disk by tasks: by now the kernel
        # has seen the disk's interrupt complete a request.
        if IRQ_OBSERVED not in guest.output:
            raise RuntimeError("the disk's interrupt never completed a request")
        if b"[SMP] No way to start" in guest.output or b"[SMP] A CPU did not start" in guest.output:
            raise RuntimeError("the kernel could not start a CPU the machine has")
    print(f"boots to the shell on {cpu} with {memory} of memory and {cpus} CPU(s), {how}")


def shell_session(volume, cpus, backend=IRQ_BACKEND):
    """Everything between a task and the kernel, in use: typed input through the serial
    port's interrupt, the filesystem services, the disk, program loading, time slices."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], cpus=cpus) as guest:
        guest.wait_for(online(cpus))
        guest.wait_for(BACKEND + backend + b"\r\n")
        guest.wait_for(PROMPT)
        if (IRQ_OBSERVED in guest.output) != (backend == IRQ_BACKEND):
            raise RuntimeError(f"backend {backend.decode()}, and the console disagrees about disk interrupts")
        guest.type("help", b"Commands: help, ls, cat", PROMPT)
        guest.type("ls", b"readme.txt", b"hello.elf", b"fs_router.elf", PROMPT)
        guest.type("cat readme.txt", b"Welcome to ExoFS!", PROMPT)
        # A program's own lines, then its end: not the prompt, which comes back before both.
        guest.type("run hello.elf", b"Hello from a standalone ELF binary loaded via ExoFS!",
                   b"(clean SYS_EXIT")
        guest.type("touch note.txt", b"Created note.txt", PROMPT)
        # The shell's write ends the text with a newline: 12 characters, 13 bytes.
        guest.type("write note.txt typed-on-arm", b"Wrote 13 bytes to note.txt", PROMPT)
        guest.type("cat note.txt", b"typed-on-arm", PROMPT)
        guest.type("rm note.txt", b"Removed note.txt", PROMPT)
        guest.type("cat note.txt", b"File not found or unreadable: note.txt", PROMPT)
        # A task that never yields: the shell still answers (on one CPU because the tick
        # takes the CPU from it), and the task still gets its turn.
        guest.type("bg spinner.elf", b"Background Task", PROMPT)
        guest.type("mem", b"Free 4 KiB frames:", PROMPT)
        guest.wait_for(b"] beat #2", 60)
        guest.type("cat readme.txt", b"Welcome to ExoFS!", PROMPT)
    print(f"shell session with {cpus} CPU(s) on {backend.decode()}, typed through the serial port: files "
          "read, a program run, a file written and removed, a busy task and the shell side by side")


def interrupts_taken(trap_log):
    with open(trap_log, encoding="ascii", errors="replace") as log:
        return sum(INTERRUPT_TAKEN in line for line in log)


def idle_at_the_prompt(directory, volume, cpus):
    """Nothing polls and nothing ticks: with the shell waiting for a key, every CPU sleeps
    and the tick is paused, so the guest takes no interrupt on any of them and the
    emulator uses next to no host CPU. A tick that went on would be a hundred interrupts a
    second and still too little host CPU to see."""
    trap_log = os.path.join(directory, f"idle-traps-{cpus}.log")
    with Guest(f"boot_vol={volume}", disks=[IMAGE], trap_log=trap_log, cpus=cpus) as guest:
        guest.wait_for(PROMPT)
        time.sleep(1.0)  # let what the boot left running finish
        before, taken_before = guest.host_cpu_seconds(), interrupts_taken(trap_log)
        time.sleep(IDLE_SECONDS)
        used = (guest.host_cpu_seconds() - before) / IDLE_SECONDS
        taken = interrupts_taken(trap_log) - taken_before
        if used > IDLE_LIMIT:
            raise RuntimeError(f"idle guest used {used:.0%} of a host CPU")
        if taken > IDLE_INTERRUPTS:
            raise RuntimeError(f"idle guest took {taken} interrupts in {IDLE_SECONDS} seconds")
        # And it is asleep, not stuck: a key still wakes it.
        guest.type("help", b"Commands: help, ls, cat", PROMPT)
    print(f"idle at the prompt with {cpus} CPU(s): {used:.1%} of one host CPU, {taken} interrupts in "
          f"{IDLE_SECONDS:.0f} seconds")


def tasks_run_on_several_cpus(volume):
    """Three tasks that never yield, on four CPUs: each must have a CPU of its own. The
    emulator runs every guest CPU on a host thread, so three busy guest CPUs are close to
    three busy host CPUs; if only the boot CPU ever ran a task, they would be one."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], cpus=4) as guest:
        guest.wait_for(PROMPT)
        for _ in range(3):
            guest.type("bg spinner.elf", b"Background Task", PROMPT)
        time.sleep(0.5)
        before = guest.host_cpu_seconds()
        time.sleep(BUSY_SECONDS)
        used = (guest.host_cpu_seconds() - before) / BUSY_SECONDS
        if used < BUSY_FLOOR:
            raise RuntimeError(f"three busy tasks on four CPUs used {used:.2f} host CPUs")
        # With three CPUs spinning, the fourth still serves the shell.
        guest.type("cat readme.txt", b"Welcome to ExoFS!", PROMPT)
    print(f"three busy tasks on four CPUs: {used:.2f} host CPUs in use")


def cpus_exchange_messages(volume):
    """The kernel's own test of one CPU calling another: each of the other three is sent
    messages and must answer every one, without the kernel lock."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], cpus=4) as guest:
        guest.wait_for(online(4))
        guest.wait_for(b"[MAILBOX TEST] PASS")
        guest.wait_for(PROMPT)
    print("four CPUs exchange mailbox messages")


def exit_ends_the_input_driver(volume):
    """The shell exits: the console's input driver, which it wakes to tell, exits too."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE]) as guest:
        guest.wait_for(PROMPT)
        guest.type("exit", b"Shutting down system services")
        for _ in range(2):
            guest.wait_for(b"(clean SYS_EXIT")
        if b"WARNING" in guest.output[guest.output.find(b"Shutting down"):]:
            raise RuntimeError("the shell could not wake its input driver")
    print("exit: the shell and its input driver end cleanly")


def boot_volume_argument(bootargs, verdict):
    """The kernel's verdict on its arguments: was a boot volume named at all? The cases of
    a malformed name are the shared code's, and tests/riscv_boot_qemu.py has them."""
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
            guest.wait_for(expected[-1])
    print(f"{what}: {expected[-2].decode()}")


def disk_selection(directory, volume):
    """Which disk the kernel boots from. The rule and the identity sector are shared code
    (the RISC-V suite has every case of them); what is this machine's is where the disks
    are: thirty-two transports, eight to a page, filled from the last one down."""
    other = make_disk(directory, "other.img", "ffeeddccbbaa99887766554433221100")
    twin = shutil.copy(IMAGE, os.path.join(directory, "twin.img"))
    disks_give("no disk", volume, [], found(0), NO_MATCH, REFUSED)
    disks_give("a disk with another ID", volume, [other], found(1), NO_MATCH, REFUSED)
    disks_give("the boot disk among three others", volume, [other, other, IMAGE, other],
               found(4), SELECTED, PROMPT)
    # Eight disks fill the last page of transports; the boot disk is behind the first of it.
    disks_give("eight disks, the boot disk attached last", volume, [other] * 7 + [IMAGE],
               found(8), SELECTED, PROMPT)
    disks_give("two disks with the boot volume's ID", volume, [IMAGE, twin],
               found(2), b"[BLOCK] Ambiguous boot disks.", REFUSED)
    # Fail closed: one disk more than the kernel keeps apart was not examined, so the boot
    # stops even though the right disk is among the eight that were. The kernel reads the
    # transports upwards and the machine fills them downwards: the disk attached last is
    # examined first.
    disks_give("nine disks, the boot disk among the eight examined", volume, [other] * 8 + [IMAGE],
               b"[BLOCK] A virtio transport could not be examined.", found(8), INCOMPLETE, REFUSED)
    disks_give("a disk behind the legacy transport", volume, [IMAGE],
               b"[BLOCK] Uninspectable virtio disk", found(0), INCOMPLETE, REFUSED,
               legacy_transport=True)


def refuses_above_el1(volume, machine, level):
    """Entered at EL2 or EL3 the kernel says so on the serial port and does nothing more."""
    with Guest(f"boot_vol={volume}", machine=machine, disks=[IMAGE]) as guest:
        guest.stops_with(ABOVE_EL1)
        if not guest.output.lstrip().startswith(ABOVE_EL1):
            raise RuntimeError(f"guest printed before refusing: {bytes(guest.output)!r}")
    print(f"entered at {level} ({machine}): refuses, and prints nothing else")


def branch_to_the_kernel():
    """What lies in front of the flat 32-bit kernel in an image that QEMU takes for a Linux
    one, which is any file it does not recognize: it puts it 64 KiB into RAM and enters its
    first word with the device tree's address in r2. That word is a branch to the kernel,
    which the rest brings to where it was linked to load, 2 MiB into RAM."""
    distance = 0x200000 - 0x10000
    return struct.pack("<I", 0xEA000000 | (distance - 8) // 4).ljust(distance, b"\0")


def linux_image(path):
    """The flat kernel behind the 64-byte header of a Linux arm64 image (the kernel's
    Documentation/arch/arm64/booting.rst), which makes QEMU start it as a boot loader of
    that protocol does: the device tree somewhere of the loader's choosing, its address in
    x0. text_offset is chosen so that the kernel, after the header, lies where it was
    linked to load; QEMU takes an offset that is no multiple of 2 MiB, which the protocol
    does not promise of other loaders."""
    with open(KERNEL_FLAT, "rb") as flat:
        kernel = flat.read()
    if BITS == 32:
        with open(path, "wb") as image:
            image.write(branch_to_the_kernel() + kernel)
        return
    header = struct.pack("<IIQQQQQQII",
                         0x14000010,                  # code0: b +64, over this header
                         0,                           # code1
                         0x200000 - 64,               # text_offset from the start of RAM
                         64 + len(kernel) + 0x80000,  # image_size, with .bss and the boot stack
                         0b0010,                      # flags: little-endian, 4 KiB pages, near RAM's start
                         0, 0, 0,
                         0x644D5241,                  # magic: "ARM\x64"
                         0)
    with open(path, "wb") as image:
        image.write(header + kernel)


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
    build()
    volume = volume_of(IMAGE)
    with tempfile.TemporaryDirectory(prefix=f"exo-{ARCH}-") as directory:
        # 2G is more than the gigabyte of RAM the kernel manages.
        for memory in ("256M", "64M", "2G"):
            boot_reaches_the_shell(volume, memory, USUAL)
        boot_reaches_the_shell(volume, "256M", OTHER)
        image = os.path.join(directory, "Image")
        linux_image(image)
        # The tree is then not at the start of RAM: a kernel that ignored the register would
        # find none.
        boot_reaches_the_shell(volume, "256M", USUAL, image, "as a Linux image")
        for cpus in (2, 4, 8):
            boot_reaches_the_shell(volume, "256M", USUAL, cpus=cpus)
        boot_reaches_the_shell(volume, "256M", OTHER, cpus=4)
        for cpus in CPU_COUNTS:
            shell_session(volume, cpus)
            idle_at_the_prompt(directory, volume, cpus)
        tasks_run_on_several_cpus(volume)
        exit_ends_the_input_driver(volume)
        disk_selection(directory, volume)
    boot_volume_argument(f"quiet boot_vol={volume.upper()} debug", SELECTED)
    boot_volume_argument(None, UNNAMED)
    refuses_above_el1(volume, "virt,virtualization=on", "EL2")
    if BITS == 64:  # a 32-bit CPU is in supervisor mode there too, and cannot tell
        refuses_above_el1(volume, "virt,secure=on", "EL3")
    try:
        build("-DEXO_BLOCK_POLL_ONLY")
        for cpus in CPU_COUNTS:
            shell_session(volume_of(IMAGE), cpus, POLLED_BACKEND)
        build("-DEXO_KERNEL_FAULT_TEST")
        for cpus in CPU_COUNTS:
            kernel_fault_is_reported(volume_of(IMAGE), cpus)
        build("-DEXO_MAILBOX_TEST")
        cpus_exchange_messages(volume_of(IMAGE))
        build("-DEXO_CLOCK_TEST")
        for cpu, _, _ in (USUAL, OTHER):
            clock_agrees_with_the_host(volume_of(IMAGE), cpu)
    finally:
        build()
    print(f"ARM system tests passed ({ARCH})")


if __name__ == "__main__":
    main()
