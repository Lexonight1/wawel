#!/usr/bin/env python3
"""The whole system on RISC-V: QEMU's virt machine, from the firmware to the shell.

The suite builds the RISC-V system (make ARCH=riscv_64, or with ARCH=riscv_32 in the
environment the 32-bit one: the kernel as build/<arch>/kernel.elf, which the firmware
loads, and the disk build/<arch>/os.img) and boots it under TCG, with one CPU and with four. It checks:

  * the boot itself, with different amounts of memory: random seed, clock rate and
    memory map from the device tree, paging, the virtio disk, the built-in drivers, and
    the shell with its filesystem services;
  * that the kernel writes its console to the serial port itself and does not call the
    firmware for it, and that it does call the firmware, and says so, on a machine whose
    device tree names no serial port it can drive;
  * which disk is taken for the boot disk, by its identity sector alone, and when the
    boot refuses;
  * the kernel's verdict on its arguments;
  * a session at the shell, typed through the serial port: reading files, running a
    program, writing and removing a file, a busy task in the background;
  * the same session typed on a virtio keyboard, which is the console's input when the
    machine has one, and an input device that is not a keyboard;
  * a virtio GPU as the display: what the screen shows, read back from the emulator's
    picture of it with the driver's own font, against what the shell printed;
  * that a written file is on the disk after the machine is started again;
  * the disk's two ways of working: by interrupt with several requests at the device,
    which is the normal build, and polled (-DEXO_BLOCK_POLL_ONLY), each with the shell
    session and the restart;
  * that no CPU stays busy while the shell waits at its prompt, and that three busy
    tasks on four CPUs each get one;
  * a build that reaches RAM only through an alias and has it unmapped at its own
    addresses (-DEXO_RAM_ALIAS_TEST), where a physical address taken for a pointer is a
    fault in the kernel: the sessions again, on the interrupt-driven and the polled disk
    (64-bit only: 32 bits of address have no room for a second view of RAM);
  * a build that faults in the kernel on purpose (-DEXO_KERNEL_FAULT_TEST), a build that
    passes messages between the CPUs (-DEXO_MAILBOX_TEST), and a build that times the
    kernel clock against the host's (-DEXO_CLOCK_TEST).

It leaves the normal RISC-V build in place and does not touch the PC's.
"""
import json
import os
import selectors
import shutil
import socket
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import mkdisk_image
from mkfs_exo import parse_layout, write_sparse
from guest_screen import COLUMNS, ROWS, picture_rows

ARCH = os.environ.get("ARCH", "riscv_64")
BITS = 32 if ARCH == "riscv_32" else 64
PAGING = b"Sv32" if BITS == 32 else b"Sv39"
# Where a -DEXO_KERNEL_FAULT_TEST build writes (size_arch.h).
UNMAPPED_ADDRESS = b"0x00000000F0000000" if BITS == 32 else b"0x0000003F00000000"
QEMU = f"qemu-system-riscv{BITS}"
KERNEL = f"build/{ARCH}/kernel.elf"
IMAGE = f"build/{ARCH}/os.img"
LAYOUT = parse_layout("ports/outbound/exo_config.h")
FILESYSTEM_LBA = LAYOUT["EXOFS_BASE_LBA"]  # where the filesystem starts on every disk
SHELL_SLOT = f"build/{ARCH}/shell_disk.bin"
PROGRAMS = ["adapters/user/readme.txt"] + [f"build/{ARCH}/{name}.elf" for name in
                                           ("hello", "ns", "fs_server", "fs_router")]
# Console text that means something went wrong, whatever else was printed.
ALARMS = (b"FAULT CONTAINMENT", b"KERNEL RING-0 EXCEPTION", b"SECURITY PANIC",
          b"not written yet", b"FATAL: the ", b"[init] FATAL", b"exited with non-zero status")
PROMPT = b"exo> "
REFUSED = b"[BLOCK] FATAL: refusing disk access."
SELECTED = b"[BLOCK] Boot disk selected."
NO_MATCH = b"[BLOCK] No matching boot disk."
INCOMPLETE = b"[BLOCK] Incomplete boot disk discovery or read failure"
UNNAMED = b"[BLOCK] Invalid boot volume identity."
BACKEND = b"[BLOCK] Backend: "
IRQ_BACKEND = "virtio-blk-irq"  # the normal build: requests are waited for by interrupt
POLLED_BACKEND = "virtio-blk"   # a build with -DEXO_BLOCK_POLL_ONLY
IRQ_ENABLED = b"[VIRTIO] Interrupt-driven disk enabled."
IRQ_OBSERVED = b"[VIRTIO] IRQ completion observed."
INPUT_SERIAL = b"[init] Console input: uart_driver."
INPUT_KEYBOARD = b"[init] Console input: virtio_kbd."
BANNER = b"=== Exokernel Booted ==="
RAM_ALIASED = b"[RAM ALIAS TEST] RAM is unmapped at its own addresses outside the kernel's image."
FIRMWARE_CONSOLE = b"[BOOT] Console: the firmware's; the device tree names no serial port."
NOT_A_KEYBOARD = b"[virtio keyboard] ERROR: The input device is not a keyboard this driver can drive."
INPUT_NONE_SHOWN = b"[shell.elf] No display on this machine; console output only."
DISPLAY_FOUND = b"[init] Display: virtio_gpu."
# What the emulator's "sendkey" calls the keys that are not a letter or a digit.
KEY_NAMES = {" ": "spc", ".": "dot", "\n": "ret", "-": "minus", "_": "shift-minus", "/": "slash"}
CLOCK_TOLERANCE = (0.97, 1.20)  # never early; late by at most what a busy host adds
CPU_COUNTS = (1, 4)
IDLE_SECONDS = 3.0
IDLE_LIMIT = 0.05               # of one host CPU, for the whole guest at an idle prompt
BUSY_SECONDS = 2.0
BUSY_FLOOR = 2.5                # host CPUs that three busy guest CPUs must keep busy


