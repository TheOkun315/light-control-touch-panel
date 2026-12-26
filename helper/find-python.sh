#!/bin/bash
# Prints the path of a Python that works, or explains how to get one.
for p in /Library/Frameworks/Python.framework/Versions/Current/bin/python3 /opt/homebrew/bin/python3 \
         /usr/local/bin/python3 /usr/bin/python3; do
  [ -x "$p" ] || continue
  # Apple's own python3 only works once the Command Line Tools are there; without them it opens a pop-up.
  if [ "$p" = /usr/bin/python3 ] && ! xcode-select -p >/dev/null 2>&1; then continue; fi
  if "$p" -c 'import sys; sys.exit(sys.version_info < (3, 8))' 2>/dev/null; then echo "$p"; exit 0; fi
done
echo "This Mac has no Python 3 yet. Double-click the python-….pkg on the READY card (or get it from" >&2
echo "https://www.python.org/downloads/macos/), click through the installer, and run this again." >&2
exit 1
