#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
"""Writes the Flatpak manifest of OkularInk, made from the one of Okular (.flatpak-manifest.json).

The libraries stay the ones KDE has chosen, so a merge of a new Okular release updates them here as well.
"""
import json
import pathlib

root = pathlib.Path(__file__).resolve().parents[2]
manifest = json.loads((root / ".flatpak-manifest.json").read_text(encoding="utf-8"))
app_id = "org.okularink.OkularInk"

manifest["id"] = app_id
manifest["command"] = "okularink"
manifest["rename-icon"] = "okularink"
manifest["branch"] = "stable" # build-flatpak.sh packs this one
# older versions of flatpak-builder (Ubuntu 24.04) mix lib and lib64, then the libraries do not find each other
manifest.setdefault("build-options", {})["libdir"] = "/app/lib"
for key in ("tags", "desktop-file-name-suffix"):
    manifest.pop(key, None)
# these files belong to an installed Okular and would start it
manifest["cleanup"] += ["/share/applications/okularApplication_*", "/share/metainfo/org.kde.okular-*"]

# "union" is an unfinished widget style that KDE takes from its newest, unreleased state
modules = [m for m in manifest["modules"] if m["name"] != "union"]
okular = modules[-1]
if okular["name"] != "okular":
    raise SystemExit("flatpak-manifest.py: the last module is not okular, .flatpak-manifest.json has changed")
okular["name"] = "okularink"
okular["config-opts"] = ["-DCMAKE_BUILD_TYPE=RelWithDebInfo", "-DOKULAR_UI=desktop", "-DBUILD_TESTING=OFF"]
okular["post-install"] = [
    "mv /app/bin/okularink /app/bin/okularink-bin",
    "install -Dm755 ../okularink-wrapper /app/bin/okularink",
]
okular["sources"] = [
    {"type": "dir", "path": ".", "skip": [".git", ".flatpak-builder", "flatpak-build", "flatpak-repo"]},
    {
        "type": "script",
        "dest-filename": "okularink-wrapper",
        # programs outside the sandbox (printing, links) can read this folder
        "commands": [
            'export TMPDIR="$XDG_RUNTIME_DIR/app/$FLATPAK_ID"',
            'exec -a okularink /app/bin/okularink-bin "$@"',
        ],
    },
]
manifest["modules"] = modules
(root / f"{app_id}.json").write_text(json.dumps(manifest, indent=4) + "\n", encoding="utf-8")
