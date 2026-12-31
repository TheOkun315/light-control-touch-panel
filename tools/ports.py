#!/usr/bin/env python3
"""Lists the USB serial devices and which of them can be touch panels. It opens none of them."""
import sys
from pathlib import Path

for wheel in (Path(__file__).resolve().parent / "vendor").glob("*.whl"):  # pure Python: imports straight from the wheel
    sys.path.insert(0, str(wheel))
from serial.tools import list_ports  # noqa: E402

PANEL_CHIPS = {(0x1A86, 0x7523): "2.8-inch panel (CH340; the 2.4-inch and the 4-inch ESP32-32E have it too)", (0x303A, 0x1001): "4-inch panel (ESP32-S3)"}

for p in list_ports.comports():
    print(f"{p.device}  ->  {PANEL_CHIPS.get((p.vid, p.pid), 'not a panel, never opened')}")
