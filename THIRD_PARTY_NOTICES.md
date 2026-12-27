# Third-party notices

Light Control Touch Panel is free software under the GNU GPL v3 or later (see `LICENSE`). It is built from the
open-source work below, each under its own licence.

## The helper (`helper/`)

- **pyserial 3.5** (`helper/vendor/pyserial-3.5-py2.py3-none-any.whl`): BSD 3-Clause License, © Chris Liechti.
- **python-osc 1.8.3** (`helper/vendor/python_osc-1.8.3-py3-none-any.whl`): released into the public domain (The
  Unlicense) by its authors.

## The panel program (`firmware/`, `prebuilt/`)

- **Arduino core for the ESP32** (espressif/arduino-esp32, through pioarduino's PlatformIO platform): LGPL 2.1 or
  later. The panel program is built from the source in `firmware/` with PlatformIO, so anyone can rebuild it against a
  changed copy of the core, as the LGPL asks.
- **ESP-IDF** (Espressif) libraries used by that core: Apache License 2.0.
- **LovyanGFX 1.3.1** (lovyan03): MIT and BSD 2-Clause.
- **Inter** (rsms/inter), the panel's typeface: SIL Open Font License 1.1, see `firmware/tools/fonts/Inter-LICENSE.txt`.
- **Material Symbols Rounded** (Google), a subset for the panel's icons: Apache License 2.0, see
  `firmware/tools/fonts/MaterialSymbols-LICENSE.txt`.

Lightkey is a trademark of Monospace GmbH. This project is independent and not affiliated with Monospace GmbH.