def build(flags=""):
    subprocess.run(["make", f"ARCH={ARCH}", f"EXTRA_CFLAGS={flags}"],
                   check=True, stdout=subprocess.DEVNULL)


def volume_of(image):
    """The ID in the image's identity sector, as the 32 hex digits boot_vol= takes."""
    return mkdisk_image.read_volume_id(image).hex()


def make_filesystem(path, files, volume=None, exofs_format=4):
    """Format a filesystem image holding `files`; its bytes."""
    command = ["python3", "tools/mkfs_exo.py", "--format", str(exofs_format)]
    if volume:
        command += ["--volume-id", volume]
    subprocess.run(command + [path, "ports/outbound/exo_config.h"] + list(files),
                   check=True, stdout=subprocess.DEVNULL)
    with open(path, "rb") as source:
        return source.read()


def make_disk(directory, name, identity=None, filesystem_volume=None, exofs_format=4,
              files=("adapters/user/readme.txt",), shell=None):
    """A disk image; its path. `identity` is the ID in its identity sector, and without
    one it has no identity sector at all. `filesystem_volume` is the volume ID inside its
    filesystem, which the kernel does not look at. Without `shell` the shell's slot is
    empty: such a disk can be chosen but not booted from."""
    path = os.path.join(directory, name)
    filesystem = make_filesystem(path + ".fs", files, filesystem_volume, exofs_format)
    image = bytearray(mkdisk_image.build_image(
        shell or bytes(LAYOUT["SHELL_DISK_SECTORS"] * 512), filesystem, LAYOUT,
        volume_id=bytes.fromhex(identity or "ff" * 16)))
    if not identity:
        image[mkdisk_image.IDENTITY_LBA * 512:(mkdisk_image.IDENTITY_LBA + 1) * 512] = bytes(512)
    write_sparse(path, image)
    return path


def empty_disk(directory, name, sectors):
    path = os.path.join(directory, name)
    with open(path, "wb") as image:
        image.write(bytes(sectors * 512))
    return path


def changed_copy(directory, name, offset):
    """The boot disk with one bit changed at byte `offset`."""
    path = os.path.join(directory, name)
    with open(IMAGE, "rb") as source, open(path, "wb") as target:
        image = bytearray(source.read())
        image[offset] ^= 1
        target.write(image)
    return path


def as_displayed(text):
    """The rows of the display after the shell has printed `text` on a cleared screen: the
    shell's own rules (vga_putc() in adapters/user/shell/vga.c) for a new line, a
    backspace, the end of a row and the end of the screen."""
    rows = [[" "] * COLUMNS for _ in range(ROWS)]
    row = column = 0
    for character in text:
        if character == "\n":
            row, column = row + 1, 0
        elif character == "\b":
            if column:
                column -= 1
            elif row:
                row, column = row - 1, COLUMNS - 1
            rows[row][column] = " "
        else:
            rows[row][column] = character if " " <= character <= "~" else " "
            column += 1
            if column == COLUMNS:
                row, column = row + 1, 0
        if row == ROWS:
            rows = rows[1:] + [[" "] * COLUMNS]
            row = ROWS - 1
    return ["".join(cells).rstrip() for cells in rows]


