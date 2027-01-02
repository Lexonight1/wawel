"""One boot of a system under the emulator, watched and typed at through its serial port: what
the boot suites of the ARM machines and of the MIPS board share. What differs, the emulator's
command line, each says for itself.
"""
import os
import selectors
import subprocess
import time

# Console text that means something went wrong, whatever else was printed.
ALARMS = (b"FAULT CONTAINMENT", b"KERNEL RING-0 EXCEPTION", b"not written yet",
          b"SECURITY PANIC", b"[BOOT] FATAL")


class SerialGuest:
    """One boot: what it has printed so far, and its serial port's input."""

    def __init__(self, command, alarms=ALARMS):
        """`command` starts the emulator, with the guest's serial port on its standard
        input and output."""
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
