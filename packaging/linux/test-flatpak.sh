#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# test-flatpak.sh <file.flatpak> <file.pdf> <screenshot.png>     installs it and opens a PDF on a virtual screen
set -euo pipefail
ID=org.okularink.OkularInk
flatpak install --user -y --noninteractive --reinstall "$1"
APPS=$HOME/.local/share/flatpak/exports/share/applications
desktop-file-validate "$APPS/$ID.desktop"
grep -q 'MimeType=.*application/pdf' "$APPS/$ID.desktop"
ls "$APPS"
find "$HOME/.local/share/flatpak/exports/share/icons" -name "$ID.*" | grep -q .

export PDF=$(realpath "$2") SHOT=$(realpath -m "$3") ID
dbus-run-session -- xvfb-run -a -s "-screen 0 1280x800x24" bash -c '
    flatpak run "$ID" "$PDF" & sleep 30
    import -window root "$SHOT"
    PID=$(pgrep -f /app/bin/okularink-bin -n || pgrep -x okularink -n || pgrep okularink -n) || { echo "FAILED: not running"; exit 1; }
    # Poppler keeps the file open as long as it is shown
    ls -l /proc/$PID/fd | grep -q "$(basename "$PDF")" || { echo "FAILED: the PDF is not open"; ls -l /proc/$PID/fd; exit 1; }
    echo "ok: running, the PDF is open"
    flatpak kill "$ID"'