class Guest:
    """One boot of the kernel under QEMU: what it has printed so far, and its keyboard."""

    def __init__(self, bootargs=None, memory="128M", disks=(), legacy_transport=False,
                 read_error=False, keep_writes=False, alarms=ALARMS, cpus=1, input_device=None,
                 display=False, device_tree=None, trap_log=None):
        """`disks` are image paths, each attached as a virtio disk; what the guest writes
        is thrown away (a snapshot) unless `keep_writes`. QEMU's virt machine gives disks
        the legacy transport unless told otherwise; `read_error` makes every read of the
        first disk fail. `alarms` are the console texts that fail the boot. `input_device`
        is a virtio input device to attach ("virtio-keyboard-device"); type() then presses
        keys instead of writing to the serial port. `display` attaches a virtio GPU, whose
        screen screen() reads. `device_tree` is a tree to hand the firmware in place of
        the emulator's own; `trap_log` a file for the emulator's record of every trap."""
        command = [QEMU, "-machine", "virt", "-smp", str(cpus), "-m", memory, "-kernel", KERNEL,
                   "-display", "none", "-serial", "stdio", "-monitor", "none", "-no-reboot",
                   "-global", f"virtio-mmio.force-legacy={'true' if legacy_transport else 'false'}"]
        self.typed_on_keys = bool(input_device)
        self.directory = tempfile.mkdtemp(prefix="exo-riscv-guest-") if input_device or display else None
        if self.directory:
            # Keys are pressed and the screen is read through the emulator's monitor.
            command += ["-qmp", f"unix:{self.directory}/qmp.sock,server=on,wait=off"]
        if input_device:
            command += ["-device", input_device]
        if display:
            command += ["-device", "virtio-gpu-device,id=gpu"]
        if bootargs is not None:
            command += ["-append", bootargs]
        if device_tree:
            command += ["-dtb", device_tree]
        if trap_log:
            command += ["-d", "int", "-D", trap_log]
        for number, path in enumerate(disks):
            drive = f"file={path},snapshot={'off' if keep_writes else 'on'}"
            if read_error and number == 0:
                # QEMU's blkdebug driver fails the reads; a snapshot would hide it.
                rules = path + ".blkdebug"
                with open(rules, "w", encoding="ascii") as target:
                    target.write('[inject-error]\nevent = "read_aio"\nerrno = "5"\n')
                drive = f"file=blkdebug:{rules}:{path},snapshot=off,readonly=on"
            command += ["-drive", f"{drive},format=raw,if=none,id=disk{number}",
                        "-device", f"virtio-blk-device,drive=disk{number}"]
        self.alarms = alarms
        self.output = bytearray()
        self.read_to = 0  # wait_for() looks for its text after this point
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.selector = selectors.DefaultSelector()
        self.selector.register(self.process.stdout, selectors.EVENT_READ)
        self.monitor = self.connect_monitor() if self.directory else None

    def connect_monitor(self):
        """The emulator's monitor (QMP), once it listens; killed with the guest if it never does."""
        connection = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        connection.settimeout(10)
        deadline = time.monotonic() + 10
        while True:
            try:
                connection.connect(f"{self.directory}/qmp.sock")
                break
            except (FileNotFoundError, ConnectionRefusedError):
                if self.process.poll() is not None or time.monotonic() >= deadline:
                    self.close()
                    raise RuntimeError("the emulator's monitor did not start") from None
                time.sleep(0.05)
        monitor = connection.makefile("rwb", buffering=0)
        json.loads(monitor.readline())  # its greeting
        self.ask_monitor(monitor, "qmp_capabilities")
        return monitor

    @staticmethod
    def ask_monitor(monitor, command, arguments=None):
        request = {"execute": command} | ({"arguments": arguments} if arguments else {})
        monitor.write(json.dumps(request).encode() + b"\n")
        while "return" not in (answer := json.loads(monitor.readline())):  # events come in between
            if "error" in answer:
                raise RuntimeError(f"the emulator refused {command}: {answer['error']}")

    def close(self):
        self.process.kill()
        self.process.wait(timeout=10)
        if self.directory:
            shutil.rmtree(self.directory, ignore_errors=True)

    def __enter__(self):
        return self

    def __exit__(self, kind, error, traceback):
        if kind is not None:
            print(self.output.decode(errors="replace"))
        self.close()

    def wait_for(self, text, seconds=30):
        """Read the console until `text` appears after what was last waited for; the
        host's time when it did."""
        deadline = time.monotonic() + seconds
        while (found := self.output.find(text, self.read_to)) < 0:
            for alarm in self.alarms:
                if alarm in self.output:
                    raise RuntimeError(f"guest printed {alarm.decode()!r}")
            if time.monotonic() > deadline or self.process.poll() is not None:
                raise RuntimeError(f"guest did not print {text.decode()!r}")
            if self.selector.select(0.01):
                self.output.extend(os.read(self.process.stdout.fileno(), 4096))
        self.read_to = found + len(text)
        return time.monotonic()

    def rest_of_line(self, marker):
        """Wait for `marker` and for its line to end; what the line says after it."""
        self.wait_for(marker)
        start = self.read_to
        self.wait_for(b"\n")
        return bytes(self.output[start:self.read_to]).strip().decode()

    def printed_after(self, seconds):
        """Whatever the guest prints in the next `seconds`, after what was last waited for."""
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if self.selector.select(0.05):
                self.output.extend(os.read(self.process.stdout.fileno(), 4096))
        return bytes(self.output[self.read_to:])

    def host_cpu_seconds(self):
        """Host CPU time the emulator has used so far, all its threads together."""
        with open(f"/proc/{self.process.pid}/stat", encoding="ascii") as stat:
            fields = stat.read().rsplit(")", 1)[1].split()
        return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")  # utime + stime

    def screen(self):
        """What the display shows, as its rows of text (guest_screen.py)."""
        path = f"{self.directory}/screen.ppm"
        self.ask_monitor(self.monitor, "screendump", {"filename": path, "device": "gpu"})
        return picture_rows(path)

    def screen_shows(self, expected, seconds=10):
        """Wait until the display's rows are exactly `expected`."""
        deadline = time.monotonic() + seconds
        while (rows := self.screen()) != expected:
            if time.monotonic() > deadline:
                both = "\n".join(f"  {number:2} |{shown:<{COLUMNS}}| {wanted}"
                                 for number, (shown, wanted) in enumerate(zip(rows, expected)))
                raise RuntimeError(f"the display (left) is not what the shell printed (right):\n{both}")
            time.sleep(0.1)

    def type(self, line, *expected):
        """Type a line at the shell and wait for these texts, in order: on the keyboard if
        the guest has one, else through the serial port."""
        if self.typed_on_keys:
            for character in line + "\n":
                key = KEY_NAMES.get(character, character)
                if character.isupper():
                    key = f"shift-{character.lower()}"
                self.ask_monitor(self.monitor, "human-monitor-command",
                                 {"command-line": f"sendkey {key} 20"})
                time.sleep(0.03)  # the key is held for 20 ms: let it come up
        else:
            self.process.stdin.write(line.encode() + b"\r")  # what a terminal sends for Enter
            self.process.stdin.flush()
        for text in expected:
            self.wait_for(text)


