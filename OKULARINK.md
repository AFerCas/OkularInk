# OkularInk

Fork of Okular 26.12.0 with pressure-sensitive pens, a notes canvas and its own name and icon. Never merged upstream.
Keep changes to existing Okular files small and marked with `// OkularInk`, so new Okular releases can be merged.

## Ink on PDFs
One stroke = one ordinary `Okular::InkAnnotation`, whose ink paths are the lanes from `ink/inkbrush.h` and whose
style holds colour, pen width (`Lanes::penWidth`) and opacity. Undo, move, delete and saving are Okular's own.
Poppler draws every ink path with butt caps, miter joins and one width; `Ink::paint` must do the same.
Ink annotations made by OkularInk have a unique name starting with `okularink-`.

## Notes canvas
A second kind of tab in the shell: `CanvasPart` (a KParts::ReadWritePart that also implements KDocumentViewer and
Okular::ViewerInterface). File `*.okink.json`, format as in the earlier companion app:
`{"version":1,"title":str,"background":"plain|lined|grid|dots","strokes":[{"id","tool","color","opacity","size",
"points":[[x,y,pressure]]}],"items":[{"id","type":"pdf","path","page","x","y","w","h"} | {"id","type":"image","data":"data:image/png;base64,..","x","y","w","h"} |
{"id","type":"text","text","size","color","x","y","w","h"}]}`. Lengths and font sizes are points, the height of a text is computed.
Written only when used: `"bold":true` of a text, `"angle"` of an item (degrees clockwise around the middle of its rectangle),
`"nibTurn"` of a stroke (degrees the edge of the fountain pen was turned), `"paper"` (`"black"` or a colour such as `"#1e1e1e"`). A line of a text that starts with
`• ` is a bullet and has a hanging indent.
Every element keeps the JSON it was read from and is written back unchanged until somebody edits it; then only what changed is
replaced (and `polys`, outlines the companion app computed from the points, is dropped). A `version` other than 1 is not opened.
Saving (`CanvasPart::slotAutosave`, reasons in `.adr/0006`): in another thread, never over a file that another program changed or
moved. A note without a file goes to `<local app data>/unsaved-notes` (`NoteDraft`), offered at the next start after a crash.
Text that is still being typed is saved too (`CanvasDocument::setOpenText`), without an undo step.
A note has no side panel; `Shell` remembers whether the other tabs had one. New notes are saved in `Documents/OkularInk`. Every change goes through one `QUndoCommand` of `CanvasDocument`.

## Rules while writing
- Nothing is compiled until the tower is available: use only Qt 6.12 / KF 6.33 / C++20 API you are certain of, check every
  signature against the headers in this tree, and keep code simple. Strings use QStringLiteral/QLatin1String
  (the project forbids implicit casts from const char*), signals use Q_EMIT, slots Q_SLOTS.
- No installs, no compiling, no network, no windows, no deletes, no commits. Edit only your own files.
- FineNotes is GPL and only a feature reference: do not copy its code.
