#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
"""Downloads the MSYS2 packages OkularInk needs, with all dependencies, and unpacks them.

    sysroot.py <arm64|x86_64> <download-folder> [--list]

Unpacks to /clangarm64 or /ucrt64, because the CMake files of the packages contain that path.
Every file is checked against the SHA-256 in the repository index.
"""
import concurrent.futures
import hashlib
import io
import os
import pathlib
import re
import subprocess
import sys
import tarfile
import urllib.request

ARM = sys.argv[1] == "arm64"
ENVIRONMENT, PREFIX = {"arm64": ("clangarm64", "mingw-w64-clang-aarch64-"), "x86_64": ("ucrt64", "mingw-w64-ucrt-x86_64-")}[sys.argv[1]]
REPO = f"https://mirror.msys2.org/mingw/{ENVIRONMENT}/"
WANTED = """okular breeze breeze-icons hicolor-icon-theme shared-mime-info fontconfig poppler-data
qt6-base qt6-svg qt6-declarative qt6-speech qt6-multimedia qt6-translations qt6-imageformats
karchive kbookmarks kcolorscheme kcompletion kconfig kconfigwidgets kcoreaddons ki18n kiconthemes kio
kitemviews kparts ktextwidgets kwidgetsaddons kwindowsystem kxmlgui threadweaver purpose phonon
poppler-qt6 libspectre djvulibre ebook-tools discount libkexiv2 kdegraphics-mobipocket freetype libtiff
zlib libwinpthread""".split()
if ARM:
    # Clang of the image has no Windows headers or runtime libraries of its own
    WANTED += ["headers", "crt", "winpthreads", "libc++", "libunwind", "compiler-rt"]
    SKIP = {"clang", "cc", "llvm", "lld", "python"}
else:
    WANTED += ["gcc-libs"]
    # the cross compiler of the image brings its own; a second set of system headers would get in the way
    SKIP = {"gcc", "cc", "headers", "headers-git", "crt", "crt-git", "binutils", "winpthreads", "python"}


def read_index(data):
    packages, provides = {}, {}
    tar = tarfile.open(fileobj=io.BytesIO(subprocess.run(["zstd", "-dc"], input=data, stdout=subprocess.PIPE, check=True).stdout))
    for member in tar:
        if not member.name.endswith("/desc"):
            continue
        text = tar.extractfile(member).read().decode()
        fields = {}
        for block in text.split("\n\n"):
            lines = block.strip().split("\n")
            fields[lines[0].strip("%")] = lines[1:]
        packages[fields["NAME"][0]] = fields
        for name in fields.get("PROVIDES", []):
            provides.setdefault(bare(name), fields["NAME"][0])
    return packages, provides


def bare(dependency):
    return re.split(r"[<>=]", dependency)[0]


def fetch(folder, fields):
    name = fields["FILENAME"][0]
    path = folder / name
    if not path.exists() or hashlib.sha256(path.read_bytes()).hexdigest() != fields["SHA256SUM"][0]:
        with urllib.request.urlopen(REPO + urllib.request.quote(name), timeout=120) as response:
            data = response.read()
        if hashlib.sha256(data).hexdigest() != fields["SHA256SUM"][0]:
            raise RuntimeError(f"checksum mismatch: {name}")
        path.write_bytes(data)
    return path


def link_both_spellings(include):
    """Sources write these folders both ways, for example KIO/Job and kio/job.h, which only Windows accepts."""
    spellings = {name.lower(): (name, name.lower()) for name in ("KIO", "KParts", "ThreadWeaver", "KExiv2", "Sonnet", "Purpose", "Solid", "Prison")}
    for parent, folders, _ in os.walk(include):
        for folder in folders:
            for name in spellings.get(folder.lower(), ()):
                link = pathlib.Path(parent, name)
                if not link.exists():
                    link.symlink_to(folder)


def main():
    folder = pathlib.Path(sys.argv[2])
    folder.mkdir(parents=True, exist_ok=True)
    with urllib.request.urlopen(REPO + f"{ENVIRONMENT}.db", timeout=60) as response:
        packages, provides = read_index(response.read())

    chosen, missing = {}, []
    queue = [PREFIX + name for name in WANTED]
    while queue:
        name = queue.pop()
        name = name if name in packages else provides.get(name, name)
        if name in chosen or name.removeprefix(PREFIX) in SKIP:
            continue
        if name not in packages:
            missing.append(name)
            continue
        chosen[name] = packages[name]
        queue += [bare(d) for d in packages[name].get("DEPENDS", [])]
    if missing:
        sys.exit("not in the MSYS2 index: " + ", ".join(sorted(missing)))

    print(f"{len(chosen)} packages, {sum(int(f['CSIZE'][0]) for f in chosen.values()) / 1e6:.0f} MB")
    if "--list" in sys.argv:
        print("\n".join(sorted(chosen)))
        return
    with concurrent.futures.ThreadPoolExecutor(6) as pool:
        paths = list(pool.map(lambda f: fetch(folder, f), chosen.values()))
    # .PKGINFO and the like and pacman's hooks in usr stay out; some packages only have dependencies and hold no files
    for path in paths:
        subprocess.run(["tar", "--zstd", "--no-same-owner", "--no-overwrite-dir", "--anchored", "--exclude=.[A-Z]*", "--exclude=usr", "-xf", path, "-C", "/"], check=True)
    root = pathlib.Path("/", ENVIRONMENT)
    link_both_spellings(root / "include")
    if ARM and not (root / "clang-runtime").exists():
        (root / "clang-runtime").symlink_to(next(root.glob("lib/clang/*/lib/windows")).relative_to(root))
    print(f"unpacked to {root}")


main()
