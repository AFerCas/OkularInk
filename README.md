# OkularInk

A fork of [Okular](https://okular.kde.org) 26.12.0, KDE's document viewer, for writing by hand on PDFs and in notes, in one window. The original README is in [README.okular.md](README.okular.md).

## What is new

- **Pens inspired by FineNotes** (no FineNotes code is used): ballpoint, fountain pen, pencil, marker and highlighter, all pressure-sensitive, plus an eraser that rubs out only the ink under its tip and a lasso. Strokes are saved as standard PDF ink annotations, so other PDF viewers can show them.
- **Built-in canvas** for handwritten notes, opened as a tab next to your PDFs: plain, lined, grid or dotted paper in several colours, shapes drawn by hand and held become clean, images, text and autosave.
- **Markdown in canvas text**, including code blocks.
- **Notes linked to PDFs**: a small symbol in the PDF opens the handwritten note.
- **Side by side**: drag a tab or a file to the left or right edge, or show one PDF twice.
- **Installers** for Windows, Linux and macOS, on Intel/AMD and ARM64 (see the note on testing below). On Linux, OkularInk now registers as a program for PDFs and the other file types of Okular.

| Shortcut | Action |
|---|---|
| `F2`, or double click on the tab | Rename a note |
| `Ctrl+Shift+M` | Markdown on or off for a text |
| `Ctrl+Shift+K` | Code block |
| `Ctrl+B` / `Ctrl+D` | Bold / duplicate |
| `Ctrl+9` | Fit the note to the window |

Notes are `*.okink.json` files, saved in `Documents/OkularInk` by default.

## Install

> **Used by a person so far: only Windows on ARM64**, by one person in daily use, and with the portable folder, not yet with the new installer. **Nobody has used the builds for Windows x86_64, Linux and macOS, and nobody has tried a pen on them.**
>
> What has been checked automatically, for all six files: on a fresh machine at GitHub, the file installs and the program opens a PDF. On Windows also updating and uninstalling.

Download the file for your system from [Releases](https://github.com/AFerCas/OkularInk/releases). If there is no release yet, take it from the latest successful run under [Actions](https://github.com/AFerCas/OkularInk/actions) (kept for 3 days), or build it yourself. OkularInk can be installed next to the original Okular.

| System | File | How |
|---|---|---|
| Windows 11, ARM64 | `…-windows-arm64-setup.exe` | Run it. No admin rights needed. |
| Windows 10/11, Intel or AMD | `…-windows-x86_64-setup.exe` | Run it. No admin rights needed. |
| Linux, Intel or AMD | `…-linux-x86_64.flatpak` | `flatpak install --user <file>` |
| Linux, ARM64 | `…-linux-arm64.flatpak` | `flatpak install --user <file>` |
| macOS, Apple chip | `…-macos-arm64.dmg` | Open it and drag OkularInk to Applications. |
| macOS, Intel | `…-macos-x86_64.dmg` | Open it and drag OkularInk to Applications. |

- **First start on Windows and macOS**: there is no paid certificate, so the system shows a warning. Windows: "More info", then "Run anyway". macOS: try to open it once, then System Settings > Privacy & Security > "Open Anyway".
- **Linux** needs [Flatpak](https://flatpak.org/setup/). The KDE libraries are downloaded from Flathub during the installation.
- **Update**: close OkularInk and install the new file in the same way. Your notes and settings stay.
- **Uninstall**: Windows: Settings > Apps. Linux: `flatpak uninstall org.okularink.OkularInk`. macOS: move the app to the Trash.

## Build it yourself

- **All systems, on GitHub**: `gh workflow run installers.yml -f systems="windows linux macos"`. A tag such as `v1.0` also puts the installers in a draft release.
- **Windows**, on Linux with Docker: `packaging/build/Dockerfile`, `sysroot.py` and `build-windows.sh`; the exact commands are in [installers.yml](.github/workflows/installers.yml). Without the installer, copy the finished folder to the PC and run `register.ps1` in it.
- **Linux**: `packaging/linux/build-flatpak.sh OkularInk.flatpak` (needs `flatpak-builder`).
- **macOS**: `packaging/macos/build-macos.sh <empty folder> OkularInk.dmg [arm64|x86_64]` (needs a Mac with an Apple chip and Xcode's command line tools).

## Development

- [OKULARINK.md](OKULARINK.md): design and file format. [.adr/](.adr): why things are built this way.
- Linux build and tests, inside the same container: `packaging/build/build-linux.sh` and `packaging/build/test-linux.sh`.

## License

GPL, like Okular; see [LICENSES/](LICENSES). OkularInk is not an official KDE project.
