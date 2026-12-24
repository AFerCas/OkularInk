# 0003. Show handwritten notes as a second kind of tab in the Okular window

- Status: Proposed
- Date: 2026-12-24
- Origin: Agent
- Source: Taken by the coding agent; written down in `OKULARINK.md`, "Notes canvas": "A second kind of tab in the shell: `CanvasPart`", and in `conf/okular.kcfg`: "OkularInk: notes and documents share one window".
- Decided by: coding agent. Not yet confirmed by an engineer.

The code already implements this decision. The status stays Proposed until an engineer confirms it.

## Context
OkularInk has a canvas for handwritten notes besides the pens for PDFs. In the companion app it was part of a separate program, and afc found two apps annoying ([0001](0001-fork-okular-instead-of-companion-app.md)).

Okular consists of a shell (the window with its tabs, `shell/`) and a part (the document view inside a tab, `part/`). A part is a KDE component that can be embedded in a window.

## Decision
A note is a second kind of tab: `CanvasPart` (`ink/canvaspart.h`), next to Okular's document part. Notes are saved as `*.okink.json`, the companion app's file format. Files open in tabs by default: `ShellOpenFileInTabs` in `conf/okular.kcfg` is `true`, while Okular's default is `false`.

## Alternatives considered
None recorded.

## Consequences
- Notes and documents share one window.
- `shell/shell.cpp` chooses the kind of tab by the file name ending `.okink.json`. A note renamed to another ending is not recognised as a note.
- The shell now handles two kinds of tab. `CanvasPart` implements the interfaces the shell expects from a document (`KDocumentViewer`, `Okular::ViewerInterface`), and presentation, printing and search are not available in notes. Changes to the shell in new Okular releases must be checked for both kinds.
- The new default changes how OkularInk behaves for all documents, not only notes. It remains a setting.
- The companion app's note files can be opened. Unknown keys, such as its precomputed outlines in `polys`, are ignored when reading (`OKULARINK.md`).
- A PDF page placed in a note is stored as file path and page number, not as a copy. The note depends on that PDF staying available.

Nothing has been compiled so far, so none of this has been tested in the running program.

## Open questions
- Does an engineer confirm this decision, including tabs as the default?
- Must the companion app still be able to show notes saved by the fork? The fork does not write `polys`, which the companion app's code uses. Not stated and not tested.
