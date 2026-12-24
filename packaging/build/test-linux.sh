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
# the password store cannot run here and would be restarted again and again
printf '[Wallet]\nEnabled=false\n' >"$XDG_CONFIG_HOME/kwalletrc"
export QT_PLUGIN_PATH="$BUILD/install/lib/plugins:$BUILD/bin"
export XDG_DATA_DIRS="$BUILD/install/share:/usr/share"
# the tests check keyboard focus, which needs a window manager; D-Bus needs the calling user in /etc/passwd
# (docker run -v /etc/passwd:/etc/passwd:ro)
exec dbus-run-session -- xvfb-run -a -s "-screen 0 1600x1000x24" \
    bash -c 'openbox & sleep 1; exec ctest "$@"' ctest \
    --test-dir "$BUILD" --output-on-failure --timeout "${TEST_TIMEOUT:-600}" -j "${JOBS:-1}" "$@"