def prompt_on_backend(guest, backend, console_input=INPUT_SERIAL):
    """Wait for the shell's prompt, on a disk that works the way this build should have
    it. The shell and the services were read from the disk by tasks on the way there, so
    by the prompt the kernel has seen the disk's interrupt complete a request, or, on a
    polled disk, never will. `console_input` is the kernel's line about which device the
    console is typed on."""
    name = guest.rest_of_line(BACKEND)
    if name != backend:
        raise RuntimeError(f"the disk's backend is {name!r}, expected {backend!r}")
    guest.wait_for(console_input)
    guest.wait_for(PROMPT)
    if (IRQ_OBSERVED in guest.output) != (backend == IRQ_BACKEND):
        raise RuntimeError(f"backend {backend}, and the console disagrees about disk interrupts")


def calls_into_the_firmware(trap_log):
    """How often the kernel called the firmware, from the emulator's record of traps."""
    with open(trap_log, encoding="ascii", errors="replace") as log:
        return sum("desc=supervisor_ecall" in line for line in log)


def console_is_the_kernels_own(directory, volume):
    """The kernel writes the serial port itself. Through the firmware every byte would be
    a call into it, and the emulator records each such call: a boot to the prompt prints
    thousands of bytes and makes a handful of calls (the clock, the other CPUs)."""
    trap_log = os.path.join(directory, "traps.log")
    with Guest(f"boot_vol={volume}", disks=[IMAGE], trap_log=trap_log) as guest:
        guest.wait_for(BANNER)
        start = guest.read_to
        guest.wait_for(PROMPT)
        printed = guest.read_to - start
        if FIRMWARE_CONSOLE in guest.output:
            raise RuntimeError("the kernel printed through the firmware on a machine with a serial port")
    calls = calls_into_the_firmware(trap_log)
    if printed < 1000 or calls * 10 > printed:
        raise RuntimeError(f"{calls} calls into the firmware for {printed} bytes of console")
    print(f"the kernel's console is its own: {printed} bytes printed, {calls} calls into the firmware")


