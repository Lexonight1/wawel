#!/usr/bin/env python3
"""The flight recorder (core/trace/trace.h), in a guest: a kernel built with -DEXO_TRACE
records what it does, the shell's `trace` command prints the record, and it must be a
history that can have happened. Read out after a client and a server have exchanged
synchronous messages, its sends and replies must pair up; read out beside a task that
never yields, it must hold, event for event, what a program that leaves a known trail
did (tests/trace_app.c), with the ticks and interrupts of that time, and with more than one CPU at work where there
is more than one. Then it says who ran
on which CPU and for how long, which is what the recorder is for.

Build first, and build normally again afterwards:

    make EXTRA_CFLAGS=-DEXO_TRACE && python3 tests/trace_qemu.py --cpus 4 --kvm && make
    make ARCH=riscv_64 EXTRA_CFLAGS=-DEXO_TRACE && ARCH=riscv_64 python3 tests/trace_qemu.py --cpus 4

What is checked for any read-out is in tests/trace_report.py (check()), which also reads
a saved console: python3 tests/trace_report.py serial.log."""
import os
import subprocess
import sys
import tempfile

from qemu_board import built, make_image
from ipc_sender_qemu import compile_user_app, require_build_flag


def main():
    require_build_flag("EXO_TRACE")
    with tempfile.TemporaryDirectory(prefix="exo-trace-") as directory:
        program = compile_user_app("trace", directory)
        messengers = [compile_user_app(name, directory) for name in ("sync_srv", "sync_cli")]
        filesystem = os.path.join(directory, "fs.img")
        image = os.path.join(directory, "os.img")
        subprocess.run([
            "python3", "tools/mkfs_exo.py", filesystem, "ports/outbound/exo_config.h",
            "adapters/user/readme.txt", *built("spinner.elf", "ns.elf", "fs_server.elf", "fs_router.elf"), program, *messengers,
        ], check=True)
        make_image(image, filesystem)
        subprocess.run([
            "python3", "tests/fs_router_qemu.py", "--image", image,
            "--normal-build", "--trace-test", *sys.argv[1:],
        ], check=True)


if __name__ == "__main__":
    main()
