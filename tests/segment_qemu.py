#!/usr/bin/env python3
"""A program cannot turn the CPU's state against the kernel (tests/segment_app.c, arm_state_app.c, mips_state_app.c).

On the PC the kernel finds the number of the CPU it runs on behind GS, a register any
program may load, and its copies rely on flags any program may set. The program calls the
kernel with all of them set against it, and runs through several ticks so. The system must
know it for the task it is, print what it prints the right way round, and serve the shell
afterwards on every CPU.

On ARM the program calls with a stack pointer that points nowhere, and on the 32-bit CPU from
Thumb code and with its data big-endian; and it looks for what it left itself in a register
that the next task could read. On MIPS it calls with every register the convention keeps
for the kernel or for an address set to nonsense, and finds nothing of the kernel's in them.

    python3 tests/segment_qemu.py --cpus 4 --kvm        (the PC; also with ARCH=x86_32)
    ARCH=arm_32 python3 tests/segment_qemu.py --cpus 4  (also with ARCH=arm_64, ARCH=mips_64)
"""
import os
import subprocess
import sys
import tempfile

from qemu_board import ARCH, PC, built, make_image
from ipc_sender_qemu import compile_user_app


def main():
    family = ARCH.partition("_")[0]
    if family == "riscv":
        sys.exit("RISC-V has no such state: run it on a PC, an ARM or a MIPS machine")
    name = "segment" if PC else f"{family}_state"
    option = ["--segment-test"] if PC else ["--state-test", f"{name}.elf"]
    with tempfile.TemporaryDirectory(prefix="exo-segment-") as directory:
        program = compile_user_app(name, directory)
        filesystem = os.path.join(directory, "fs.img")
        image = os.path.join(directory, "os.img")
        subprocess.run([
            "python3", "tools/mkfs_exo.py", filesystem, "ports/outbound/exo_config.h",
            "adapters/user/readme.txt", *built("hello.elf", "ns.elf", "fs_server.elf", "fs_router.elf"), program,
        ], check=True)
        make_image(image, filesystem)
        subprocess.run([
            "python3", "tests/fs_router_qemu.py", "--image", image,
            "--normal-build", *option, *sys.argv[1:],
        ], check=True)


if __name__ == "__main__":
    main()