def tree_without_serial_port(directory, bootargs):
    """The device tree of the emulator's machine with its serial port renamed to a kind
    the firmware knows and the kernel does not; its path."""
    tree = os.path.join(directory, "no-serial.dtb")
    subprocess.run([QEMU, "-machine", f"virt,dumpdtb={tree}", "-smp", "1", "-m", "128M", "-kernel", KERNEL,
                    "-display", "none", "-append", bootargs,
                    "-global", "virtio-mmio.force-legacy=false"],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run(["fdtput", "-t", "s", tree, "/soc/serial@10000000", "compatible", "ns16550"], check=True)
    return tree


def console_falls_back_to_the_firmware(directory, volume):
    """A machine whose device tree names no serial port the kernel drives. The kernel
    prints through the firmware, says so, and comes up; the emulator's record then has a
    call for every byte. And without a keyboard either, init has no device to type the
    console on: it says so and starts nothing."""
    bootargs = f"boot_vol={volume}"
    tree = tree_without_serial_port(directory, bootargs)
    trap_log = os.path.join(directory, "firmware-console-traps.log")
    # Without a serial port the console's input is a keyboard, or the boot has none.
    with Guest(bootargs, disks=[IMAGE], device_tree=tree, trap_log=trap_log,
               input_device="virtio-keyboard-device") as guest:
        guest.wait_for(FIRMWARE_CONSOLE)
        guest.wait_for(BANNER)
        start = guest.read_to
        guest.wait_for(INPUT_KEYBOARD)
        guest.wait_for(PROMPT)
        printed = guest.read_to - start
        guest.type("help", b"Commands: help, ls, cat", PROMPT)
    calls = calls_into_the_firmware(trap_log)
    if calls < printed:
        raise RuntimeError(f"only {calls} calls into the firmware for {printed} bytes of console")
    print(f"a device tree without the serial port: the kernel says it prints through the firmware "
          f"({printed} bytes, {calls} calls) and comes up")
    with Guest(bootargs, disks=[IMAGE], device_tree=tree, alarms=()) as guest:
        guest.wait_for(b"[init] FATAL: The machine has no device to type the console on.")
        if PROMPT in guest.printed_after(1.0) or b"Terminating Task" in guest.output:
            raise RuntimeError("init went on, or ended, without a device to type the console on")
    print("neither a serial port nor a keyboard: init says so, starts nothing, and stays")


def boot_reaches_the_shell(memory, volume, cpus=1):
    with Guest(f"boot_vol={volume}", memory, [IMAGE], cpus=cpus) as guest:
        # With several harts the firmware enters the kernel on whichever it picks.
        for line in (BANNER, b"[CPU] RISC-V hart 0x", f", rv{BITS}".encode(),
                     b"[CPU] Supervisor access to user pages: off",
                     b"[CPU] Paging on (" + PAGING + b")",
                     # QEMU's virt machine counts time at 10 MHz: ten ticks a microsecond.
                     b"[CLOCK] Counter cycles per microsecond: 0x000000000000000A",
                     b"[BLOCK] virtio disks found: 0x0000000000000001", SELECTED,
                     f"[SMP] CPUs online: 0x{cpus:016X}".encode(),
                     IRQ_ENABLED, BACKEND + IRQ_BACKEND.encode(), INPUT_SERIAL,
                     b"[shell loader] Starting shell.elf from the disk", IRQ_OBSERVED,
                     b"[shell.elf] No display on this machine; console output only.",
                     b"[ns.elf] Name Service ready", b"[fs_server.elf] ExoFS server ready",
                     b"[fs_router.elf] Router ready", PROMPT):
            guest.wait_for(line)
    print(f"boots to the shell with {memory} of memory and {cpus} CPU(s)")


def disks_give(what, volume, disks, *expected, **guest_options):
    """Boot with these disks attached and require these console lines, in order."""
    with Guest(f"boot_vol={volume}", disks=disks, **guest_options) as guest:
        for line in expected:
            guest.wait_for(line)
    print(f"{what}: {expected[-2 if expected[-1] in (REFUSED, PROMPT) else -1].decode()}")


def disk_selection(directory, volume):
    def found(count):
        return f"[BLOCK] virtio disks found: 0x{count:016X}".encode()

    other = make_disk(directory, "other.img", "ffeeddccbbaa99887766554433221100")
    # One hex digit from the boot volume's ID, in its last byte.
    near = make_disk(directory, "near.img", volume[:-1] + ("0" if volume[-1] != "0" else "1"))
    # No identity sector, and a filesystem that carries the very ID asked for: the kernel
    # does not read filesystems, so this is not the boot disk.
    filesystem_only = make_disk(directory, "fsonly.img", filesystem_volume=volume)
    tiny = empty_disk(directory, "tiny.img", FILESYSTEM_LBA)
    blank = empty_disk(directory, "blank.img", 1024)
    twin = shutil.copy(IMAGE, os.path.join(directory, "twin.img"))
    bad_magic = changed_copy(directory, "badmagic.img", 512)  # first byte of the identity sector

    disks_give("no disk", volume, [], found(0), NO_MATCH, REFUSED)
    disks_give("a disk with another ID", volume, [other], found(1), NO_MATCH, REFUSED)
    disks_give("an ID that differs in its last digit", volume, [near], found(1), NO_MATCH, REFUSED)
    disks_give("the right ID behind a damaged magic", volume, [bad_magic], found(1), NO_MATCH, REFUSED)
    disks_give("the right ID in a filesystem, no identity sector", volume, [filesystem_only],
               found(1), NO_MATCH, REFUSED)
    disks_give("a blank disk", volume, [blank], found(1), NO_MATCH, REFUSED)
    disks_give("the boot disk among three others", volume, [other, blank, IMAGE, filesystem_only],
               found(4), SELECTED, PROMPT)
    disks_give("all eight transports in use", volume, [other] * 7 + [IMAGE], found(8), SELECTED, PROMPT)
    disks_give("two disks with the boot volume's ID", volume, [IMAGE, twin],
               found(2), b"[BLOCK] Ambiguous boot disks.", REFUSED)
    # Fail closed: a disk that cannot be examined stops the boot, even next to the right one.
    disks_give("a disk too small to hold a filesystem", volume, [tiny, IMAGE], found(2), INCOMPLETE, REFUSED)
    disks_give("a disk whose reads fail", volume, [twin], found(1), INCOMPLETE, REFUSED, read_error=True)
    disks_give("a disk behind the legacy transport", volume, [IMAGE],
               b"[BLOCK] Uninspectable virtio disk", found(0), INCOMPLETE, REFUSED,
               legacy_transport=True)


def the_filesystem_is_not_the_kernels(directory, volume):
    """The kernel chooses its disk by the identity sector and never reads the filesystem.
    What is in the filesystem is for the programs that mount it to accept or refuse."""
    with open(SHELL_SLOT, "rb") as source:
        shell = source.read()
    # An older, read-only format on a disk with the right identity: chosen, mounted, read.
    old_id = "0123456789abcdef0123456789abcdef"
    old = make_disk(directory, "exofs002.img", old_id, exofs_format=2, files=PROGRAMS, shell=shell)
    with Guest(f"boot_vol={old_id}", disks=[old]) as guest:
        guest.wait_for(SELECTED)
        guest.wait_for(PROMPT)
        guest.type("cat readme.txt", b"Welcome to ExoFS!", PROMPT)
        guest.type("touch new.txt", b"read-only", PROMPT)
    print("an EXOFS002 disk with the right identity: chosen by the kernel, mounted read-only")

    # A superblock with one bit wrong: the kernel still chooses the disk, and the shell's
    # filesystem code is what refuses it.
    damaged = changed_copy(directory, "damaged.img", FILESYSTEM_LBA * 512 + 200)
    with Guest(f"boot_vol={volume}", disks=[damaged], alarms=ALARMS[:-1]) as guest:
        guest.wait_for(SELECTED)
        guest.wait_for(b"exited with non-zero status")
        if PROMPT in guest.printed_after(1.0):
            raise RuntimeError("the shell came up on a damaged filesystem")
    print("a damaged superblock on the boot disk: chosen by the kernel, refused by the shell")


def boot_volume_argument(bootargs, verdict):
    """The kernel's verdict on its arguments: was a boot volume named at all?"""
    with Guest(bootargs) as guest:
        guest.wait_for(verdict)
        guest.wait_for(REFUSED)
    print(f"{bootargs!r}: {verdict.decode()}")


def boot_volume_arguments(volume):
    boot_volume_argument(f"quiet boot_vol={volume.upper()} debug", NO_MATCH)
    boot_volume_argument(None, UNNAMED)
    boot_volume_argument("", UNNAMED)
    boot_volume_argument(f"boot_vol={volume[:-1]}", UNNAMED)            # 31 digits
    boot_volume_argument(f"boot_vol={volume}0", UNNAMED)                # 33 digits
    boot_volume_argument(f"boot_vol={volume[:19]}g{volume[20:]}", UNNAMED)
    boot_volume_argument("boot_vol=" + "0" * 32, UNNAMED)               # "none" in a superblock
    boot_volume_argument(f"xboot_vol={volume}", UNNAMED)                # another argument's tail


def shell_session(volume, cpus, backend=IRQ_BACKEND, input_device=None):
    """Everything between a task and the kernel, in use: typed input through the serial
    port's interrupt or the keyboard's, the filesystem services, the disk, program
    loading, time slices."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], cpus=cpus, input_device=input_device) as guest:
        prompt_on_backend(guest, backend, INPUT_KEYBOARD if input_device else INPUT_SERIAL)
        guest.type("help", b"Commands: help, ls, cat", PROMPT)
        guest.type("ls", b"readme.txt", b"hello.elf", b"fs_router.elf", PROMPT)
        guest.type("cat readme.txt", b"Welcome to ExoFS!", PROMPT)
        # A program's own lines, then its end: not the prompt, which comes back before both.
        guest.type("run hello.elf", b"Hello from a standalone ELF binary loaded via ExoFS!",
                   b"(clean SYS_EXIT")
        guest.type("touch note.txt", b"Created note.txt", PROMPT)
        # The shell's write ends the text with a newline: 14 characters, 15 bytes.
        guest.type("write note.txt typed-on-riscv", b"Wrote 15 bytes to note.txt", PROMPT)
        guest.type("cat note.txt", b"typed-on-riscv", PROMPT)
        guest.type("rm note.txt", b"Removed note.txt", PROMPT)
        guest.type("cat note.txt", b"File not found or unreadable: note.txt", PROMPT)
        # A name that needs Shift on a keyboard, for a letter and for a sign.
        guest.type("touch Up_1.txt", b"Created Up_1.txt", PROMPT)
        guest.type("rm Up_1.txt", b"Removed Up_1.txt", PROMPT)
        # A task that never yields: the shell still answers (on one CPU because the tick
        # takes the CPU from it), and the task still gets its turn.
        guest.type("bg spinner.elf", b"Background Task", PROMPT)
        guest.type("mem", b"Free 4 KiB frames:", PROMPT)
        guest.wait_for(b"] beat #2", 60)
        guest.type("cat readme.txt", b"Welcome to ExoFS!", PROMPT)
    print(f"shell session with {cpus} CPU(s) on {backend}, typed "
          f"{'on a virtio keyboard' if input_device else 'through the serial port'}: files read, a "
          "program run, a file written and removed, a busy task and the shell side by side")


def idle_at_the_prompt(volume, cpus, input_device=None, display=False):
    """Nothing polls: with the shell waiting for a key, every CPU sleeps and the tick is
    paused, so the emulator uses next to no host CPU."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], cpus=cpus, input_device=input_device,
               display=display) as guest:
        guest.wait_for(PROMPT)
        time.sleep(1.0)  # let what the boot left running finish
        before = guest.host_cpu_seconds()
        time.sleep(IDLE_SECONDS)
        used = (guest.host_cpu_seconds() - before) / IDLE_SECONDS
        if used > IDLE_LIMIT:
            raise RuntimeError(f"idle guest with {cpus} CPU(s) used {used:.0%} of a host CPU")
        # And it is asleep, not stuck: a key still wakes it.
        guest.type("help", b"Commands: help, ls, cat", PROMPT)
    devices = " and ".join(["a keyboard"] * bool(input_device) + ["a display"] * display)
    print(f"idle at the prompt with {cpus} CPU(s){' and ' + devices if devices else ''}: "
          f"{used:.1%} of one host CPU")


