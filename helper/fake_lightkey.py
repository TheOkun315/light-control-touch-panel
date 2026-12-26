#!/usr/bin/env python3
"""Stands in for Lightkey when it is not installed: prints every OSC message that arrives. Quit Lightkey first."""
import sys
from pathlib import Path

for wheel in (Path(__file__).resolve().parent / "vendor").glob("*.whl"):
    sys.path.insert(0, str(wheel))
from pythonosc.dispatcher import Dispatcher  # noqa: E402
from pythonosc.osc_server import BlockingOSCUDPServer  # noqa: E402

port = int(sys.argv[1]) if len(sys.argv) > 1 else 21600
dispatcher = Dispatcher()
dispatcher.set_default_handler(lambda address, *args: print(address, *args, flush=True))
print(f"listening on 127.0.0.1:{port} (Ctrl-C to stop)", flush=True)
try:
    BlockingOSCUDPServer(("127.0.0.1", port), dispatcher).serve_forever()
except KeyboardInterrupt:
    pass
