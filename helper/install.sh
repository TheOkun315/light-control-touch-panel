#!/bin/bash
# Installs the helper for this user: it starts at login and is restarted if it ever stops.
# Safe to run again (for an update); your edited config.json is kept.
#   bash install.sh              install or update
#   bash install.sh --lightkey   the same, and take the buttons from the project that is open in Lightkey from now on
#                                (the list you had stays beside it, as config-before-lightkey.json)
set -euo pipefail
SRC="$(cd "$(dirname "$0")" && pwd)"
LABEL=com.lightkeypanel.helper
DEST="$HOME/Library/Application Support/LightkeyPanel"
LOGS="$HOME/Library/Logs/LightkeyPanel"
PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"

[ "$(id -u)" -ne 0 ] || { echo "Please run this without sudo, as the person who runs the services."; exit 1; }

# Shared with the panel's own files here in the repository; the built project has both beside this script.
SHARED="$SRC/../../panel/tools"
FIND="$SRC/find-python.sh"; [ -f "$FIND" ] || FIND="$SHARED/find-python.sh"
PYTHON="$(bash "$FIND")"

mkdir -p "$DEST/vendor" "$LOGS" "$HOME/Library/LaunchAgents"
cp "$SRC/helper.py" "$SRC/lightkey_project.py" "$SRC/fake_lightkey.py" "$DEST/"
cp "$SRC"/vendor/*.whl "$DEST/vendor/"
[ ! -d "$SHARED/vendor" ] || cp "$SHARED"/vendor/*.whl "$DEST/vendor/"
if [ -e "$DEST/config.json" ]; then
  if cmp -s "$SRC/config.json" "$DEST/config.json"; then :; else
    echo "Keeping the config.json that is already installed (it differs from the one in this folder)."
  fi
else
  cp "$SRC/config.json" "$DEST/"
fi
if [ "${1:-}" = "--lightkey" ]; then
  "$PYTHON" - "$DEST/config.json" <<'PY'
import json, pathlib, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text(encoding="utf-8")
try:
    data = json.loads(text.replace("\u201c", '"').replace("\u201d", '"'))
except ValueError as e:
    sys.exit(f"{path} has a mistake in it ({e}): fix it, or delete it, and run this again.")
if data.get("buttons") != "lightkey":
    kept = path.with_name("config-before-lightkey.json")
    if not kept.exists():
        kept.write_text(text, encoding="utf-8")
    data["buttons"] = "lightkey"
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
PY
fi
if ! "$PYTHON" "$DEST/helper.py" --check; then
  echo "Fix $DEST/config.json (or delete it to start from the one in this folder) and run this again."
  exit 1
fi

cat > "$PLIST" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>$LABEL</string>
  <key>ProgramArguments</key>
  <array>
    <string>$PYTHON</string>
    <string>$DEST/helper.py</string>
  </array>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>ThrottleInterval</key><integer>10</integer>
  <key>StandardOutPath</key><string>/dev/null</string>
  <key>StandardErrorPath</key><string>$LOGS/crash.log</string>
</dict>
</plist>
PLIST
plutil -lint -s "$PLIST"

launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null || true
for _ in 1 2 3 4 5; do  # the old copy can take a moment to leave
  launchctl bootstrap "gui/$(id -u)" "$PLIST" 2>/dev/null && break
  sleep 1
done
sleep 2
if launchctl print "gui/$(id -u)/$LABEL" 2>/dev/null | grep -q "state = running"; then
  echo
  echo "Done. The helper is running and will start by itself at every login."
  echo "Buttons:  $DEST/config.json"
  echo "Log:      $LOGS/helper.log"
else
  echo "The helper did not start. Look in $LOGS for helper.log and crash.log."
  exit 1
fi
