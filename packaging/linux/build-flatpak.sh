#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# build-flatpak.sh <output.flatpak>     builds for the processor of this computer (x86_64 or aarch64)
# Needs flatpak and flatpak-builder. The result installs on any distribution with Flatpak.
set -euo pipefail
OUT=$(realpath -m "${1:?usage: build-flatpak.sh <output.flatpak>}")
cd "$(dirname "$0")/../.."
ID=org.okularink.OkularInk
FLATHUB=https://dl.flathub.org/repo/flathub.flatpakrepo

python3 packaging/linux/flatpak-manifest.py
flatpak remote-add --user --if-not-exists flathub "$FLATHUB"
flatpak-builder --user --install-deps-from=flathub --force-clean --default-branch=stable --repo=flatpak-repo flatpak-build "$ID.json"
flatpak build-bundle --runtime-repo="$FLATHUB" flatpak-repo "$OUT" "$ID" stable
echo "build-flatpak.sh: done, $OUT"