def display_shows_what_the_shell_prints(volume, cpus, input_device=None):
    """A virtio GPU as the display. The shell prints the same text on the serial console
    and on the display, so the screen, read back from its pixels, must be the serial
    console's text laid out by the shell's rules: after a clear, through lines longer
    than a row, and on through more lines than the screen has, which scrolls it."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], cpus=cpus, input_device=input_device,
               display=True) as guest:
        guest.wait_for(DISPLAY_FOUND)
        guest.wait_for(PROMPT)
        if INPUT_NONE_SHOWN in guest.output:
            raise RuntimeError("the shell says the machine has no display")
        # From a cleared screen, what the shell prints is all that the display holds.
        guest.type("clear", PROMPT)
        start = guest.read_to - len(PROMPT)

        def printed():
            return bytes(guest.output[start:]).decode().replace("\r", "")

        guest.screen_shows(["exo>"] + [""] * (ROWS - 1))
        guest.type("cat readme.txt", b"Welcome to ExoFS!", PROMPT)
        guest.screen_shows(as_displayed(printed()))
        if len(max(printed().split("\n"), key=len)) <= COLUMNS:
            raise RuntimeError("the readme no longer has a line longer than a row of the display")
        rows_before = len(printed().split("\n"))
        for command, answer in (("help", b"Commands: help, ls, cat"), ("ls", b"fs_router.elf"),
                                ("mem", b"Free 4 KiB frames:"), ("ls", b"fs_router.elf"),
                                ("touch Shown_1.txt", b"Created Shown_1.txt"),
                                ("rm Shown_1.txt", b"Removed Shown_1.txt")):
            guest.type(command, answer, PROMPT)
        if len(printed().split("\n")) <= ROWS or rows_before >= ROWS:
            raise RuntimeError("the session did not print past the end of the screen")
        guest.screen_shows(as_displayed(printed()))
    print(f"a virtio GPU as the display with {cpus} CPU(s), typed "
          f"{'on a virtio keyboard' if input_device else 'through the serial port'}: the screen is what "
          "the shell printed, cleared, wrapped and scrolled")


def drivers_stop_with_the_shell(volume, input_device=None, display=False):
    """The shell exits: the console's input driver, which it wakes to tell, exits too, and
    so does the display's driver, whose doorbell has lost the one task that rang it. Each
    resets its virtio device first, so the display then shows no picture of the shell's."""
    exits = 2 + display
    with Guest(f"boot_vol={volume}", disks=[IMAGE], input_device=input_device, display=display) as guest:
        guest.wait_for(PROMPT)
        guest.type("exit", b"Shutting down system services")
        for _ in range(exits):
            guest.wait_for(b"(clean SYS_EXIT")
        if b"WARNING" in guest.output[guest.output.find(b"Shutting down"):]:
            raise RuntimeError("the shell could not wake its input driver")
        if display:
            try:
                guest.screen()
            except RuntimeError:
                pass  # the emulator's own notice, in no font of ours: the device was reset
            else:
                raise RuntimeError("the display still shows the shell's picture after its driver exited")
    devices = " and ".join([input_device or "the serial port"] + ["a display"] * display)
    print(f"exit with {devices}: {exits} tasks end cleanly")


