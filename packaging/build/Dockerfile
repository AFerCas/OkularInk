# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Builds and tests the Linux version, and cross-builds the Windows version.
# Build it with this folder as the context. An unknown package name must stop the build.
FROM archlinux:base-devel
RUN pacman -Syu --noconfirm --needed \
    git cmake ninja extra-cmake-modules gettext python zstd icoutils shared-mime-info \
    qt6-base qt6-svg qt6-declarative qt6-speech qt6-multimedia qt6-tools \
    karchive kbookmarks kcolorscheme kcompletion kconfig kconfigwidgets kcoreaddons kdoctools ki18n \
    kiconthemes kio kitemviews kparts ktextwidgets kwallet kwidgetsaddons kwindowsystem kxmlgui \
    threadweaver purpose breeze breeze-icons phonon-qt6 \
    poppler-qt6 poppler-data libspectre djvulibre ebook-tools discount libkexiv2 kdegraphics-mobipocket \
    freetype2 libtiff \
    mingw-w64-gcc mingw-w64-binutils mingw-w64-headers mingw-w64-crt \
    xorg-server-xvfb xorg-xauth openbox xdotool dbus imagemagick ttf-dejavu
RUN pacman -Q qt6-base kio poppler-qt6 mingw-w64-gcc
# Windows on ARM64: Clang with the runtime libraries of MSYS2 (sysroot.py makes /clangarm64/clang-runtime)
RUN pacman -S --noconfirm --needed clang lld llvm && ln -s /clangarm64/clang-runtime "$(clang -print-resource-dir)/lib/windows"
# the image runs as the calling user (docker run --user), the sysroots have to be writable for it
RUN mkdir -m 777 /ucrt64 /clangarm64
ENV LANG=C.UTF-8 HOME=/tmp
