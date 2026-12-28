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
wait_for_pdf() { # Poppler keeps the file open as long as it is shown
    for i in $(seq 1 120); do
        PID=$(pgrep -x okularink || true)
        if [ -n "$PID" ] && lsof -p "$PID" 2>/dev/null | grep -q "$(basename "$PDF")"; then echo "the PDF is open after about $i s"; return 0; fi
        sleep 1
    done
    echo "FAILED: the PDF is not open after 120 s"
    screencapture -x "$1" || true
    pgrep -x okularink || { echo "the program is not running"; ls -t ~/Library/Logs/DiagnosticReports | head; }
    return 1
}
# the first start is slow (macOS checks the program, the font list is made), the second one shows the normal speed
for run in first second; do
    echo "$run start"
    open -a "$TMP/okularink.app" "$PDF"
    wait_for_pdf "$3"
    sleep 15
    pgrep -x okularink >/dev/null || { echo "FAILED: the program ended by itself"; exit 1; }
    screencapture -x "$3" || true
    kill "$PID"
    while pgrep -x okularink >/dev/null; do sleep 1; done
done
echo "ok: the PDF opens"
