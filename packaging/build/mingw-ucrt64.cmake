# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
# Cross build for Windows: GCC of the image, libraries of MSYS2 in /ucrt64, Qt and KDE tools of the image.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)

set(CMAKE_FIND_ROOT_PATH /ucrt64)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# ECM has no compiled code and is taken from the image
set(ECM_DIR /usr/share/ECM/cmake)
set(CMAKE_PREFIX_PATH /ucrt64)

set(QT_HOST_PATH /usr)
set(QT_HOST_PATH_CMAKE_DIR /usr/lib/cmake)
set(KF6_HOST_TOOLING /usr/lib/cmake)
