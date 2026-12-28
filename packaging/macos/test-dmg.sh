#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# test-dmg.sh <file.dmg> <file.pdf> <screenshot.png>     copies the app to a temporary folder and opens a PDF
set -euo pipefail
PDF=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
TMP=$(mktemp -d)
hdiutil attach -nobrowse -readonly -mountpoint "$TMP/dmg" "$1"
cp -R "$TMP/dmg/okularink.app" "$TMP/"
hdiutil detach "$TMP/dmg"
codesign --verify --deep "$TMP/okularink.app"
open -a "$TMP/okularink.app" "$PDF"
sleep 30
screencapture -x "$3" || true
PID=$(pgrep -x okularink) || { echo "FAILED: not running"; ls -t ~/Library/Logs/DiagnosticReports | head; exit 1; }
# Poppler keeps the file open as long as it is shown
lsof -p "$PID" | grep -q "$(basename "$PDF")" || { echo "FAILED: the PDF is not open"; exit 1; }
echo "ok: running, the PDF is open"
kill "$PID"
