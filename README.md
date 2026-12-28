# OkularInk

A fork of [Okular](https://okular.kde.org) 26.12.0, KDE's document viewer, for writing by hand on PDFs and in notes, in one window. The original README is in [README.okular.md](README.okular.md).

## What is new

- **Pens inspired by FineNotes** (no FineNotes code is used): ballpoint, fountain pen, pencil, marker and highlighter, all pressure-sensitive, plus an eraser that rubs out only the ink under its tip and a lasso. Strokes are saved as standard PDF ink annotations, so other PDF viewers can show them.
- **Built-in canvas** for handwritten notes, opened as a tab next to your PDFs: plain, lined, grid or dotted paper in several colours, shapes drawn by hand and held become clean, images, text and autosave.
- **Markdown in canvas text**, including code blocks.
- **Notes linked to PDFs**: a small symbol in the PDF opens the handwritten note.
- **Side by side**: drag a tab or a file to the left or right edge, or show one PDF twice.

| Shortcut | Action |
|---|---|
| `F2`, or double click on the tab | Rename a note |
| `Ctrl+Shift+M` | Markdown on or off for a text |
| `Ctrl+Shift+K` | Code block |
| `Ctrl+B` / `Ctrl+D` | Bold / duplicate |
| `Ctrl+9` | Fit the note to the window |

Notes are `*.okink.json` files, saved in `Documents/OkularInk` by default.

## Install on Windows

There is no ready-made download yet: build the portable folder once, then register it. Windows on ARM64 is the main target.

**1. Build** on a Linux machine with Docker, in an empty working folder. This downloads the Qt and KDE libraries from MSYS2.

```bash
git clone git@github.com:AFerCas/OkularInk.git src
mkdir -p out/clangarm64
docker build -t okularink-build src/packaging/build
docker run --rm --user $(id -u):$(id -g) -e JOBS=8 \
  -v $PWD/src:/src:ro -v $PWD/out:/out -v $PWD/out/clangarm64:/clangarm64 \
  okularink-build bash -c "python3 /src/packaging/build/sysroot.py arm64 /out/msys2 && \
    /src/packaging/build/build-windows.sh arm64 /src /out/build /out/OkularInk"
```

For an Intel or AMD PC, replace `arm64` with `x86_64` and `clangarm64` with `ucrt64`. That version is less tested.

**2. Install**: copy `out/OkularInk` to the PC, for example to `C:\Users\<you>\OkularInk-arm64`, and run this in that folder:

```powershell
powershell -ExecutionPolicy Bypass -File register.ps1
```

This adds OkularInk to the Start menu and to "Open with" for PDFs. It needs no admin rights and does not change your default PDF app. You can also start `bin\okularink.exe` directly.

**Update**: close OkularInk, replace the folder with the new build and run `register.ps1` again if the path changed.
**Uninstall**: run `register.ps1 -Uninstall`, then delete the folder.

## Development

- [OKULARINK.md](OKULARINK.md): design and file format. [.adr/](.adr): why things are built this way.
- Linux build and tests, inside the same container: `packaging/build/build-linux.sh` and `packaging/build/test-linux.sh`.

## License

GPL, like Okular; see [LICENSES/](LICENSES). OkularInk is not an official KDE project.
