#!/usr/bin/env python3
"""Check that an idle guest sleeps: no task may poll once the shell prompt is up.

Boots build/os.img, waits for the prompt, lets boot-time work finish, then measures the
host CPU time of each QEMU vCPU thread over an idle window. A halted guest CPU costs the
host almost nothing; a task polling in a sys_yield() loop keeps its vCPU thread near 100%.
"""
import argparse
import os
import selectors
import subprocess
import time
from qemu_board import IMAGE, ONE_HOST_THREAD, PC, QEMU, boot_options, cpu_options

SETTLE_SECONDS = 2.0


def vcpu_usage(pid):
    """{thread name: (CPU seconds used, times scheduled)} for QEMU's vCPU threads.

    A vCPU thread sleeps while its guest CPU is halted, so the number of times the host
    scheduled it counts the guest CPU's wake-ups."""
    usage = {}
    for tid in os.listdir(f"/proc/{pid}/task"):
        task = f"/proc/{pid}/task/{tid}"
        with open(f"{task}/comm", encoding="ascii") as comm:
            name = comm.read().strip()
        if not name.startswith(("CPU ", "ALL CPUs")):  # the second: one thread for all of them
            continue
        with open(f"{task}/schedstat", encoding="ascii") as schedstat:
            run_ns, _, timeslices = schedstat.read().split()
        usage[name] = (int(run_ns) / 1e9, int(timeslices))
    return usage


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cpus", type=int, default=4)
    parser.add_argument("--kvm", action="store_true")
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--seconds", type=float, default=5.0, help="idle window to measure")
    parser.add_argument("--max-percent", type=float, default=5.0,
                        help="most host CPU one guest CPU may use while idle")
    parser.add_argument("--max-wakeups", type=float,
                        help="most wake-ups a second one guest CPU may have while idle "
                             "(the timer is paused when nothing needs it)")
    parser.add_argument("--image", default=IMAGE)
    args = parser.parse_args()

    command = [QEMU, "-smp", str(args.cpus), "-display", "none",
               "-serial", "stdio", "-monitor", "none", "-no-reboot"]
    if not PC:
        if args.ahci:
            parser.error("--ahci is for the PC")
        command += boot_options(args.image)
    elif args.ahci:
        command += ["-drive", f"id=boot,if=none,format=raw,file={args.image},snapshot=on",
                    "-device", "ich9-ahci,id=ahci",
                    "-device", "ide-hd,drive=boot,bus=ahci.0,bootindex=1"]
    else:
        command += ["-drive", f"format=raw,file={args.image},snapshot=on"]
    command += cpu_options(args.kvm)

    output = bytearray()
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        selector = selectors.DefaultSelector()
        selector.register(process.stdout, selectors.EVENT_READ)
        deadline = time.monotonic() + 60
        while b"exo> " not in output:
            if time.monotonic() > deadline or process.poll() is not None:
                raise RuntimeError("guest did not reach the shell prompt")
            if selector.select(0.2):
                output.extend(os.read(process.stdout.fileno(), 4096))
        time.sleep(SETTLE_SECONDS)

        before, start = vcpu_usage(process.pid), time.monotonic()
        time.sleep(args.seconds)
        after, elapsed = vcpu_usage(process.pid), time.monotonic() - start
        threads = 1 if ONE_HOST_THREAD else args.cpus
        if len(after) != threads or set(after) != set(before):
            raise RuntimeError(f"expected {threads} vCPU threads, found {sorted(after)}")
        percent = {name: 100 * (after[name][0] - before[name][0]) / elapsed for name in after}
        wakeups = {name: (after[name][1] - before[name][1]) / elapsed for name in after}
        for name in sorted(percent):
            print(f"{name}: {percent[name]:.2f}% of one host CPU, {wakeups[name]:.0f} wake-ups/s")
        busy = {name: value for name, value in percent.items() if value > args.max_percent}
        if busy:
            raise RuntimeError(f"guest CPUs busy while idle (limit {args.max_percent}%): " +
                               ", ".join(f"{name} {value:.1f}%" for name, value in sorted(busy.items())))
        restless = {name: value for name, value in wakeups.items()
                    if args.max_wakeups is not None and value > args.max_wakeups}
        if restless:
            raise RuntimeError(f"idle guest CPUs keep waking (limit {args.max_wakeups}/s): " +
                               ", ".join(f"{name} {value:.0f}/s" for name, value in sorted(restless.items())))
        print(f"Idle guest sleeps ({args.cpus} CPU(s), {elapsed:.1f}s window)")
    except Exception:
        print(output.decode(errors="replace"))
        raise
    finally:
        process.kill()
        process.wait(timeout=10)


if __name__ == "__main__":
    main()
