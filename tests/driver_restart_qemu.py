#!/usr/bin/env python3
"""A driver that ends is started again by the first task (adapters/user/drivers/init_task.c),
in a guest.

A build with -DEXO_DRIVER_RESTART_TEST has the shell, while it is still root, end the
machine's drivers as a fault in one would, each after it has run for a while, and wait
for another task of the same name. With the value 1 it ends as many as the first task
keeps time for: the input driver, the display's driver where the display has one, and the
input driver again. The test requires each to have come back, the first task to have
said so three times and to have left none, and then the machine to work: Enter pressed
until the shell answers (a key pressed while a driver is being started is lost, and the
shell says a driver is back as soon as its task is there), then a command typed on the
keyboard, which only a new input driver with the console's doorbell can deliver,
and its output on the display, which on a machine whose display a driver draws only the
new driver can have drawn.

With the value 2 the shell ends the input driver once more than there is time kept for.
The test requires three restarts, then the first task's word that no time slice is left
and the driver staying away, and the shell's prompt all the same.

Build first, and build normally again afterwards:

    make EXTRA_CFLAGS=-DEXO_DRIVER_RESTART_TEST=1 && python3 tests/driver_restart_qemu.py --cpus 4 --kvm && make
    make ARCH=riscv_64 EXTRA_CFLAGS=-DEXO_DRIVER_RESTART_TEST=2 && ARCH=riscv_64 python3 tests/driver_restart_qemu.py --cpus 4
"""
import subprocess
import sys
import time

from qemu_board import BUILD

FLAG = "-DEXO_DRIVER_RESTART_TEST="
STARTED_AGAIN = b"[init] Started again after it ended: "
LEFT = b"[init] Ended"   # how each of the first task's lines about a driver it leaves begins
NO_TIME = b"[init] Ended, and no time slice is left to start it again: "
CAME_BACK = b"[DRIVER RESTART TEST] ended and came back: "
PASS = {1: b"[DRIVER RESTART TEST] PASS: every driver that was ended came back",
        2: b"[DRIVER RESTART TEST] PASS: came back as often as there was time kept for, then stayed away: "}
RESTARTS = 3             # EXO_DRIVER_RESTARTS: the time slices the first task keeps


def built_mode():
    """Which of the two test builds is in the build directory: 1 or 2. Stops if neither:
    on a normal build the shell ends no driver and the test would say nothing of why."""
    try:
        with open(f"{BUILD}/.cflags") as handle:
            flags = handle.read().split()
    except FileNotFoundError:
        flags = []
    # The build records its flags for the kernel and for the programs: the flag is there twice.
    modes = sorted({flag[len(FLAG):] for flag in flags if flag.startswith(FLAG)})
    if modes not in (["1"], ["2"]):
        sys.exit(f"{BUILD} is not built with {FLAG}1 or {FLAG}2: build it first (see this file's header)")
    return int(modes[0])


def check(mode, console, run_shell, wait_for, press, screen):
    """Run the test on a guest at its shell prompt, before anything has been typed.
    `console()` is every byte the serial port has carried, `run_shell(line, expected)`
    types a line and waits for the prompt, `wait_for(text, start, timeout)` waits for
    console text and fails without it, `press(key)` presses one key by the emulator's
    name for it, and `screen()` is the display's rows (None on a machine without a
    display). Returns a summary."""
    carried = console()
    if b"[DRIVER RESTART TEST] FAIL" in carried:
        line = carried[carried.index(b"[DRIVER RESTART TEST] FAIL"):].split(b"\n")[0]
        raise RuntimeError(f"the shell's part of the test failed: {line.decode(errors='replace').strip()}")
    if PASS[mode] not in carried:
        raise RuntimeError("the shell did not end the drivers and say what came of it")
    came_back = [line.split(b"\n")[0].strip().decode() for line in carried.split(CAME_BACK)[1:]]
    if len(came_back) != RESTARTS:
        raise RuntimeError(f"{len(came_back)} drivers came back; {RESTARTS} were expected")
    # The shell says a driver is back as soon as its task is there; the first task says
    # so once it has handed the driver everything, which may be after the prompt.
    # (`console()` is what has been read so far, and only `wait_for()` reads.)
    after = 0
    for restart in range(1, RESTARTS + 1):
        try:
            wait_for(STARTED_AGAIN, after, 15)
        except RuntimeError:
            raise RuntimeError(f"the first task said {restart - 1} times that it had started a driver "
                               f"again; {RESTARTS} were expected") from None
        after = console().index(STARTED_AGAIN, after) + len(STARTED_AGAIN)
    carried = console()
    if mode == 2:
        if carried.count(NO_TIME) != 1 or carried.count(LEFT) != 1:
            raise RuntimeError("the first task did not say, once, that it had no time slice left for the driver")
        return (f"the input driver ({came_back[0]}) came back {RESTARTS} times and then stayed away, "
                "with the first task's word that no time slice was left")
    if LEFT in carried:
        raise RuntimeError("the first task left a driver it had time to start again")
    # A key pressed while a driver is being started is lost, and the last driver may
    # still be starting its device: the first task says a driver is started once it has
    # handed it everything, and a virtio keyboard throws away what is typed until its
    # driver has started it, some milliseconds later (on RISC-V at 4 CPUs the first Enter
    # was lost in 2 runs of 6 pressed at once and in none of 24 pressed 20 ms or more
    # later). So Enter is pressed until the shell answers with a new prompt. Nothing
    # else is typed before that, so nothing else can be lost.
    deadline = time.monotonic() + 15
    for attempt in range(1, 16):
        printed = len(console())
        press("ret")
        try:
            wait_for(b"exo> ", printed, 1)
            break
        except RuntimeError:
            if time.monotonic() > deadline:
                raise RuntimeError("no key reached the shell after its input driver was started again") from None
    else:
        raise RuntimeError("no key reached the shell after its input driver was started again")
    # An Enter that seemed lost may arrive late, with a prompt of its own: read until the
    # guest has printed nothing for a second, or that prompt would be taken for the next
    # command's. (Only `wait_for()` reads what the guest prints; a sleep reads nothing.)
    while True:
        seen = len(console())
        try:
            wait_for(b"\0nothing the guest prints\0", seen, 1)
        except RuntimeError:
            pass
        if len(console()) == seen:
            break
    # The machine works: what is typed arrives, and what is printed is shown.
    run_shell("help", b"Commands: help")
    deadline = time.monotonic() + 15
    while screen:
        rows = screen()
        if any("Commands: help" in row for row in rows):
            break
        if time.monotonic() > deadline:
            raise RuntimeError("the display does not show what the shell printed after its driver "
                               "was started again:\n" + "\n".join(rows))
        time.sleep(0.1)
    run_shell("ls", b"ExoFS Files")
    if console().count(STARTED_AGAIN) != RESTARTS or LEFT in console():
        raise RuntimeError("the first task started or left a driver that the shell had not ended")
    return (f"{', '.join(came_back)} ended and came back; the shell answered Enter pressed after that "
            f"({'the first time' if attempt == 1 else f'pressed {attempt} times'}), a command typed on "
            f"the keyboard ran{' and the display showed what it printed' if screen else ''}")


def main():
    built_mode()
    subprocess.run(["python3", "tests/fs_router_qemu.py", "--normal-build", "--driver-restart-test",
                    *sys.argv[1:]], check=True)


if __name__ == "__main__":
    main()
