"""Read the flight recorder's read-out, as the shell's `trace` command prints it: check
that it is a possible history, and say who ran on which CPU and for how long.

A kernel built with -DEXO_TRACE keeps its last 4,096 events (core/trace/trace.h): every
syscall's entry and its return, every change of the task a CPU runs, every tick, a
device's interrupt for a driver task, the messages between tasks, and stamps tasks make
themselves. `trace` at the shell prints them, one a line, six hexadecimal numbers each:
time, CPU, type, task and two values. tests/trace_qemu.py runs it in a guest; this
module is what reads the lines, and it can be run on a saved console too:

    python3 tests/trace_report.py serial.log          # the last read-out in the file
"""
import re
import sys
from collections import defaultdict
from dataclasses import dataclass

# A line of the read-out is written with one call, so it is whole; but it may follow, on
# the same line of the console, the start of a line some other task writes in pieces.
LINE = re.compile(rb"\[trace\] ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+)\s*$")
END = re.compile(rb"\[trace\] end ([0-9a-f]+)\s*$")


def names_in(path, pattern):
    with open(path, encoding="utf-8") as source:
        found = re.findall(pattern, source.read(), re.MULTILINE)
    if not found:
        sys.exit(f"{path}: nothing there matches {pattern!r}; this reader no longer fits the kernel's header")
    return found


# The kernel's own names, read from its headers: the event types in their order, and the
# syscalls by number.
TYPES = names_in("core/trace/trace.h", r"^\s+EXO_TRACE_([A-Z_]+),")
SYSCALLS = {int(number): name for name, number in names_in("ports/inbound/syscall.h", r"\bSYS_([A-Z0-9_]+)\s*=\s*(\d+)")}
NUMBER = {name: number for number, name in SYSCALLS.items()}
TICK_HZ = int(names_in("ports/inbound/syscall.h", r"#define\s+EXO_TICK_HZ\s+(\d+)")[0])


@dataclass(frozen=True)
class Event:
    time: int
    cpu: int
    kind: str
    task: int
    arg0: int
    arg1: int

    def __str__(self):
        what = SYSCALLS.get(self.arg0, self.arg0) if self.kind.startswith("SYSCALL") else f"{self.arg0:#x}"
        return f"{self.kind} cpu {self.cpu} task {self.task} {what} {self.arg1:#x}"


@dataclass(frozen=True)
class Readout:
    rate: int      # ticks of the counter in a microsecond
    lost: int      # events overwritten before this read-out
    taken: int     # the header's time: when the recording stopped
    events: list   # without the header


def last_readout(console):
    """The last complete read-out in a console's text."""
    lines = console.split(b"[trace] begin")[-1].splitlines()
    events, total = [], None
    for line in lines:
        if match := LINE.search(line.strip()):
            time, cpu, kind, task, arg0, arg1 = (int(field, 16) for field in match.groups())
            if kind >= len(TYPES):
                raise ValueError(f"an event of a type the kernel's header does not name: {kind}")
            events.append(Event(time, cpu, TYPES[kind], task, arg0, arg1))
        elif match := END.search(line.strip()):
            total = int(match.group(1), 16)
            break
    if total is None:
        raise ValueError("the console holds no complete read-out")
    if total != len(events):
        raise ValueError(f"the shell says it printed {total} events and {len(events)} are on the console")
    if not events or events[0].kind != "HEADER":
        raise ValueError("a read-out does not begin with its header")
    header = events[0]
    if header.arg0 == 0:
        raise ValueError("the header gives no rate for the counter")
    return Readout(header.arg0, header.arg1, header.time, events[1:])


# Events that are recorded in a call of the task they name, and so on the CPU that runs
# it. A message's delivery is not one: it may be recorded in the receiver's call.
OF_A_TASK = ("SYSCALL_ENTER", "SYSCALL_EXIT", "USER", "SYNC_REPLY")


