# 0008. Renamed notes remember their earlier file names, so links in PDFs keep working

- Status: Proposed
- Date: 2026-12-27
- Origin: Chat (the feature), agent (the design)
- Source: afc: "I would also like to rename the notes [...] (both either by doubleclicking on it or by clicking F2 [...]). I would also like to see the name of the note when I scroll on top of it in the original PDF".
- Decided by: afc asked for the feature. The design is the coding agent's and not yet confirmed by an engineer.

## Context
The symbol in a PDF holds the path of the note file ([0005](0005-link-handwritten-notes-from-a-pdf-by-relative-path.md)). Renaming the file would break it.

## Decision
Renaming changes the file name. The note file keeps its earlier names in `formerNames`. If the file a symbol names is missing, OkularInk looks in the same folder for the note that once had that name. The name is typed directly on the tab; touching anything else accepts it, Esc does not.

## Alternatives considered
- Change the path in the PDF: works only for PDFs that are open, and leaves them unsaved.
- Change only the title inside the note: links stay valid, but the file in Explorer keeps the old name.

## Consequences
- Links survive renaming with the PDF closed, and moving the PDF together with its notes folder.
- Other PDF readers, and the list of annotations in the sidebar, still show the path from when the note was made.
- A note renamed only in Explorer is not found any more.
- An earlier name of one note cannot be given to another note in the same folder.
