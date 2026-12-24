# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
# Cross build for Windows on ARM64: Clang of the image, libraries of MSYS2 in /clangarm64, Qt and KDE tools of the image.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR ARM64)
set(CMAKE_SYSROOT /clangarm64)
set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_C_COMPILER_TARGET aarch64-w64-windows-gnu)
set(CMAKE_CXX_COMPILER_TARGET aarch64-w64-windows-gnu)
set(CMAKE_CXX_FLAGS_INIT "-stdlib=libc++")
set(CMAKE_RC_COMPILER llvm-windres)
set(CMAKE_RC_FLAGS_INIT "--target=aarch64-w64-mingw32")
set(CMAKE_AR llvm-ar)
set(CMAKE_RANLIB llvm-ranlib)
foreach(kind EXE SHARED MODULE)
    set(CMAKE_${kind}_LINKER_FLAGS_INIT "-fuse-ld=lld -rtlib=compiler-rt -unwindlib=libunwind")
endforeach()

set(CMAKE_FIND_ROOT_PATH /clangarm64)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# ECM has no compiled code and is taken from the image
set(ECM_DIR /usr/share/ECM/cmake)
set(CMAKE_PREFIX_PATH /clangarm64)

set(QT_HOST_PATH /usr)
set(QT_HOST_PATH_CMAKE_DIR /usr/lib/cmake)
set(KF6_HOST_TOOLING /usr/lib/cmake)
