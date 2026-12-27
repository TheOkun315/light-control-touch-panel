#!/bin/bash
# Builds "Light Control Touch Panel.app" (Apple and Intel Macs, macOS 13 or later) with the helper inside, and zips it as
# LightControlTouchPanel.zip beside this script. Needs Apple's Command Line Tools.
set -euo pipefail
cd "$(dirname "$0")"
HERE="$PWD" HELPER="$PWD/../helper" SHARED="$PWD/../../panel/tools"
WORK="$(mktemp -d)"; trap 'rm -rf "${WORK:?}"' EXIT
APP="$WORK/Light Control Touch Panel.app"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources/helper/vendor" "$WORK/icon.iconset"
for arch in arm64 x86_64; do
  swiftc -O -parse-as-library -target "$arch-apple-macosx13.0" LightControlTouchPanel.swift -o "$WORK/$arch" &
done
swift icon.swift "$WORK/icon.iconset"; wait
lipo -create "$WORK/arm64" "$WORK/x86_64" -output "$APP/Contents/MacOS/LightControlTouchPanel"
iconutil -c icns "$WORK/icon.iconset" -o "$APP/Contents/Resources/icon.icns"
cp Info.plist "$APP/Contents/"
cp "$HELPER/helper.py" "$HELPER/lightkey_project.py" "$APP/Contents/Resources/helper/"
cp "$HELPER"/vendor/*.whl "$APP/Contents/Resources/helper/vendor/"
# In the repository two pieces are shared with the panels' own tools; the built project has them beside the helper.
FIND="$HELPER/find-python.sh"; [ -f "$FIND" ] || FIND="$SHARED/find-python.sh"
cp "$FIND" "$APP/Contents/Resources/helper/"
[ ! -d "$SHARED/vendor" ] || cp "$SHARED"/vendor/*.whl "$APP/Contents/Resources/helper/vendor/"
WHO=-; if security find-identity -p codesigning 2>/dev/null | grep -q '"HouseLights Code Signing"'; then WHO="HouseLights Code Signing"; fi
codesign --force --sign "$WHO" "$APP"
codesign --verify --strict "$APP"
rm -f LightControlTouchPanel.zip
(cd "$WORK" && ditto -c -k --norsrc --noextattr --keepParent "Light Control Touch Panel.app" "$HERE/LightControlTouchPanel.zip")
echo "Ready: $HERE/LightControlTouchPanel.zip ($(du -h LightControlTouchPanel.zip | cut -f1 | tr -d ' '))"
