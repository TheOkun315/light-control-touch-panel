"""Before each build: makes include/default_layout.h, the buttons a panel shows before it has ever met LightUsher,
from tools/factory-layout.txt. --output writes it elsewhere, for checks in scratch space."""
import argparse
from pathlib import Path

try:
    Import("env")  # noqa: F821  (PlatformIO runs this file, without __file__)
    ROOT = Path(env["PROJECT_DIR"]).parent  # noqa: F821
except NameError:
    ROOT = Path(__file__).resolve().parents[2]
FACTORY = ROOT / "tools/factory-layout.txt"  # the lines of a layout, as they are sent to a panel


def header_for(layout):
    text = layout.read_text(encoding="utf-8")
    new = '// Made from tools/factory-layout.txt by tools/default_layout.py; do not edit.\n#pragma once\n' \
          'static const char DEFAULT_LAYOUT[] =\n'
    for line in text.splitlines():
        quoted = line.replace("\\", "\\\\").replace('"', '\\"').replace("\t", "\\t")
        new += f'    "{quoted}\\n"\n'
    return new.rstrip("\n") + ";\n"


def write_header(out):
    new = header_for(FACTORY)
    if not out.exists() or out.read_text(encoding="utf-8") != new:
        out.write_text(new, encoding="utf-8")


try:
    Import("env")  # noqa: F821  (PlatformIO runs this file)
except NameError:
    if __name__ == "__main__":
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--output", type=Path, default=ROOT / "firmware/include/default_layout.h")
        write_header(parser.parse_args().output)
else:
    write_header(Path(env["PROJECT_DIR"]) / "include/default_layout.h")  # noqa: F821
