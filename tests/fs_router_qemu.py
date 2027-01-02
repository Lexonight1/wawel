#!/usr/bin/env python3
import argparse
import json
import os
import re
import selectors
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from qemu_board import ARCH, HAS_DISPLAY, HAS_KEYBOARD, IMAGE, ONE_HOST_THREAD, PC, QEMU, boot_options, cpu_options


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cpus", type=int, required=True)
    parser.add_argument("--kvm", action="store_true")
    parser.add_argument("--no-apic", action="store_true")
    parser.add_argument("--boot-only", action="store_true")
    parser.add_argument("--block-test", action="store_true")
    parser.add_argument("--large-block-test", action="store_true")
    parser.add_argument("--normal-build", action="store_true")
    parser.add_argument("--mailbox-test", action="store_true")
    parser.add_argument("--debug-log")
    parser.add_argument("--icount", type=int, metavar="SHIFT",
                        help="count the guest's time in instructions, 2^SHIFT ns each (TCG, one thread)")
    parser.add_argument("--show-serial", action="store_true",
                        help="copy the guest serial console to stderr as it arrives")
    parser.add_argument("--image", default=IMAGE)
    parser.add_argument("--ipc-sender-test", action="store_true")
    parser.add_argument("--legacy-readonly", action="store_true")
    parser.add_argument("--persist-test", choices=("write", "verify"))
    parser.add_argument("--writable-image", action="store_true")
    parser.add_argument("--invalid-disk", action="store_true")
    parser.add_argument("--privacy-test", action="store_true")
    parser.add_argument("--sync-ipc-test", action="store_true")
    parser.add_argument("--sharded", action="store_true")
    parser.add_argument("--shard-probe", action="store_true")
    parser.add_argument("--notification-test", action="store_true")
    parser.add_argument("--user-fault-test", action="store_true")
    parser.add_argument("--server-attack-test", action="store_true",
                        help="a program tries to end the name server and the router with messages")
    parser.add_argument("--exhaust-test", action="store_true",
                        help="a program tries to use up tasks, capabilities and the shell's mailbox")
    parser.add_argument("--time-test", action="store_true")
    parser.add_argument("--fpu-test", action="store_true",
                        help="fpu.elf and its copies each keep their own floating-point registers")
    parser.add_argument("--segment-test", action="store_true",
                        help="segment.elf calls the kernel with GS and its flags set against it")
    parser.add_argument("--state-test", metavar="PROGRAM",
                        help="a program calls the kernel with its CPU's state set against it "
                             "(arm_state.elf, mips_state.elf)")
    parser.add_argument("--large-test", action="store_true",
                        help="large.elf: a large image, a large stack and a large file, twice")
    parser.add_argument("--trace-test", action="store_true")
    parser.add_argument("--console-log-test", action="store_true")
    parser.add_argument("--console-switch-test", action="store_true",
                        help="F11, F12 and F10 switch the display between the sign-in console, the "
                             "console log and the shell, on a disk with an account and forge.elf")
    parser.add_argument("--driver-restart-test", action="store_true",
                        help="the shell of a build with -DEXO_DRIVER_RESTART_TEST ends drivers, and "
                             "the first task starts them again")
    parser.add_argument("--console-no-account-test", action="store_true",
                        help="on a disk made without an account nobody signs in")
    parser.add_argument("--pool-test", action="store_true")
    parser.add_argument("--bench", action="store_true")
    parser.add_argument("--ipc-bench", action="store_true")
    parser.add_argument("--worker-crash-test", action="store_true")
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--ahci-irq", action="store_true")
    parser.add_argument("--ahci-no-ncq", action="store_true")
    parser.add_argument("--ahci-staging-test", action="store_true")
    parser.add_argument("--block-async-test", action="store_true")
    parser.add_argument("--fs-async-test", action="store_true")
    parser.add_argument("--ahci-write-error", action="store_true")
    parser.add_argument("--ahci-syscall-error-test", action="store_true")
    parser.add_argument("--ide-scratch", action="store_true")
    parser.add_argument("--no-display", action="store_true",
                        help="the shell is handed no display: on a PC the build is one with "
                             "-DEXO_NO_DISPLAY_TEST, elsewhere the machine is started without one")
    args = parser.parse_args()
    pc_only = [option for option in (
        "kvm", "no_apic", "ahci", "ahci_irq", "ahci_no_ncq", "ahci_staging_test", "ahci_write_error",
        "ahci_syscall_error_test", "ide_scratch", "block_test", "large_block_test", "block_async_test",
        "legacy_readonly", "invalid_disk", "segment_test") if getattr(args, option)]
    if pc_only and not PC:
        parser.error("for the PC only: " + ", ".join("--" + option.replace("_", "-") for option in pc_only))
    if not HAS_DISPLAY:
        if args.console_switch_test or args.console_no_account_test:
            parser.error("the consoles are shown on a display, and this machine has none")
        args.no_display = True
    if args.ahci_irq and (not args.ahci or args.no_apic):
        parser.error("--ahci-irq requires --ahci and an APIC")
    if args.ahci_no_ncq and not args.ahci_irq:
        parser.error("--ahci-no-ncq requires --ahci-irq")
    if args.ide_scratch and not args.ahci:
        parser.error("--ide-scratch requires --ahci")
    if args.large_block_test and not args.block_test:
        parser.error("--large-block-test requires --block-test")
    if args.ahci_write_error and (not args.ahci or args.persist_test or args.writable_image or
                                  args.large_block_test or args.boot_only or args.invalid_disk):
        parser.error("--ahci-write-error requires --ahci and a small temporary writable image")
    if args.ahci_write_error and os.path.getsize(args.image) > 32 * 1024 * 1024:
        parser.error("--ahci-write-error requires an image no larger than 32 MiB")
    if args.ahci_syscall_error_test and (not args.ahci_write_error or not args.block_test):
        parser.error("--ahci-syscall-error-test requires --ahci-write-error and --block-test")

    with tempfile.TemporaryDirectory(prefix="exo-router-test-") as directory:
        if args.large_block_test:
            image = os.path.join(directory, "large.img")
            shutil.copyfile(args.image, image)
            with open(image, "r+b") as target:
                target.truncate((0x10000000 + 8) * 512)
            args.image = image
        if args.ahci_write_error:
            image = os.path.join(directory, "fault.img")
            shutil.copyfile(args.image, image)
            with open(image, "rb") as source:
                before_fault = source.read()
            config = os.path.join(directory, "blkdebug.conf")
            with open(config, "w", encoding="ascii") as target:
                target.write('[inject-error]\nevent = "write_aio"\nerrno = "5"\nonce = "on"\n')
            args.image = image
        qmp_path = os.path.join(directory, "qmp.sock")
        command = [
            QEMU, "-smp", str(args.cpus),
            "-display", "none", "-serial", "stdio", "-monitor", "none",
            "-qmp", f"unix:{qmp_path},server=on,wait=off", "-no-reboot",
        ]
        snapshot = "off" if args.persist_test or args.writable_image or args.ahci_write_error else "on"
        if not PC:
            command += boot_options(args.image, snapshot, display=not args.no_display)
        elif args.ahci:
            disk_file = f"blkdebug:{config}:{args.image}" if args.ahci_write_error else args.image
            error_mode = ",werror=report" if args.ahci_write_error else ""
            command += ["-drive", f"id=boot,if=none,format=raw,file={disk_file},snapshot={snapshot}{error_mode}",
                        "-device", "ich9-ahci,id=ahci",
                        "-device", "ide-hd,drive=boot,bus=ahci.0,bootindex=1"]
            if args.ide_scratch:
                scratch = os.path.join(directory, "scratch.img")
                with open(scratch, "wb") as target:
                    target.truncate(1024 * 1024)
                command += ["-drive", f"id=scratch,if=none,format=raw,file={scratch},snapshot=on",
                            "-device", "ide-hd,drive=scratch,bus=ide.0,unit=0,bootindex=2"]
        else:
            command += ["-drive", f"format=raw,file={args.image},snapshot={snapshot}"]
        command += cpu_options(args.kvm, apic=not args.no_apic)
        if args.debug_log:
            command += ["-d", "int,cpu_reset", "-D", args.debug_log]
        if args.icount is not None:
            command += ["-accel", "tcg,thread=single", "-icount", f"shift={args.icount}"]

        process = subprocess.Popen(command, stdin=subprocess.DEVNULL if HAS_KEYBOARD else subprocess.PIPE,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        output = bytearray()
        try:
            monitor = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            monitor.settimeout(10)
            deadline = time.monotonic() + 10
            while True:
                try:
                    monitor.connect(qmp_path)
                    break
                except (FileNotFoundError, ConnectionRefusedError):
                    if process.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("QEMU monitor did not start")
                    time.sleep(0.05)
            stream = monitor.makefile("rwb", buffering=0)
            json.loads(stream.readline())

            def qmp(command_name, arguments=None):
                request = {"execute": command_name}
                if arguments is not None:
                    request["arguments"] = arguments
                stream.write(json.dumps(request).encode() + b"\n")
                while True:
                    reply = json.loads(stream.readline())
                    if "error" in reply:
                        raise RuntimeError(f"QMP error: {reply['error']}")
                    if "return" in reply:
                        return reply["return"]

            qmp("qmp_capabilities")
            selector = selectors.DefaultSelector()
            selector.register(process.stdout, selectors.EVENT_READ)

            def wait_for(needle, start=0, timeout=30):
                deadline = time.monotonic() + timeout
                while needle not in output[start:]:
                    # A test program that has failed says why, and nothing follows it.
                    if verdict := re.search(rb"\[[A-Z ]+ TEST\] FAIL[^\n]*\n", output[start:]):
                        raise RuntimeError(f"The test program failed: {verdict[0].decode().strip()}")
                    remaining = deadline - time.monotonic()
                    if remaining <= 0 or process.poll() is not None:
                        raise RuntimeError(f"Timed out waiting for {needle!r}")
                    if selector.select(min(remaining, 0.2)):
                        data = os.read(process.stdout.fileno(), 4096)
                        if not data:
                            raise RuntimeError("QEMU serial output closed")
                        output.extend(data)
                        if args.show_serial:
                            sys.stderr.buffer.write(data)
                            sys.stderr.buffer.flush()

            def finish_fault_test():
                process.terminate()
                process.wait(timeout=5)
                with open(args.image, "rb") as source:
                    if source.read() != before_fault:
                        raise RuntimeError("Failed AHCI writes modified the disk")

            if args.ahci_irq:
                wait_for(b"[AHCI] Interrupt-driven DMA enabled.")
                marker = b"[BLOCK] Backend: "
                wait_for(marker)
                name_start = output.index(marker) + len(marker)
                wait_for(b"\n", name_start)
                backend = output[name_start:output.index(b"\n", name_start)].strip().decode()
                expected = "ahci-irq" if args.ahci_no_ncq else "ahci-ncq"
                if backend != expected:
                    raise RuntimeError(f"Block backend is {backend!r}, expected {expected!r}")
                wait_for(b"[AHCI] IRQ completion observed.")

            if args.ahci_syscall_error_test:
                wait_for(b"[AHCI SYSCALL ERROR TEST] PASS")
                if b"[AHCI] Command failed or timed out; port quarantined." not in output:
                    raise RuntimeError("AHCI write error did not quarantine the port")
                if b"[AHCI] Command engine stopped; DMA frames retained." not in output:
                    raise RuntimeError("AHCI command engine did not stop after the error")
                finish_fault_test()
                print(f"AHCI syscall EIO quarantine passed ({args.cpus} CPU(s))")
                return

            if args.invalid_disk:
                wait_for(b"ERROR: Filesystem services unavailable; refusing unprivileged shell.")
                if b"Program not found: ns.elf" not in output or b"Router ready" in output:
                    raise RuntimeError("Invalid disk was not rejected during bootstrap")
                print(f"Invalid filesystem rejected ({args.cpus} CPU(s))")
                return
            # The shell of a driver-restart build ends drivers before its prompt, each
            # after it has settled.
            wait_for(b"exo> ", timeout=90 if args.driver_restart_test else 30)
            # A driver that cannot start its device says so and ends with an error, and the
            # boot goes on without it: a display nobody draws, say. No task ends that way
            # on the way to the prompt.
            if b"exited with non-zero status" in output:
                raise RuntimeError("a task ended with an error before the prompt")
            if args.block_async_test and b"[BLOCK ASYNC TEST] PASS" not in output:
                raise RuntimeError("Async block completion test did not pass")
            if args.ahci_staging_test and b"[AHCI STAGING TEST] PASS" not in output:
                raise RuntimeError("AHCI staging test did not pass")
            if args.worker_crash_test:
                wait_for(b"[FS CRASH TEST] PASS")
                if b"[fs_router.elf] ERROR: Filesystem worker unavailable." not in output:
                    raise RuntimeError("Router did not report the failed worker")
                print(f"Filesystem worker crash test passed ({args.cpus} CPU(s))")
                return
            if args.sync_ipc_test and not args.no_apic:
                # A PC names each CPU as it comes up; the RISC-V machine counts them.
                online = ([f"[SMP] CPU 0x{cpu:016X} online" for cpu in range(1, args.cpus)] if PC
                          else [f"[SMP] CPUs online: 0x{args.cpus:016X}"])
                for line in online:
                    if line.encode() not in output:
                        raise RuntimeError(f"the guest did not print {line!r}")
            if args.privacy_test:
                wait_for(b"[PRIVACY TEST] PASS", timeout=90)
            if b"[fs_router.elf] Router ready; filesystem ring attached." not in output:
                raise RuntimeError("Router did not start")
            no_display = b"[shell.elf] No display on this machine; console output only." in output
            if no_display != args.no_display:
                raise RuntimeError("Shell came up without a display" if no_display else
                                   "Shell did not report a machine without a display")
            if args.mailbox_test and b"[MAILBOX TEST] PASS" not in output:
                raise RuntimeError("Inter-core mailbox test did not pass")
            if args.block_test and (b"[BLOCK TEST] PASS" not in output or
                                    b"[BLOCK USER TEST] PASS" not in output):
                raise RuntimeError("Block adapter test did not pass")
            match = re.search(rb"Background Task (\d+) \(fs_router\.elf\)", output)
            if not match:
                raise RuntimeError("Router task ID missing")
            router_tid = match.group(1).decode()
            fs_match = re.search(rb"Background Task (\d+) \(fs_server\.elf\)", output)
            if not fs_match:
                raise RuntimeError("Filesystem task ID missing")
            if args.sharded and len(re.findall(rb"Background Task \d+ \(fs_server\.elf\)", output)) != 2:
                raise RuntimeError("Expected two filesystem workers")
            if args.boot_only:
                print(f"Filesystem router boot passed ({args.cpus} CPU(s))")
                return

            def type_on_serial(text):
                """Send text as a terminal does, which sends a carriage return for Enter."""
                assert process.stdin is not None  # a pipe was asked for
                process.stdin.write(text.replace("\n", "\r").encode())
                process.stdin.flush()

            def press(key):
                """Press one key by the emulator's name for it: on a serial port only Enter."""
                if HAS_KEYBOARD:
                    qmp("human-monitor-command", {"command-line": f"sendkey {key} 30"})
                else:
                    type_on_serial({"ret": "\n"}[key])

            def run_shell(text, expected, routed=True, may_fault=False):
                start = len(output)
                keys = {" ": "spc", ".": "dot", "\n": "ret", "-": "minus",
                        "_": "shift-minus"}
                if not HAS_KEYBOARD:
                    type_on_serial(text + "\n")
                for char in text + "\n" if HAS_KEYBOARD else "":
                    key = keys.get(char, char)
                    if args.icount is None:
                        qmp("human-monitor-command", {"command-line": f"sendkey {key} 30"})
                        time.sleep(0.04)
                        continue
                    # "sendkey" holds a key by a timer on the guest's clock, and under
                    # instruction counting that clock stands still while the guest idles:
                    # the next key then waits behind the first for seconds. Press and
                    # release events have no timer.
                    held = key.split("-")
                    for down, names in ((True, held), (False, held[::-1])):
                        qmp("input-send-event", {"events": [
                            {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": name}}}
                            for name in names]})
                    time.sleep(0.01)
                wait_for(b"exo> ", start)
                result = bytes(output[start:])
                if expected not in result:
                    raise RuntimeError(f"{text!r} did not produce {expected!r}")
                if routed and not args.normal_build and b"[fs_router.elf] Routed request." not in result:
                    raise RuntimeError(f"{text!r} did not traverse the ring")
                if b"KERNEL RING-0 EXCEPTION" in result or \
                        (b"FAULT CONTAINMENT" in result and not may_fault):
                    raise RuntimeError(f"{text!r} caused a fault")
                return result

            def run_program(name, marker, timeout=30, routed=True):
                """Start a guest program and wait for its result line.

                The shell prints its prompt again after a few yields, often before the
                program has finished, so the result is awaited separately from the prompt.
                Returns where the program's output starts."""
                start = len(output)
                run_shell(f"run {name}", b"Spawned Task", routed)
                wait_for(marker, start, timeout)
                return start

            def start_service(name, ready, routed=True):
                start = len(output)
                run_shell(f"bg {name}", b"Background Task", routed)
                wait_for(ready, start)

            def print_tagged(start, tag):
                """Print the guest's lines from `start` on that carry `tag`, from the tag on."""
                for line in bytes(output[start:]).splitlines():
                    if tag in line:
                        print(line[line.index(tag):].decode())

            if args.ahci_write_error:
                result = run_shell("write readme.txt damaged",
                                   b"ERROR: Failed to write file via fs_server.")
                if b"[AHCI] Command failed or timed out; port quarantined." not in result:
                    raise RuntimeError("AHCI write error did not quarantine the port")
                if b"[AHCI] Command engine stopped; DMA frames retained." not in result:
                    raise RuntimeError("AHCI command engine did not stop after the error")
                run_shell("write readme.txt retry",
                          b"ERROR: Failed to write file via fs_server.")
                finish_fault_test()
                print(f"AHCI write error quarantine passed ({args.cpus} CPU(s))")
                return

            if args.driver_restart_test:
                # Before anything is typed: in one of the two builds the machine has no
                # input driver by now, and in the other a driver may still be starting.
                import driver_restart_qemu
                import guest_screen
                summary = driver_restart_qemu.check(
                    mode=driver_restart_qemu.built_mode(),
                    console=lambda: bytes(output),
                    run_shell=lambda line, expected: run_shell(line, expected, routed=False),
                    wait_for=wait_for,
                    press=press,
                    screen=(lambda: guest_screen.rows(qmp, directory, PC)) if HAS_DISPLAY else None)
                print(f"Driver restart: {summary} ({args.cpus} CPU(s))")
                return

            caps = run_shell("caps", b"CAP_ID", routed=False)
            disk_owners = re.findall(rb"0x[0-9A-F]{16}\s+(\d+)\s+DISK", caps)
            if disk_owners:
                raise RuntimeError(f"Unprivileged shell can inspect a disk capability: {disk_owners!r}")
            run_shell("ls", b"ExoFS Files [via fs_server IPC]")
            if args.legacy_readonly:
                run_shell("cat readme.txt", b"Welcome to ExoFS!")
                run_shell("touch legacy.txt", b"ERROR: Filesystem is read-only.")
                run_shell("write readme.txt overwritten", b"ERROR: Filesystem is read-only.")
                run_shell("rm readme.txt", b"ERROR: Filesystem is read-only.")
                run_shell("cat readme.txt", b"Welcome to ExoFS!")
                run_shell("run hello.elf", b"Spawned Task")
                run_program("legacy_direct.elf", b"[LEGACY DIRECT TEST] PASS")
                run_shell(f"kill {router_tid}", b"ERROR: Failed to kill Task", routed=False)
                run_shell("ls", b"ExoFS Files [via fs_server IPC]")
                print(f"Legacy read-only filesystem test passed ({args.cpus} CPU(s))")
                return
            if args.persist_test == "write":
                run_shell("write persist.txt persisted", b"bytes to persist.txt")
                if args.sharded:
                    run_shell("write persist1.txt persisted too", b"bytes to persist1.txt")
            elif args.persist_test == "verify":
                run_shell("cat persist.txt", b"persisted")
                if args.sharded:
                    run_shell("cat persist1.txt", b"persisted too")
            if args.ipc_sender_test:
                run_program("ipc_sender.elf", b"[IPC SENDER TEST] PASS")
            if args.sync_ipc_test:
                start_service("sync_srv.elf", b"[SYNC SERVER] READY", routed=False)
                run_program("sync_cli.elf", b"[SYNC IPC TEST] PASS", routed=False)
            if args.user_fault_test:
                # fault.elf writes to an address only the kernel has mapped.
                start = len(output)
                run_shell("run fault.elf", b"Spawned Task", routed=False, may_fault=True)
                wait_for(b"Ring-3 hardware exception", start)
                report = bytes(output[start:])
                for expected in (b"[USER FAULT TEST] my name is fault.elf",
                                 b"[USER FAULT TEST] about to fault",
                                 b"[FAULT CONTAINMENT] Ring-3 Task", b"took exception",
                                 b" at pc=0x", b" address=0x0000000000001000"):
                    if expected not in report:
                        raise RuntimeError(f"the fault report lacks {expected!r}")
                if b"survived the fault" in output:
                    raise RuntimeError("the faulting program kept running")
                # The task is gone and everything else still works.
                run_shell("ls", b"ExoFS Files [via fs_server IPC]")
                run_shell("run hello.elf", b"Spawned Task")
                print(f"User fault contained and reported ({args.cpus} CPU(s))")
                return
            if args.server_attack_test:
                # server_attack.elf names the name server's own capabilities to it and sends
                # the router and the worker a request neither can answer. All three must
                # be there afterwards.
                start = len(output)
                run_shell("run server_attack.elf", b"Spawned Task", routed=False, may_fault=True)
                wait_for(b"[SERVER ATTACK]", start, 120)
                at = output.index(b"[SERVER ATTACK]", start)
                wait_for(b"\n", at)
                line = bytes(output[at:output.index(b"\n", at)]).decode().rstrip()
                print(line)
                if line != ("[SERVER ATTACK] name server answers after 0 of its own capabilities "
                            "named; router alive, worker alive after a request neither can answer"):
                    raise RuntimeError("a program's messages reached a server it could end")
                if b"FAULT CONTAINMENT" in output[start:]:
                    raise RuntimeError("a task faulted under the attack")
                # Everyone else is still served.
                run_shell("ls", b"ExoFS Files [via fs_server IPC]")
                run_shell("cat readme.txt", b"Welcome to ExoFS!")
                run_shell("run hello.elf", b"Spawned Task")
                print(f"Servers outlive a hostile client ({args.cpus} CPU(s))")
                return
            if args.exhaust_test:
                # exhaust.elf spawns, sends, gives away and makes until the kernel refuses,
                # says what it got, and keeps it, asleep.
                said = re.compile(r"\[EXHAUST\] spawned (\d+) tasks of (\d+) allowed; put (\d+) of 8 messages "
                                  r"in the shell's mailbox; gave away (\d+) of 5 capabilities; made (\d+) "
                                  r"capabilities with room for (\d+)")

                def attempt():
                    start = len(output)
                    run_shell("run exhaust.elf", b"Spawned Task", routed=False)
                    wait_for(b"[EXHAUST]", start, 120)
                    at = output.index(b"[EXHAUST]", start)
                    wait_for(b"\n", at)
                    line = bytes(output[at:output.index(b"\n", at)]).decode().rstrip()
                    print(line)
                    match = said.fullmatch(line)
                    task = re.search(rb"Spawned Task (\d+)", bytes(output[start:]))
                    if not match or not task:
                        raise RuntimeError("the program did not say what it got")
                    return int(task.group(1)), [int(number) for number in match.groups()]

                def end(task, copies):
                    """End the program: the kernel is to end each copy it spawned with it."""
                    start = len(output)
                    run_shell(f"kill {task}", b"Terminated Task", routed=False)
                    deadline = time.monotonic() + 30
                    while bytes(output[start:]).count(b"[SCHED] Killed Task") < copies + 1:
                        if time.monotonic() > deadline:
                            raise RuntimeError("the program's copies did not end with it")
                        wait_for(b"[SCHED] Killed Task", len(output), 30)

                task, got = attempt()
                spawned, allowed, delivered, given, made, room = got
                if not (1 <= allowed <= 4 and spawned == allowed):
                    raise RuntimeError("it spawned more or fewer tasks than it was allowed")
                if delivered != 1:
                    raise RuntimeError("it put more than one message in the shell's mailbox, or none")
                if given != 0:
                    raise RuntimeError("it made a capability another task's that had not asked for it")
                if not (0 < made == room <= 64):
                    raise RuntimeError("it made more or fewer capabilities than it had room for")
                # It holds all of that, and its message sits in the shell's mailbox: everyone
                # else is served as before.
                run_shell("ls", b"ExoFS Files [via fs_server IPC]")
                run_shell("cat readme.txt", b"Welcome to ExoFS!")
                run_program("hello.elf", b"Hello")
                end(task, spawned)
                # Everything came back: a second run gets exactly what the first got.
                task, again = attempt()
                if again != got:
                    raise RuntimeError("what the first run held did not all come back")
                end(task, spawned)
                run_shell("ls", b"ExoFS Files [via fs_server IPC]")
                print(f"A program that takes all it can leaves the rest alone ({args.cpus} CPU(s))")
                return
            if args.fpu_test:
                start = run_program("fpu.elf", b"[FPU TEST] PASS", timeout=120)
                print_tagged(start, b"[FPU TEST]")
                return
            if args.segment_test:
                start = run_program("segment.elf", b"[SEGMENT TEST] PASS")
                print_tagged(start, b"[SEGMENT TEST]")
                if b"[SEGMENT TEST] printed with the direction flag set\n" not in output[start:].replace(b"\r", b""):
                    raise RuntimeError("what the program had printed did not arrive as it was")
                for _ in range(args.cpus + 1):
                    run_shell("ls", b"ExoFS Files [via fs_server IPC]")
                return
            if args.state_test:
                start = run_program(args.state_test, b"[STATE TEST] PASS")
                print_tagged(start, b"[STATE TEST]")
                # One line for each way the program has of making a call.
                printed = b"[STATE TEST] printed with the CPU's state set against the kernel\n"
                if output[start:].replace(b"\r", b"").count(printed) != (4 if ARCH == "arm_32" else 1):
                    raise RuntimeError("what the program had printed did not arrive as it was")
                for _ in range(args.cpus + 1):
                    run_shell("ls", b"ExoFS Files [via fs_server IPC]")
                return
            if args.large_test:
                for _ in range(2):
                    start = run_program("large.elf", b" a file of 200001 bytes", timeout=180)
                    print_tagged(start, b"[LARGE TEST]")
                return
            if args.time_test:
                # time.elf runs three copies of itself on turns it lends them, 3:2:1, and
                # leaves a fourth that nobody lends anything.
                start = run_program("time.elf", b"[TIME TEST] PASS", timeout=120)
                counts = re.search(rb"\[TIME TEST\] counts (\d+):(\d+):(\d+)", bytes(output[start:]))
                # The kernel names the task that can run and holds no time slice, once the
                # machine has gone quiet.
                wait_for(b"can run but holds no time slice", start)
                stranded = re.search(rb"\[SCHED\] Task 0x([0-9A-Fa-f]+) \(time-stranded\) can run but "
                                     rb"holds no time slice", bytes(output[start:]))
                if not counts or not stranded:
                    raise RuntimeError("the time test's counts or the stranded task's report are missing")
                # Within a quarter: a turn lent just after a tick is a whole tick long, and on
                # several CPUs one now and then is cut short. Where the emulator runs all CPUs
                # in turn on one thread, a CPU counts only while it has that thread, not for
                # as long as its task's turn lasts, and the counts say nothing of the turns.
                first, second, third = (int(group) for group in counts.groups())
                judged = args.cpus == 1 or not ONE_HOST_THREAD
                if judged and not (2.2 <= first / third < 3.9 and 1.5 <= second / third < 2.6):
                    raise RuntimeError(f"the shares are not 3:2:1: {first}:{second}:{third}")
                task = int(stranded.group(1), 16)
                # The shell lists itself with the one slice it was given (at its prompt it is
                # an ordinary user and is shown no other task; time.elf's workers read their
                # own entries, with no slice).
                listing = run_shell("ps", b"shell.elf", routed=False)
                if not re.search(rb"RUNNABLE\s+1\s+shell\.elf", listing):
                    raise RuntimeError("ps does not show the time slice the shell holds")
                # time.elf is asleep and the stranded task is its child: the program is ended
                # and the kernel is to end the task it spawned with it.
                program = re.search(rb"Spawned Task (\d+)", bytes(output[start:]))
                if not program:
                    raise RuntimeError("the shell did not say which task time.elf is")
                ended = len(output)
                run_shell(f"kill {int(program.group(1))}", b"Terminated Task", routed=False)
                wait_for(b"[SCHED] Killed Task 0x%016X" % task, ended)
                run_shell("run hello.elf", b"Spawned Task")
                shares = ":".join(group.decode() for group in counts.groups())
                print(f"Time slices: lent turns counted {shares} for 3:2:1"
                      f"{'' if judged else ', NOT JUDGED: one host thread runs all CPUs'} ({args.cpus} CPU(s))")
                return
            if args.console_log_test:
                import console_log_qemu
                # The shell read the log out while it was root, before its prompt: that
                # must be the console's own text up to there. At the prompt it is refused.
                printed = console_log_qemu.check_boot_readout(bytes(output))
                console_log_qemu.check_refusal(run_shell("log", console_log_qemu.REFUSED, routed=False))
                print(f"Console log: root read back the {printed} characters the console had been "
                      f"given, byte for byte; the shell at its prompt was refused ({args.cpus} CPU(s))")
                return
            if args.console_switch_test:
                import console_switch_qemu
                import guest_screen
                summary = console_switch_qemu.check(
                    console=lambda: bytes(output),
                    run_shell=lambda line, expected: run_shell(line, expected, routed=False),
                    run_program=lambda name, marker: run_program(name, marker, routed=False),
                    wait_for=wait_for,
                    press=press,
                    screen=lambda: guest_screen.rows(qmp, directory, PC),
                    picture=lambda: guest_screen.rows_and_inks(qmp, directory, PC))
                print(f"Console switch: {summary} ({args.cpus} CPU(s))")
                return
            if args.console_no_account_test:
                import console_switch_qemu
                import guest_screen
                summary = console_switch_qemu.check_no_account(
                    console=lambda: bytes(output),
                    run_shell=lambda line, expected: run_shell(line, expected, routed=False),
                    press=press,
                    screen=lambda: guest_screen.rows(qmp, directory, PC))
                print(f"Console switch: {summary} ({args.cpus} CPU(s))")
                return
            if args.trace_test:
                import trace_report
                # What the boot left in the recorder is read out and thrown away. Then a
                # task that never yields, so that there are ticks and turns to see, and the
                # program whose trail the read-out must hold; it runs last, because the
                # ring keeps the newest events.
                def read_out():
                    began = time.monotonic()
                    readout = trace_report.last_readout(run_shell("trace", b"[trace] end ", routed=False))
                    trace_report.check(readout)
                    return readout, time.monotonic() - began

                _, seconds = read_out()
                # A client and a server that exchange synchronous messages.
                start_service("sync_srv.elf", b"[SYNC SERVER] READY", routed=False)
                run_program("sync_cli.elf", b"[SYNC IPC TEST] PASS", routed=False)
                messages, _ = read_out()
                sent, answered = trace_report.check_messages(messages)
                run_shell("bg spinner.elf", b"Background Task", routed=False)
                run_program("trace.elf", b"[TRACE APP] done", routed=False)
                readout, busy_seconds = read_out()
                task = trace_report.check_trail(readout)
                if args.cpus > 1:
                    trace_report.check_cpus(readout)
                print(trace_report.report(readout))
                print(f"Flight recorder: three possible histories; {sent} synchronous messages and "
                      f"{answered} replies that pair up; task {task}'s trail, event for event; a read-out "
                      f"takes {seconds:.1f} s at an idle prompt and {busy_seconds:.1f} s beside a busy task "
                      f"({args.cpus} CPU(s))")
                return
            if args.notification_test:
                start_service("notify_srv.elf", b"[NOTIFY SERVER] READY")
                run_program("notify_cli.elf", b"[NOTIFICATION TEST] PASS")
            if args.shard_probe:
                run_program("probe.elf", b"[SHARD DIRECT TEST] PASS")
            if args.pool_test:
                start = run_program("pool.elf", b"[FS POOL TEST] PASS")
                if args.fs_async_test and b"[FS ASYNC TEST] 28 pending" not in output[start:]:
                    raise RuntimeError("Filesystem worker did not pipeline 28 requests")
            if args.bench:
                run_shell("bg bench_probe.elf", b"Background Task", routed=False)
                start = run_program("bench.elf", b"[BENCH] DONE", timeout=300)
                print_tagged(start, b"[BENCH]")
                return
            if args.ipc_bench:
                # The same program twice: the first copy serves, the second measures.
                start_service("ipc_bench.elf", b"[IPC BENCH] server ready", routed=False)
                start = run_program("ipc_bench.elf", b"[IPC BENCH] DONE", timeout=120,
                                    routed=False)
                print_tagged(start, b"[IPC BENCH]")
                return
            run_shell("touch route.txt", b"Created route.txt")
            if args.sharded:
                run_shell("write other.txt second shard", b"bytes to other.txt")
                listing = run_shell("ls", b"route.txt")
                if b"other.txt" not in listing:
                    raise RuntimeError("Merged listing is missing the second shard")
                run_shell("cat other.txt", b"second shard")
            run_shell("write route.txt routed test", b"bytes to route.txt")
            run_shell("cat route.txt", b"routed test")
            run_shell("run hello.elf", b"Spawned Task")
            run_shell("rm route.txt", b"Removed route.txt")
            if args.sharded:
                run_shell("rm other.txt", b"Removed other.txt")
            run_shell("cat route.txt", b"File not found or unreadable: route.txt")
            run_shell(f"kill {router_tid}", b"ERROR: Failed to kill Task", routed=False)
            run_shell("ls", b"ExoFS Files [via fs_server IPC]")
            for error in (b"FAULT CONTAINMENT", b"KERNEL RING-0 EXCEPTION",
                          b"[fs_router.elf] ERROR:", b"[fs_server.elf] ERROR:"):
                if error in output:
                    raise RuntimeError(f"Unexpected failure in serial output: {error!r}")
            run_shell("bg fs_router.elf",
                      b"ERROR: Filesystem router is already running.",
                      routed=False)
            run_shell("ls", b"ExoFS Files [via fs_server IPC]")
            for error in (b"FAULT CONTAINMENT", b"KERNEL RING-0 EXCEPTION",
                          b"[fs_server.elf] ERROR:"):
                if error in output:
                    raise RuntimeError(f"Unexpected failure in serial output: {error!r}")
            print(f"Filesystem router QEMU test passed ({args.cpus} CPU(s))")
        except Exception:
            print(output.decode(errors="replace"))
            if args.debug_log and "qmp" in locals():
                try:
                    qmp("stop")
                    for cpu in range(args.cpus):
                        print(f"CPU {cpu}:\n" + qmp("human-monitor-command",
                                                    {"command-line": "info registers",
                                                     "cpu-index": cpu}))
                except (OSError, RuntimeError):
                    pass
            raise
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    main()