def input_device_without_enter(volume):
    """A virtio input device that is not a keyboard: its driver says so, nothing types,
    and the shell, which is given no input, ends the boot loudly."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], alarms=ALARMS[:-1],
               input_device="virtio-tablet-device") as guest:
        guest.wait_for(INPUT_KEYBOARD)
        guest.wait_for(NOT_A_KEYBOARD)
        guest.wait_for(b"exited with non-zero status")
        if PROMPT in guest.printed_after(1.0):
            raise RuntimeError("the shell came up without a console input driver")
    print("a virtio tablet as the only input device: refused by the keyboard driver, no shell")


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


def written_file_survives_a_restart(directory, volume, cpus, backend=IRQ_BACKEND):
    disk = shutil.copy(IMAGE, os.path.join(directory, f"kept{cpus}-{backend}.img"))
    with Guest(f"boot_vol={volume}", disks=[disk], keep_writes=True, cpus=cpus) as guest:
        prompt_on_backend(guest, backend)
        guest.type("touch kept.txt", b"Created kept.txt", PROMPT)
        guest.type("write kept.txt still-here", b"Wrote 11 bytes to kept.txt", PROMPT)  # with its newline
    with Guest(f"boot_vol={volume}", disks=[disk], keep_writes=True, cpus=cpus) as guest:
        prompt_on_backend(guest, backend)
        guest.type("cat kept.txt", b"still-here", PROMPT)
    print(f"a written file is on the disk after a restart ({cpus} CPU(s), {backend})")


def no_physical_address_is_a_pointer(volume, backend):
    """On a build that reaches RAM through an alias only, everything that touches a
    frame: loading programs, the filesystem services' shared buffers, the disk by
    interrupt or polled through the kernel's own buffer, a restart, and on the
    interrupt-driven build the keyboard's and the display's drivers. A physical address
    used as a pointer anywhere on those paths is the kernel fault every boot fails on."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE]) as guest:
        guest.wait_for(RAM_ALIASED)
        guest.wait_for(PROMPT)
    with tempfile.TemporaryDirectory(prefix="exo-riscv-") as directory:
        for cpus in CPU_COUNTS:
            shell_session(volume, cpus, backend)
            written_file_survives_a_restart(directory, volume, cpus, backend)
    if backend == IRQ_BACKEND:
        shell_session(volume, 4, input_device="virtio-keyboard-device")
        display_shows_what_the_shell_prints(volume, 1)
    print(f"RAM reached through its alias alone, disk {backend}: no physical address was used as a pointer")


