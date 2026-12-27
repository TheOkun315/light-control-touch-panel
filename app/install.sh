#!/bin/bash
# Puts "Light Control Touch Panel" in Applications (or brings it up to date) and opens it. It takes the place of the helper that starts
# at login; the settings are kept.
set -euo pipefail
cd "$(dirname "$0")"
NAME="Light Control Touch Panel.app"
osascript -e 'tell application id "com.lightusher.light-control-touch-panel" to quit' >/dev/null 2>&1 || true
for _ in 1 2 3 4 5 6; do pgrep -x LightControlTouchPanel >/dev/null || break; sleep 0.5; done
WORK="$(mktemp -d)"; trap 'rm -rf "${WORK:?}"' EXIT
ditto -x -k LightControlTouchPanel.zip "$WORK"
rm -rf "/Applications/${NAME:?}"
ditto "$WORK/$NAME" "/Applications/$NAME"
open "/Applications/$NAME"
echo "Done. Light Control Touch Panel is in Applications. Open it beside Lightkey when you use the panels, and choose the project."
