#!/bin/bash
# Puts the panel program on the touch screen that is plugged in. It finds out by itself whether it is the 4" or a
# 2.8"/2.4" board (those two and the 4" ESP32-32E share a USB chip: add --2.4 or --4-32e for those).
#
#   bash flash.sh            the ready-made program from prebuilt/ (about a minute)
#   bash flash.sh --2.8      only the 2.8" panel, when both are plugged in (--4 for the 4")
#   bash flash.sh --2.4      the 2.4" panel (ESP32-2432S024R)
#   bash flash.sh --4-32e    the 4" panel with an ESP32-32E (LCDwiki E32R40T; --4 is the ESP32-S3 one)
#   bash flash.sh --port /dev/cu.usbserial-120   only the panel on that port, when several are plugged in
#   bash flash.sh --build    build it from firmware/ first (after changing the code; needs PlatformIO)
#   bash flash.sh --wipe     also erase everything else on the board first (saved buttons, old Wi-Fi passwords)
#   bash flash.sh --keep     only the program: the panel keeps its buttons, Wi-Fi and settings (it must already run
#                            this panel program). Without it, the panel starts fresh.
#
# Button names, colors and messages do NOT need this: the program on the Mac sends them.
set -euo pipefail
cd "$(dirname "$0")"
BUILD="" WIPE="" KEEP="" VARIANT="" ONLY="inch panel" SMALL="" WIDE="" WANT="" NEXT=""
for a in "$@"; do
  if [ -n "$NEXT" ]; then WANT="$a" NEXT=""; continue; fi
  case "$a" in
    --port) NEXT=1 ;;
    --2.8) ONLY="2.8-inch panel" ;;
    --2.4) ONLY="2.8-inch panel" SMALL=1 ;;  # the 2.4" has the same USB chip as the 2.8"
    --4) ONLY="4-inch panel" ;;
    --4-32e) ONLY="2.8-inch panel" WIDE=1 ;;  # the 4" with an ESP32-32E has that USB chip too
    --build) BUILD=1 ;;
    --wipe) WIPE=1 ;;
    --keep) KEEP=1 ;;
    --ili9341) VARIANT=-ili9341 ;;  # a 2.8" from a batch with the other display chip (garbled picture)
    --wifi) VARIANT=-wifi BUILD=1 ;;
    *) sed -n '2,15p' "$0"; exit 1 ;;
  esac
done
[ -z "$NEXT" ] || { echo "--port needs a port after it, such as /dev/cu.usbserial-120."; exit 1; }
LABEL=com.lightkeypanel.helper
PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"

PYTHON="$(bash tools/find-python.sh)"
FOUND="$("$PYTHON" tools/ports.py | grep -F "$ONLY" || true)"
# Still only a port the list above calls a panel: anything else on USB is never opened.
[ -z "$WANT" ] || FOUND="$(printf '%s\n' "$FOUND" | awk -v p="$WANT" '$1 == p')"
COUNT="$(printf '%s' "$FOUND" | grep -c . || true)"
if [ "$COUNT" -eq 0 ]; then
  echo "No panel found. Plug it in with a USB-A to USB-C cable that carries data (not a charge-only one)."
  exit 1
elif [ "$COUNT" -gt 1 ]; then
  echo "More than one possible panel is plugged in. Add --port and its port, or leave only the one you want to flash:"
  echo "$FOUND"
  exit 1
fi
PORT="${FOUND%% *}"
case "$FOUND" in
  *CH340*) BOARD=cyd28 CHIP=esp32 BAUD=115200; [ -z "$SMALL" ] || BOARD=cyd24; [ -z "$WIDE" ] || BOARD=e32r40t ;;
  *) BOARD=es3c40p CHIP=esp32s3 BAUD=921600 ;;
esac
# A board already running a panel program says which board it is: trust that over the guess, so a 2.4" panel does not
# get the 2.8" program (a dark screen) just because --2.4 was left off. Only when no board option was given; if the
# port is busy or the board is silent, the guess stands.
# With --port, and no board named, it has to say so: other things have the same USB chips (review 80).
if [ "$VARIANT" != -ili9341 ] && [ -z "$SMALL$WIDE" ] && [ "$ONLY" = "inch panel" ] && { [ "$BOARD" = cyd28 ] || [ -n "$WANT" ]; }; then
  SAID="$("$PYTHON" -I -c '
import sys, time, glob
sys.path[:0] = glob.glob(sys.argv[2] + "/*.whl")  # the pyserial that comes with this
import serial
s = serial.Serial(sys.argv[1], 115200, timeout=0.2)
s.dtr = False; s.rts = False
import re
end, buf = time.time() + 3, b""
# A whole HELLO line, not just its start: a reply cut after "HELLO:" would name no board (review 12).
whole = re.compile(rb"HELLO:houselights-panel:[^\r\n]*[\r\n]")
while time.time() < end and not whole.search(buf):
    buf += s.read(512)
found = whole.search(buf)
if found:
    fields = found.group().decode(errors="replace").strip().split(":")
    print(fields[3] if len(fields) > 3 and fields[3] else "?")
