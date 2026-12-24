# 0004. Build the Windows version on Linux with mingw-w64 and MSYS2 packages

- Status: Proposed
- Date: 2026-12-24
- Origin: Agent
- Source: The coding agent proposed the general approach, writing code on the laptop and building on the server. afc agreed in chat: "Okay, I agree with the plan". The build method described here is the agent's own choice, in `packaging/build/` and `packaging/windows/` (commit `68d400a`).
- Decided by: general approach: coding agent, approved by afc. Build method: coding agent, not yet confirmed by an engineer.

The scripts already exist. The status stays Proposed until an engineer confirms the build method.

## Context
The fork ([0001](0001-fork-okular-instead-of-companion-app.md)) needs its own Windows build of Okular, which depends on many Qt and KDE libraries. The agreed plan is to write the code on the laptop and build on the server.

## Decision
The Windows version is cross-built: it is compiled on Linux, in a container, to run on Windows.

- Compiler: mingw-w64 GCC, a GCC that produces Windows programs, from the Arch Linux image in `packaging/build/Dockerfile`.
- Libraries: the ready-made Windows packages of MSYS2 (a software distribution for Windows), in its `ucrt64` variant, which uses Microsoft's current C runtime, UCRT. `packaging/build/sysroot.py` downloads them and checks their SHA-256 checksums.
- Result: a portable folder, assembled by `packaging/windows/collect.sh`. `packaging/windows/register.ps1` adds a Start menu entry and an "Open with" entry for the current user.

## Alternatives considered
None recorded.

## Consequences
- No compiler or KDE libraries are needed on the laptop.
- Qt and the KDE libraries are not compiled by us.
- The compiler and the MSYS2 packages must use the same C runtime. `packaging/build/build-windows.sh` stops if the compiler does not use UCRT.
- Versions are not pinned: the Dockerfile and `sysroot.py` take whatever is current. A later build can therefore get other library versions or fail, and the Linux tools and Windows libraries can drift apart.
- The automatic tests are built only for Linux (`build-linux.sh`, `test-linux.sh`). `build-windows.sh` switches them off, so the Windows version has to be tested on Windows.
- Anyone who passes the portable folder on must also offer the source code (`NOTICE.txt`, written by `collect.sh`).

Nothing has been compiled so far. Neither the container nor the scripts are proven to work.

## Open questions
- Does an engineer confirm the build method?
- Should the image and package versions be pinned? Not stated.
- Will OkularInk be passed on to other people? Not stated.
