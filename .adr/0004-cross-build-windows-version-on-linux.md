# 0004. Build the Windows version on Linux, for ARM64 first and x86_64 as an option

- Status: Proposed
- Date: 2026-12-24
- Origin: Agent
- Source: The build method is the coding agent's own choice, in `packaging/build/` and `packaging/windows/` (commits `68d400a` and `165ad16`). Two parts come from chat with afc. On the general approach, writing code on the laptop and building on the server: "Okay, I agree with the plan". On the processor: "btw, remember that I am using arm64, not x84-64!"
- Decided by: ARM64 requirement: afc. General approach: coding agent, approved by afc. Toolchains, and keeping x86_64 as a second target: coding agent, not yet confirmed by an engineer.

The status stays Proposed until an engineer confirms the build method. This record first described an x86_64 build only; it was updated the same day, when ARM64 became the main target.

## Context
The fork ([0001](0001-fork-okular-instead-of-companion-app.md)) needs its own Windows build of Okular, which depends on many Qt and KDE libraries. The agreed plan is to write the code on the laptop and build on the server, a Linux tower.

afc's laptop has a Snapdragon X, an ARM64 processor. Windows can run x86_64 programs on it only through emulation, which is slower than native code. The first version of the build scripts produced x86_64 only, and the GCC in the container image cannot produce Windows ARM64 programs.

## Decision
The Windows version is cross-built: it is compiled on Linux, in a container based on Arch Linux (`packaging/build/Dockerfile`), to run on Windows. ARM64 is the main target. x86_64 stays as a second, optional target.

| | ARM64 (main) | x86_64 (optional) |
|---|---|---|
| Compiler | Arch's Clang with the linker lld, target `aarch64-w64-windows-gnu` | mingw-w64 GCC, a GCC that produces Windows programs |
| MSYS2 package variant | `clangarm64` | `ucrt64` |
| C++ and compiler runtime | libc++ and compiler-rt, from MSYS2 | GCC's own |
| CMake toolchain file | `mingw-clangarm64.cmake` | `mingw-ucrt64.cmake` |

- MSYS2 is a software distribution for Windows. Its ready-made packages supply Qt, the KDE libraries and Poppler (the PDF library). Both variants use UCRT, Microsoft's current C runtime.
- `packaging/build/sysroot.py <arm64|x86_64>` downloads the packages and checks their SHA-256 checksums.
- `packaging/build/build-windows.sh <arm64|x86_64>` compiles.
- The result is a portable folder, assembled by `packaging/windows/collect.sh`. `packaging/windows/register.ps1` adds a Start menu entry and an "Open with" entry for the current user.

## Alternatives considered
- x86_64 only, run under Windows emulation on the laptop: should work in principle, but is slower. Not tested.
- llvm-mingw from GitHub, a ready-made Clang toolchain for Windows targets: not needed, because Arch's Clang works with the MSYS2 packages.

## Consequences
- OkularInk runs natively on the laptop. The ARM64 package was built and starts there (reported by the coding agent on 2026-12-24).
- No compiler or KDE libraries are needed on the laptop.
- Qt and the KDE libraries are not compiled by us, so each target depends on MSYS2 offering the needed packages for it.
- There are two compilers and two C++ runtimes to maintain. A change can build on one target and fail on the other.
- The compiler and the MSYS2 packages must use the same C runtime. `build-windows.sh` checks this for x86_64 only.
- Versions are not pinned: the Dockerfile and `sysroot.py` take whatever is current. A later build can therefore get other library versions or fail, and the Linux tools and Windows libraries can drift apart.
- The automatic tests are built only for Linux (`build-linux.sh`, `test-linux.sh`). `build-windows.sh` switches them off, so the Windows version has to be tested on Windows.
- Anyone who passes the portable folder on must also offer the source code (`NOTICE.txt`, written by `collect.sh`).

## Open questions
- Does an engineer confirm the toolchains?
- Is the x86_64 target needed? The reason for keeping it is not stated, and there is no record here of a finished x86_64 package.
- Should the image and package versions be pinned? Not stated.
- Will OkularInk be passed on to other people? Not stated.
