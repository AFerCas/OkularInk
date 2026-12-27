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
`"markdown":true` of a text: `text` is Markdown and is shown rendered (`ink/markdown.cpp`, reasons in `.adr/0009`). New texts have it, a text
without the key is shown as it is. Code blocks between ``` lines are rendered in every text. `text` always holds the source as it was typed.
Every element keeps the JSON it was read from and is written back unchanged until somebody edits it; then only what changed is
replaced (and `polys`, outlines the companion app computed from the points, is dropped). A `version` other than 1 is not opened.
Saving (`CanvasPart::slotAutosave`, reasons in `.adr/0006`): in another thread, never over a file that another program changed or
moved. A note without a file goes to `<local app data>/unsaved-notes` (`NoteDraft`), offered at the next start after a crash.
Text that is still being typed is saved too (`CanvasDocument::setOpenText`), without an undo step.
A note has no side panel; `Shell` remembers whether the other tabs had one. New notes are saved in `Documents/OkularInk`. Every change goes through one `QUndoCommand` of `CanvasDocument`.

### Names and links
F2 or a double click on the tab renames the file of a note (`Shell::startRename`, `CanvasPart::renameNote`, `CanvasDocument::rename`).
A symbol in a PDF keeps the path from when the note was made. So the note remembers its earlier file names in `"formerNames":["Note 1.okink.json"]`,
and `NoteLink::resolve` looks for them in the folder of the link when the file itself is missing. The PDF is never changed for a new name.
An earlier name is not given to another note while the first one has it, also not to new ones. A copy made with "Save As" has no earlier names.
Resting the mouse on a symbol shows the present name (`NoteSymbol::toolTip`).

## Views side by side
`Shell` holds one or more tab widgets in a `QSplitter` (`m_panes`, left to right); `m_tabs` holds the tabs of all of them in that order.
`activeTab()` is the current tab of the view touched last; menus, tools and the sidebar are its own. Reasons in `.adr/0007`.
- A tab dragged out of the tab bar goes to a new view (edge) or into another view (middle). This is not `QDrag`, so pen and finger can do it too.
- Files dropped from outside: at an edge every file gets a view, in the middle a tab. All views get the same width when one is added or removed.
- One PDF can be open twice (File > Show This File Twice, dragging its only tab to an edge, or dropping it again); each view is a document
  of its own, and after saving one the other reloads. A note is never open twice.
- Nothing may move when the pen changes sides: beside a document the sidebar stays, and an empty row replaces the annotation toolbar.

## Rules while writing
- Nothing is compiled until the tower is available: use only Qt 6.12 / KF 6.33 / C++20 API you are certain of, check every
  signature against the headers in this tree, and keep code simple. Strings use QStringLiteral/QLatin1String
  (the project forbids implicit casts from const char*), signals use Q_EMIT, slots Q_SLOTS.
- No installs, no compiling, no network, no windows, no deletes, no commits. Edit only your own files.
- FineNotes is GPL and only a feature reference: do not copy its code.
