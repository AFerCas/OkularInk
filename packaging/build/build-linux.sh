#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# build-linux.sh <source> <build-folder>     inside the container; JOBS limits the compiler (default 16)
set -euo pipefail
SRC=$1 BUILD=$2 JOBS=${JOBS:-16}
cmake -S "$SRC" -B "$BUILD" -GNinja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
    -DCMAKE_INSTALL_PREFIX="$BUILD/install" -DOKULAR_UI=desktop -Wno-author
# -k 0: show all errors in one go
cmake --build "$BUILD" -j "$JOBS" -- -k 0
cmake --install "$BUILD" >"$BUILD/install.log"
echo "build-linux.sh: done"
