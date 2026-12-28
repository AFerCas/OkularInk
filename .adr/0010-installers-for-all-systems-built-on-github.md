# 0010. Build installers for Windows, Linux and macOS on GitHub's machines

- Status: Proposed
- Date: 2026-12-28
- Origin: Chat and agent
- Source: afc: "could you make changes so that OkularInk runs smoothly/can be installed on Linux, MacOs, Windows x84-64 & arm64? Mainly for installation." and "preferrably don't run anything in the tower".
- Decided by: afc asked for the systems and against the tower. The package formats and GitHub Actions are the coding agent's choice, not yet confirmed by an engineer.

## Context
Until now there was only a portable folder for Windows, built on the office tower. afc's laptop (Windows on ARM64) is the only machine where a person tests OkularInk. A macOS version can only be built on a Mac.

## Decision
`.github/workflows/installers.yml` builds everything, installs each package on a fresh machine and opens a PDF with it. It runs only by hand or for a version tag.

| System | Package | Made with |
|---|---|---|
| Windows ARM64, x86_64 | `setup.exe` for the current user | cross build of ADR 0004, NSIS |
| Linux x86_64, ARM64 | Flatpak bundle | KDE's own list of libraries for Okular (`.flatpak-manifest.json`) |
| macOS ARM64, x86_64 | `.dmg` | Craft, KDE's build tool; both on an Apple chip, because KDE's ready-made tools for Intel contain ARM64 programs |

On Linux the program is now called `org.okularink.OkularInk` (Flatpak and Wayland require that the file names match), and it registers for the same file types as Okular.

## Alternatives considered
- Packages for each Linux distribution (deb, rpm): one per distribution and version, and Okular's plugin files would collide with an installed Okular.
- Compiling on afc's laptop: about 5 GB of free memory, and no Mac.

## Consequences
- Nothing is signed with a paid certificate, so Windows and macOS show a warning at the first start.
- macOS minutes count ten times against the free GitHub minutes of a private repository, so macOS is not built by default.
- Windows x86_64 mixes the GCC of Arch with the C++ library of MSYS2. `check-dlls.py` stops the build if they do not fit together.
- Libraries come from KDE, MSYS2 and Arch in their newest version, so a later build can differ or fail.
