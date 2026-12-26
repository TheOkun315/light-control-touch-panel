"""A bench for real panels on USB: tap them and listen to them, from this Mac.

    ~/.platformio/penv/bin/python panel/tests/bench.py <device> <step>...

Steps: tap:<x>:<y>, wait:<seconds>, say:<line for the panel>. The step - keeps the
port and takes steps from standard input, one a line, printing what the panel says meanwhile (opening the port restarts a
CYD board, so this is how to try one thing after another).

HouseLights keeps a panel's USB port to itself, so quit it first. Started again while this runs, it reaches the same
panel over Wi-Fi: the taps are then the real thing from end to end.
(Reading the picture back from the display does not work on the CYD boards: their display chips send only black.)
"""
import fcntl
import os
import re
import select
import sys
import termios
import time

import serial


class Panel:
    def __init__(self, device):
        # The control lines can hold a board in reset: low before it opens.
        self.port = serial.Serial(baudrate=115200, timeout=0.05)
        self.port.port, self.port.dtr, self.port.rts = device, False, False
        self.port.open()
        fcntl.ioctl(self.port.fileno(), termios.TIOCEXCL)  # or HouseLights would open it too, and each hear half
        self.pending, self.name = b"", device.rsplit("-", 1)[-1]

    def read(self):
        """Every whole line that has come in, without waiting longer than the port's timeout."""
        self.pending += self.port.read(max(1, self.port.in_waiting))
        *whole, self.pending = self.pending.split(b"\n")
        return [line.decode("utf-8", "replace").strip() for line in whole]

    def say(self, line):
        self.port.write((line + "\n").encode())
        self.port.flush()

    def listen(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            for line in self.read():
                # Said every second or two; the WIFI line also has the network's name.
                if not re.match(r"HELLO:|WIFI:|ABOUT:", line):
                    print(f"{time.strftime('%H:%M:%S')} {self.name} {line}", flush=True)

    def step(self, step):
        kind, _, rest = step.partition(":")
        if kind == "tap":
            self.say(f"TAP:{rest}")
        elif kind == "say":
            self.say(rest)
        elif kind == "wait":
            self.listen(float(rest))
        else:
            raise SystemExit(f"What is {step!r}?")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    panel = Panel(sys.argv[1])
    for one in sys.argv[2:]:
        if one != "-":
            panel.step(one)
            continue
        typed = b""
        while True:
            if select.select([0], [], [], 0)[0]:
                more = os.read(0, 4096)
                if not more:
                    break
                *whole, typed = (typed + more).split(b"\n")
                for step in b" ".join(whole).decode().split():
                    panel.step(step)
            panel.listen(0.1)
