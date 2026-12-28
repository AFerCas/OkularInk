#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# build-macos.sh <empty-work-folder> <output.dmg> [arm64|x86_64]
# Runs on a Mac with an Apple chip, also for x86_64: the ready-made tools of KDE for Intel contain ARM64 programs.
# Needs Xcode's command line tools and python3. Nothing is installed outside the work folder.
set -euo pipefail
[ $# -ge 2 ] || { echo "usage: build-macos.sh <empty-work-folder> <output.dmg> [arm64|x86_64]" >&2; exit 1; }
[ "$(uname -m)" = arm64 ] || { echo "build-macos.sh: ERROR: needs a Mac with an Apple chip" >&2; exit 1; }
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(cd "$HERE/../.." && pwd)
mkdir -p "$1" "$(dirname "$2")"
OUT=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
cd "$1"
case ${3:-arm64} in
arm64) TARGET=macos-arm-clang ;;
x86_64)
    TARGET=macos-64-clang
    # Rosetta runs the Intel programs that are used while building
    arch -x86_64 /usr/bin/true 2>/dev/null || sudo softwareupdate --install-rosetta --agree-to-license
    ;;
*) echo "build-macos.sh: ERROR: unknown processor $3" >&2; exit 1 ;;
esac

[ -d craftmaster ] || git clone --depth 1 https://invent.kde.org/packaging/craftmaster.git
# Root has to be absolute: Craft makes links to it
craft() { python3 craftmaster/CraftMaster.py --config "$HERE/CraftConfig.ini" --variables "Root=$PWD" --target "$TARGET" "$@"; }

craft --setup
craft -c -i craft
craft -c --install-deps okular

# KDE's recipe looks for okular.app, ours is okularink.app
RECIPE=$(find . -path '*/kde/applications/okular/okular.py' -print | head -1)
[ -n "$RECIPE" ] || { echo "build-macos.sh: ERROR: Craft's recipe for Okular not found" >&2; exit 1; }
if ! grep -q okularink "$RECIPE"; then
    sed -i '' 's/^\( *\)self\.defines\["alias"\] = "okular"$/&\
\1self.defines["appname"] = "okularink"/' "$RECIPE"
    grep -q okularink "$RECIPE" || { echo "build-macos.sh: ERROR: Craft's recipe for Okular has changed" >&2; exit 1; }
fi

craft -c --no-cache --options "okular.srcDir=$SRC" okular
craft -c --package --options "okular.srcDir=$SRC" okular
PACKAGES=$(craft -c -q --get "packageDestinationDir()" virtual/base | tail -1)
DMG=$(find "$PACKAGES" -name '*.dmg' | head -1)
[ -n "$DMG" ] || { echo "build-macos.sh: ERROR: no .dmg in $PACKAGES" >&2; exit 1; }
cp "$DMG" "$OUT"
# the program must really be for the wanted processor
BINARY=$(find . -path '*/archive/*' -path '*.app/Contents/MacOS/okularink' | head -1)
lipo -archs "$BINARY" | grep -qw "${3:-arm64}" || { echo "build-macos.sh: ERROR: $BINARY is for $(lipo -archs "$BINARY")" >&2; exit 1; }
echo "build-macos.sh: done, $OUT"
