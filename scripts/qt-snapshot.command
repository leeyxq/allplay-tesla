#!/bin/bash
# Finder has a smaller PATH than interactive shells.
export PATH="$PATH:/opt/homebrew/bin:/usr/local/bin"
cd "$(dirname "$0")/.." || exit 1
if [ "$#" -gt 0 ]; then exec python3 scripts/qt_snapshot.py "$@"; fi
python3 scripts/qt_snapshot.py
status=$?
read -r -p '按回车关闭窗口…' _
exit "$status"
