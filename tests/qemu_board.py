"""The machine the QEMU suites boot: one place for what depends on it.

Which machine is said the way the Makefile is told, by ARCH in the environment: a PC
(x86_64, the default, or ARCH=x86_32 with its CPU in 32-bit mode), or the emulator's virt machine for
RISC-V (ARCH=riscv_64, ARCH=riscv_32) or ARM (ARCH=arm_64, ARCH=arm_32). A suite takes from here the
emulator's name, the machine's build directory, how its disk image is put together and
the options that boot it, and adds what only that suite needs. What a suite types
reaches the guest as key presses (the emulator's "sendkey"): a PS/2 keyboard on the PC,
a virtio keyboard on the virt machines.
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import mkdisk_image  # noqa: E402  (found through the line above)

ARCH = os.environ.get("ARCH", "x86_64")
if ARCH not in ("x86_64", "x86_32", "riscv_64", "riscv_32", "arm_64", "arm_32"):
    sys.exit(f"ARCH={ARCH}: the suites know x86_64, x86_32, riscv_64, riscv_32, arm_64 and arm_32")
PC = ARCH in ("x86_64", "x86_32")
# The emulator's own name for the CPU. The one for 64-bit ARM has the 32-bit CPUs too.
QEMU = "qemu-system-" + {"arm_64": "aarch64", "arm_32": "aarch64", "riscv_64": "riscv64",
                         "riscv_32": "riscv32", "x86_32": "i386"}.get(ARCH, ARCH)
# The CPU model of a virt machine, where the emulator must be told one.
VIRT_CPU = {"arm_64": "max", "arm_32": "cortex-a15"}
BUILD = "build" if ARCH == "x86_64" else f"build/{ARCH}"
IMAGE = f"{BUILD}/os.img"


def built(*names):
    """Files of this machine's build, by name: built("hello.elf", "ns.elf")."""
    return [f"{BUILD}/{name}" for name in names]


def make(*arguments, **options):
    """Run make for this machine."""
    return subprocess.run(["make", f"ARCH={ARCH}", *arguments], check=True, **options)


def make_image(image, filesystem, shell=f"{BUILD}/shell_disk.bin"):
    """Put the machine's disk image together around a filesystem image: with the boot
    loader and the kernel on a PC, with the shell alone where the firmware loads the
    kernel."""
    if PC:
        subprocess.run(["python3", "tools/mkboot_image.py", image, filesystem,
                        "--build", BUILD, "--shell", shell], check=True)
    else:
        subprocess.run(["python3", "tools/mkdisk_image.py", image, filesystem,
                        "--shell", shell], check=True)


def cpu_options(kvm=False, apic=True):
    """The machine, the accelerator and the CPU model. On a PC under TCG the model gets
    RDRAND added, because the kernel refuses to boot without a hardware random generator,
    and a 32-bit one NX, which the emulator's has not and that kernel needs: it has no
    long mode, so nothing that kernel does can come to rest on one.
    `apic=False` gives a CPU without a local APIC, which the kernel runs on one CPU. The
    virt machines run under TCG only: this host cannot run such a guest under KVM. The
    64-bit ARM one gets the CPU model with every feature the emulator knows, which is the
    one that has PAN: with it the kernel reaches a task's memory only through its window."""
    if not PC:
        if kvm or not apic:
            sys.exit("--kvm and --no-apic are for the PC; a virt machine has neither")
        return ["-machine", "virt"] + (["-cpu", VIRT_CPU[ARCH]] if ARCH in VIRT_CPU else [])
    if kvm:
        return ["-enable-kvm", "-cpu", "host"]
    model = "qemu64,+rdrand" if ARCH == "x86_64" else "qemu32,+rdrand,+nx"
    return ["-cpu", model if apic else f"{model},-apic"]


def boot_options(image, snapshot="on", display=True):
    """What boots `image` on a virt machine: the kernel, which the firmware or the
    emulator loads, told which volume to boot from; the disk; a keyboard to type on; and a display unless
    the suite wants the machine without one. A PC boots from its disk alone and has its
    keyboard and display built in, so a PC suite attaches its own disks."""
    if PC:
        raise RuntimeError("a PC suite attaches its own disks")
    options = ["-kernel", f"{BUILD}/kernel.elf",
               "-append", f"boot_vol={mkdisk_image.read_volume_id(image).hex()}",
               "-global", "virtio-mmio.force-legacy=false",
               "-drive", f"id=boot,if=none,format=raw,file={image},snapshot={snapshot}",
               "-device", "virtio-blk-device,drive=boot",
               "-device", "virtio-keyboard-device"]
    return options + (["-device", "virtio-gpu-device"] if display else [])


def qemu_version():
    """The emulator's version line, for a benchmark log."""
    return subprocess.check_output([QEMU, "--version"], text=True).splitlines()[0]


def user_toolchain():
    """(compiler, flags, linker, libraries) for a Ring-3 program, as the Makefile builds
    them. The linker is its command, the program with the options this machine's programs
    are linked with (the ARM one must be told the machine's page size); the libraries are
    what this machine links into every program."""
    compiler, flags, linker, libraries = make(
        "-s", "--no-print-directory", "print-user-toolchain", stdout=subprocess.PIPE,
        text=True).stdout.split("\n")[:4]
    return compiler, flags.split(), linker.split(), libraries.split()