def cpus_exchange_messages(volume):
    """The boot CPU sends every other CPU a message and gets each one's answer, before
    any task runs: the interrupt one CPU raises on another, taken without the kernel lock."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], cpus=4) as guest:
        guest.wait_for(b"[SMP] CPUs online: 0x0000000000000004")
        guest.wait_for(b"[MAILBOX TEST] PASS")
        guest.wait_for(PROMPT)
    print("four CPUs exchange mailbox messages")


def kernel_fault_is_reported(volume, cpus):
    """The first syscall of the first task writes to an unmapped kernel address."""
    with Guest(f"boot_vol={volume}", disks=[IMAGE], alarms=(), cpus=cpus) as guest:
        for text in (b"*** KERNEL RING-0 EXCEPTION ***", b"(Store page fault)",
                     b"address=" + UNMAPPED_ADDRESS, b"System halted."):
            guest.wait_for(text)
        # Every other CPU stops too: nothing more is printed, and no shell comes up.
        if guest.printed_after(1.5).strip():
            raise RuntimeError("guest went on after the kernel fault")
    print(f"a fault in the kernel with the kernel lock held is reported and stops {cpus} CPU(s)")


def clock_agrees_with_the_host(volume):
    markers = (b"[CLOCK TEST] start", b"[CLOCK TEST] delayed", b"[CLOCK TEST] timed out")
    with Guest(f"boot_vol={volume}", disks=[IMAGE]) as guest:
        seen = [guest.wait_for(marker) for marker in markers]
        for name, start, end in (("delay", seen[0], seen[1]), ("timed-out wait", seen[1], seen[2])):
            elapsed = end - start
            print(f"{name}: {elapsed:.3f}s on the host for 1s in the guest")
            if not CLOCK_TOLERANCE[0] <= elapsed <= CLOCK_TOLERANCE[1]:
                raise RuntimeError(f"{name} took {elapsed:.3f}s, outside {CLOCK_TOLERANCE} of 1s")


def main():
    # Here and not above: the ARM suite takes make_disk() and volume_of() from this file.
    if ARCH not in ("riscv_64", "riscv_32"):
        sys.exit(f"ARCH={ARCH}: this suite is about riscv_64 and riscv_32")
    build()
    volume = volume_of(IMAGE)
    with tempfile.TemporaryDirectory(prefix="exo-riscv-") as directory:
        # 2G is more than the gigabyte of RAM the kernel manages, and puts the device
        # tree outside it.
        for memory in ("128M", "64M", "2G"):
            boot_reaches_the_shell(memory, volume)
        console_is_the_kernels_own(directory, volume)
        console_falls_back_to_the_firmware(directory, volume)
        disk_selection(directory, volume)
        the_filesystem_is_not_the_kernels(directory, volume)
        boot_volume_arguments(volume)
        for cpus in CPU_COUNTS:
            if cpus > 1:
                boot_reaches_the_shell("128M", volume, cpus)
            shell_session(volume, cpus)
            written_file_survives_a_restart(directory, volume, cpus)
            idle_at_the_prompt(volume, cpus)
            shell_session(volume, cpus, input_device="virtio-keyboard-device")
            idle_at_the_prompt(volume, cpus, input_device="virtio-keyboard-device", display=True)
        display_shows_what_the_shell_prints(volume, 1, input_device="virtio-keyboard-device")
        display_shows_what_the_shell_prints(volume, 4)
        input_device_without_enter(volume)
        drivers_stop_with_the_shell(volume)
        drivers_stop_with_the_shell(volume, input_device="virtio-keyboard-device", display=True)
        tasks_run_on_several_cpus(volume)
    try:
        # The disk polled: what a task's request does when no interrupt serves it, the
        # one path on which the kernel lock is given up in the middle of a syscall.
        build("-DEXO_BLOCK_POLL_ONLY")
        with tempfile.TemporaryDirectory(prefix="exo-riscv-") as directory:
            for cpus in CPU_COUNTS:
                shell_session(volume_of(IMAGE), cpus, POLLED_BACKEND)
                written_file_survives_a_restart(directory, volume_of(IMAGE), cpus, POLLED_BACKEND)
        if BITS == 64:
            build("-DEXO_RAM_ALIAS_TEST")
            no_physical_address_is_a_pointer(volume_of(IMAGE), IRQ_BACKEND)
            build("-DEXO_RAM_ALIAS_TEST -DEXO_BLOCK_POLL_ONLY")
            no_physical_address_is_a_pointer(volume_of(IMAGE), POLLED_BACKEND)
        else:
            print("NOT RUN on 32 bits: RAM through an alias (its addresses have no room for one)")
        build("-DEXO_KERNEL_FAULT_TEST")
        for cpus in CPU_COUNTS:
            kernel_fault_is_reported(volume_of(IMAGE), cpus)
        build("-DEXO_MAILBOX_TEST")
        cpus_exchange_messages(volume_of(IMAGE))
        build("-DEXO_CLOCK_TEST")
        clock_agrees_with_the_host(volume_of(IMAGE))
    finally:
        build()
    print(f"RISC-V system tests passed ({ARCH})")


if __name__ == "__main__":
    main()
