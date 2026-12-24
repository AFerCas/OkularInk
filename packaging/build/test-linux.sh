#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# test-linux.sh <build-folder> [ctest arguments]     inside the container, on its own virtual screen
set -euo pipefail
BUILD=$1
shift
export XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_RUNTIME_DIR
XDG_CONFIG_HOME=$(mktemp -d) XDG_DATA_HOME=$(mktemp -d) XDG_CACHE_HOME=$(mktemp -d) XDG_RUNTIME_DIR=$(mktemp -d)
export QT_PLUGIN_PATH="$BUILD/install/lib/plugins:$BUILD/bin"
export XDG_DATA_DIRS="$BUILD/install/share:/usr/share"
exec dbus-run-session -- xvfb-run -a -s "-screen 0 1600x1000x24" \
    ctest --test-dir "$BUILD" --output-on-failure --timeout 120 -j "${JOBS:-8}" "$@"