def check(readout):
    """Raise ValueError unless the events are a history that can have happened. What is
    checked holds for any read-out, whatever ran; a read-out that lost its beginning is
    checked from the first event it has."""
    events = readout.events
    if any(event.kind == "HEADER" for event in events):
        raise ValueError("a second header inside one read-out")
    # One ring, written under the kernel lock, and every CPU's counter counts the same
    # time: the order of the ring is the order of the times.
    for before, after in zip(events, events[1:]):
        if after.time < before.time:
            raise ValueError(f"time runs backwards between [{before}] and [{after}]")
    if events and readout.taken < events[-1].time:
        raise ValueError("an event is later than the read-out that took it")

    running = {}        # CPU -> the task its last switch put there
    entered = {}        # task -> the syscall it is in
    for event in events:
        if event.kind == "SWITCH":
            if event.cpu in running and event.arg0 not in (running[event.cpu], 0):
                raise ValueError(f"[{event}]: the CPU was running task {running[event.cpu]}")
            if event.task and event.task in (task for cpu, task in running.items() if cpu != event.cpu):
                raise ValueError(f"[{event}]: the task is running on another CPU")
            running[event.cpu] = event.task
        elif event.kind in OF_A_TASK:
            if event.cpu in running and running[event.cpu] != event.task:
                raise ValueError(f"[{event}]: that CPU was running task {running[event.cpu]}")
            if event.kind == "SYSCALL_ENTER":
                entered[event.task] = event.arg0
            elif event.kind == "SYSCALL_EXIT":
                if event.task in entered and entered[event.task] != event.arg0:
                    raise ValueError(f"[{event}]: the task had entered {SYSCALLS.get(entered[event.task])}")
                entered.pop(event.task, None)
            elif event.kind == "USER" and entered.get(event.task, NUMBER["TRACE"]) != NUMBER["TRACE"]:
                raise ValueError(f"[{event}]: a stamp outside the syscall that makes it")


TRAIL = 0x7ACE  # the tag of tests/trace_app.c's stamps


def check_trail(readout):
    """Raise ValueError unless the read-out holds what tests/trace_app.c did, as it did
    it: three stamps; five calls between the first two that returned its own task ID; a
    yield after the second, which has no return; a read of the recorder that is refused;
    and an exit, which has no return either. Returns the program's task."""
    stamps = [event for event in readout.events if event.kind == "USER" and event.arg0 == TRAIL]
    if [event.arg1 for event in stamps] != [1, 2, 3] or len({event.task for event in stamps}) != 1:
        raise ValueError(f"the program's stamps are {[str(event) for event in stamps]}")
    task = stamps[0].task
    own = [event for event in readout.events if event.task == task and event.kind.startswith(("SYSCALL", "USER"))]
    told = [(event.kind, SYSCALLS.get(event.arg0, event.arg0) if event.kind != "USER" else event.arg1,
             event.arg1 if event.kind == "SYSCALL_EXIT" else None) for event in own]

    def stamp(value):
        return [("SYSCALL_ENTER", "TRACE", None), ("USER", value, None), ("SYSCALL_EXIT", "TRACE", 0)]

    expected = (stamp(1) + [("SYSCALL_ENTER", "GETPID", None), ("SYSCALL_EXIT", "GETPID", task)] * 5 + stamp(2)
                + [("SYSCALL_ENTER", "YIELD", None)] + stamp(3)
                # It asked for the read-out without the right to inspect tasks: refused.
                + [("SYSCALL_ENTER", "TRACE_READ", None), ("SYSCALL_EXIT", "TRACE_READ", 2**64 - 1)])
    if told[:len(expected)] != expected:
        differs = next(i for i, (have, want) in enumerate(zip(told + [None] * len(expected), expected)) if have != want)
        raise ValueError(f"the program's event {differs} is {told[differs] if differs < len(told) else None}, "
                         f"expected {expected[differs]}")
    if told[-1][:2] != ("SYSCALL_ENTER", "EXIT"):
        raise ValueError(f"the program's last event is {told[-1]}, not its exit")
    # A task that never yields ran beside it, so the tick never paused: about one for
    # every 1/EXO_TICK_HZ second of the read-out, and all on the boot CPU, whose tick it
    # is on every machine.
    ticks = [event for event in readout.events if event.kind == "TICK"]
    if {event.cpu for event in ticks} - {0}:
        raise ValueError("a tick was taken on a CPU that is not the boot CPU")
    seconds = microseconds(readout, readout.taken - readout.events[0].time) / 1e6
    if not 0.5 * TICK_HZ * seconds <= len(ticks) <= 1.5 * TICK_HZ * seconds + 1:
        raise ValueError(f"{len(ticks)} ticks in {seconds:.2f} s at {TICK_HZ} a second")
    # The keys that asked for the read-out were a device's interrupts for its driver, and
    # the shell handed the program it started its capabilities through its mailbox.
    for kind, what in (("IRQ", "no interrupt for a driver"), ("MAILBOX_SEND", "no capability put in a mailbox")):
        if not any(event.kind == kind for event in readout.events):
            raise ValueError(f"{what} in a read-out that had to have one")
    return task


