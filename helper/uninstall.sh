#!/bin/bash
# Stops the helper and removes it from login. Your config.json and the logs stay unless you add --all.
set -euo pipefail
LABEL=com.lightkeypanel.helper
DEST="$HOME/Library/Application Support/LightkeyPanel"
launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null || true
rm -f "$HOME/Library/LaunchAgents/$LABEL.plist"
if [ "${1:-}" = "--all" ]; then
  rm -rf "$DEST" "$HOME/Library/Logs/LightkeyPanel"
  echo "The helper, its settings and its logs are removed."
else
  rm -rf "$DEST/helper.py" "$DEST/lightkey_project.py" "$DEST/project-buttons.json" "$DEST/__pycache__" "$DEST/fake_lightkey.py" "$DEST/vendor"
  echo "The helper is removed. Your buttons are still in $DEST/config.json"
fi
