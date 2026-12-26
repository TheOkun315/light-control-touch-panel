#!/bin/zsh
# Renders the panel's screens on the Mac into preview/out/*.png. Needs one firmware build (libraries) and `brew install sdl2`.
set -e
cd "$(dirname "$0")"
LIB=../.pio/libdeps/cyd28/LovyanGFX/src
OBJ=out/obj
mkdir -p $OBJ
FLAGS=(-O1 -w -DLGFX_SDL -I$LIB $(sdl2-config --cflags))
for f in $LIB/lgfx/v1/*.cpp; do o=$OBJ/$(basename $f).o; [[ -f $o ]] || c++ -std=c++17 $FLAGS -c $f -o $o; done
for f in $LIB/lgfx/utility/*.c $LIB/lgfx/Fonts/efont/*.c $LIB/lgfx/Fonts/IPA/*.c; do
  o=$OBJ/$(basename $f).o; [[ -f $o ]] || cc $FLAGS -c $f -o $o
done
python3 ../tools/default_layout.py
c++ -std=c++17 $FLAGS main.cpp $OBJ/*.o $(sdl2-config --libs) -o out/preview
# `render.sh sample` draws every screen with the made-up Worship Service buttons (for the download page);
# `render.sh <layout file>` adds that layout's first screen.
LAYOUT=(); [[ $1 == sample ]] && LAYOUT=(sample-layout.txt all)
out/preview out 320 240 $LAYOUT
out/preview out 480 320 $LAYOUT
out/preview out 240 320 $LAYOUT
out/preview out 320 480 $LAYOUT
[[ -z $1 || $1 == sample ]] || { out/preview out 320 240 $1; out/preview out 480 320 $1 }
for f in out/*.ppm; do sips -s format png $f --out ${f%.ppm}.png >/dev/null; rm $f; done
python3 - <<'PY'
import glob
from PIL import Image
for size, cols in (("320x240", 3), ("480x320", 3), ("240x320", 4), ("320x480", 4)):
    shots = [Image.open(f).convert("RGB") for f in sorted(glob.glob(f"out/{size}-*.png"))[1:]]
    w, h = shots[0].size
    sheet = Image.new("RGB", ((w + 16) * cols + 16, (h + 16) * 2 + 16), "#3a3f47")
    for i, s in enumerate(shots[:6]):
        sheet.paste(s, (16 + (w + 16) * (i % cols), 16 + (h + 16) * (i // cols)))
    sheet.save(f"out/sheet-{size}.png")
PY
ls out/*.png
