#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# build-windows.sh <arm64|x86_64> <source> <build-folder> <portable-folder>     inside the container
# Needs /clangarm64 or /ucrt64 (sysroot.py). The portable folder must not exist yet, or be empty.
set -euo pipefail
ARCH=$1 SRC=$2 BUILD=$3 OUT=$4 JOBS=${JOBS:-16}
HERE=$(cd "$(dirname "$0")" && pwd)

case $ARCH in
arm64) ROOT=/clangarm64 TOOLCHAIN=mingw-clangarm64.cmake; export OBJDUMP=llvm-objdump EXTRA_DLL_DIRS= ;;
x86_64) ROOT=/ucrt64 TOOLCHAIN=mingw-ucrt64.cmake; export EXTRA_DLL_DIRS=/usr/x86_64-w64-mingw32/bin ;;
*) echo "build-windows.sh: ERROR: unknown processor $ARCH" >&2; exit 1 ;;
esac

# MSYS2 ucrt64 and the compiler must use the same C runtime
# (no grep -q: it ends early, gcc then fails on the closed pipe and pipefail reports that)
if [ "$ARCH" = x86_64 ] && ! echo '#include <stdio.h>' | x86_64-w64-mingw32-gcc -dM -E - | grep 'define _UCRT' >/dev/null; then
    echo "build-windows.sh: ERROR: this mingw-w64 is built for msvcrt, not for UCRT" >&2
    exit 1
fi

export PKG_CONFIG_LIBDIR=$ROOT/lib/pkgconfig
cmake -S "$SRC" -B "$BUILD" -GNinja -DCMAKE_TOOLCHAIN_FILE="$HERE/$TOOLCHAIN" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DOKULAR_UI=desktop \
    -DCMAKE_INSTALL_PREFIX="$BUILD/install" -DCMAKE_DISABLE_FIND_PACKAGE_KF6DocTools=ON \
    -DFORCE_NOT_REQUIRED_DEPENDENCIES=KF6DocTools -Wno-author
cmake --build "$BUILD" -j "$JOBS" -- -k 0
cmake --install "$BUILD" >"$BUILD/install.log"

"$SRC/packaging/windows/collect.sh" "$BUILD/install" "$ROOT" "$OUT"