def check_cpus(readout):
    """On a machine with several CPUs, beside a task that never yields, more than one of them
    ran tasks: the others are asked to by the CPU that has something for them, and one that
    is never asked, or does not listen, idles for good while everything still works."""
    busy = {event.cpu for event in readout.events if event.task}
    if len(busy) < 2:
        raise ValueError(f"only CPU {sorted(busy)} ran tasks")


def check_messages(readout):
    """Raise ValueError unless the read-out's synchronous messages pair up: a reply
    answers a message that was delivered and that its sender still waits on, and a sender
    waits on one message at a time. A wait can also end with an error (the receiver gave
    the message up, or is gone). Returns how many messages were delivered and how many
    answered. A read-out that lost its beginning may begin with replies to messages it no
    longer holds."""
    waiting = {}   # sender -> the receiver that holds its message
    sent = answered = 0
    for event in readout.events:
        if event.kind == "SYNC_SEND":
            if event.task in waiting:
                raise ValueError(f"[{event}]: the sender was still waiting for task {waiting[event.task]}")
            waiting[event.task] = event.arg0
            sent += 1
        elif event.kind == "SYNC_REPLY":
            if waiting.get(event.arg0) == event.task:
                del waiting[event.arg0]
            elif not readout.lost:
                raise ValueError(f"[{event}]: a reply to a message that task was not holding")
            answered += 1
        elif event.kind == "SYNC_ERROR":
            waiting.pop(event.task, None)
    if not sent or not answered:
        raise ValueError(f"{sent} synchronous messages and {answered} replies in a read-out of a program "
                         "that exchanges them")
    return sent, answered


def microseconds(readout, ticks):
    return ticks / readout.rate




def time_on_cpus(readout):
    """{cpu: {task: ticks of the counter}}, task 0 for idle, from the switches. Whom a
    CPU was running when the read-out begins is told by the first thing it says of
    itself: the task its first switch names as the one before, or the task of an event
    that is a task's own. A CPU that says nothing in the read-out is left out."""
    spent = defaultdict(lambda: defaultdict(int))
    since = {}
    start = readout.events[0].time if readout.events else readout.taken
    for event in readout.events:
        if event.cpu not in since and event.kind in OF_A_TASK:
            since[event.cpu] = (event.task, start)
        if event.kind != "SWITCH":
            continue
        task, began = since.get(event.cpu, (event.arg0, start))
        spent[event.cpu][task] += event.time - began
        since[event.cpu] = (event.task, event.time)
    for cpu, (task, began) in since.items():
        spent[cpu][task] += readout.taken - began
    return spent


def report(readout):
    """The read-out as a person wants it: who ran where and for how long, and what each
    task asked of the kernel."""
    events = readout.events
    if not events:
        return "an empty read-out"
    span = readout.taken - events[0].time
    lines = [f"{len(events)} events over {microseconds(readout, span) / 1000:.1f} ms"
             + (f"; {readout.lost} older ones were overwritten" if readout.lost else "")]
    for cpu, tasks in sorted(time_on_cpus(readout).items()):
        total = sum(tasks.values()) or 1
        shares = ", ".join(f"{'idle' if task == 0 else f'task {task}'} {microseconds(readout, ticks) / 1000:.1f} ms "
                           f"({100 * ticks / total:.0f}%)"
                           for task, ticks in sorted(tasks.items(), key=lambda item: -item[1]))
        lines.append(f"CPU {cpu}: {shares}")
    calls = defaultdict(lambda: defaultdict(int))
    for event in events:
        if event.kind == "SYSCALL_ENTER":
            calls[event.task][SYSCALLS.get(event.arg0, str(event.arg0))] += 1
    for task, counts in sorted(calls.items()):
        most = ", ".join(f"{name} {count}" for name, count in sorted(counts.items(), key=lambda item: -item[1])[:5])
        lines.append(f"task {task}: {sum(counts.values())} syscalls ({most})")
    kinds = defaultdict(int)
    for event in events:
        kinds[event.kind] += 1
    lines.append("events: " + ", ".join(f"{kind} {count}" for kind, count in sorted(kinds.items())))
    return "\n".join(lines)


def main():
    with open(sys.argv[1], "rb") as console:
        readout = last_readout(console.read())
    check(readout)
    print(report(readout))


if __name__ == "__main__":
    main()