elif b"HELLO:" in buf:
    print("?")
' "$PORT" tools/vendor 2>/dev/null || true)"
  if [ -n "$WANT" ] && [ -z "$SAID" ]; then
    echo "$WANT does not answer as a touch panel. Close LightUsher if it is open and try again. If it really is a panel (a new board, or"
    echo "the wrong program on it), name it: --2.4, --2.8, --4 or --4-32e."
    exit 1
  fi
  case "$SAID" in
    cyd24) BOARD=cyd24; echo "The panel says it is a 2.4-inch board." ;;
    e32r40t) BOARD=e32r40t; echo "The panel says it is a 4-inch board with an ESP32-32E." ;;
    cyd28-ili9341) VARIANT="${VARIANT:--ili9341}"; echo "The panel says it is a 2.8-inch board with the other display chip." ;;
    "?") echo "The panel answered but did not say which board it is. Run this again with --2.4, --2.8 or --4-32e."; exit 1 ;;
  esac
fi
NAME="$BOARD$VARIANT"
echo "Panel: $NAME on $PORT"

if [ -n "$BUILD" ]; then
  PIO="$(command -v pio || true)"
  [ -n "$PIO" ] || [ ! -x "$HOME/.platformio/penv/bin/pio" ] || PIO="$HOME/.platformio/penv/bin/pio"
  if [ -z "$PIO" ]; then
    V="$HOME/Library/Caches/LightkeyPanel/pio"
    [ -x "$V/bin/pio" ] || { "$PYTHON" -m venv "$V" && "$V/bin/pip" install -q platformio; }
    PIO="$V/bin/pio"
  fi
  "$PIO" run -d firmware -e "$NAME"
  mkdir -p prebuilt
  cp "firmware/.pio/build/$NAME/firmware.factory.bin" "prebuilt/$NAME.bin"
  cp "firmware/.pio/build/$NAME/firmware.bin" "prebuilt/$NAME-update.bin"
  cp "firmware/.pio/build/$NAME/partitions.bin" "prebuilt/$NAME-partitions.bin"
fi
[ -e "prebuilt/$NAME.bin" ] || { echo "prebuilt/$NAME.bin is missing; run: bash flash.sh --build"; exit 1; }

ESPTOOL="$HOME/.platformio/penv/bin/esptool"
if [ ! -x "$ESPTOOL" ]; then
  ESPTOOL="$HOME/Library/Caches/LightkeyPanel/venv/bin/esptool"  # not in this folder: a memory card cannot hold it
  if [ ! -x "$ESPTOOL" ]; then
    echo "First time on this Mac: fetching the flashing tool (needs internet, under a minute)..."
    "$PYTHON" -m venv "$HOME/Library/Caches/LightkeyPanel/venv"
    "$HOME/Library/Caches/LightkeyPanel/venv/bin/pip" install -q esptool
  fi
fi

restart_helper() { [ ! -e "$PLIST" ] || launchctl bootstrap "gui/$(id -u)" "$PLIST" 2>/dev/null || true; }
if [ -e "$PLIST" ]; then  # a program started at login may hold the USB port
  trap restart_helper EXIT
  launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null || true
  sleep 2
fi

# A DMX service on the Mac (olad) opens every USB serial port each 20 seconds to look for DMX interfaces, which breaks off a
# flash. So: wait until it has let go, then keep everyone else out (TIOCEXCL) while esptool has the port open.
flash_tool() {
  "$(dirname "$ESPTOOL")/python" - "$@" <<'PY'
import errno, fcntl, sys, termios, time
import esptool, serial
real_open = serial.Serial.open
def open_alone(self):
    for attempt in range(50):
        try:
            real_open(self)
            break
        except serial.SerialException as e:
            if e.errno != errno.EBUSY or attempt == 49:
                raise
            time.sleep(0.2)
    fcntl.ioctl(self.fileno(), termios.TIOCEXCL)
serial.Serial.open = open_alone
esptool.main(sys.argv[1:])
PY
}
[ -z "$WIPE" ] || flash_tool --chip "$CHIP" --port "$PORT" --baud "$BAUD" erase-flash
if [ -n "$KEEP" ] && [ -z "$WIPE" ]; then
  # The program alone, and the note that says which half of the memory to start (an update over Wi-Fi may have
  # moved it to the other half). The saved buttons and settings in between stay.
  # The memory layout too (0x8000): the 2.8" changed to two program slots in version 18; the saved settings at
  # 0x9000 sit in the same place in both layouts.
  flash_tool --chip "$CHIP" --port "$PORT" --baud "$BAUD" write-flash 0x8000 "prebuilt/$NAME-partitions.bin" 0xe000 prebuilt/boot_app0.bin 0x10000 "prebuilt/$NAME-update.bin"
else
  flash_tool --chip "$CHIP" --port "$PORT" --baud "$BAUD" write-flash 0 "prebuilt/$NAME.bin"
fi
echo
echo "Done. The buttons should be on the screen now."
