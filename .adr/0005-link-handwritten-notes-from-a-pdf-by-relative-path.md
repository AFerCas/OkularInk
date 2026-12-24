# 0005. Link a handwritten note from a PDF with an ordinary note annotation and a relative path

- Status: Proposed
- Date: 2026-12-24
- Origin: Chat (the wish), agent (the design)
- Source: afc asked for a handwritten note on the PDF being worked on, "Maybe via a note symbol that redirects me to the canvas with my handwritten annotations?"
- Decided by: coding agent. Not yet confirmed by an engineer.

## Context
A note is a file of its own (`*.okink.json`) and opens in its own tab ([0003](0003-notes-canvas-as-second-tab-type.md)). PDF pages have a fixed size, so an endless canvas cannot be part of a page.

## Decision
The symbol is an ordinary PDF note annotation. Its text is "Handwritten note" and, on the last line, the path of the note file relative to the folder of the PDF. New notes are created in "<PDF name> notes" beside the PDF. `ink/notelink.cpp` writes and reads the link and refuses every path that leaves the folder of the PDF, because PDFs come from anywhere.

## Alternatives considered
None recorded by afc. The agent did not build an embedded copy of the note inside the PDF.

## Consequences
- Other PDF readers show the symbol and the path, but cannot open the note.
- PDF and notes folder must be moved together. "Save as" in another folder does not take the notes along.
- Deleting the symbol, or undoing it, leaves the note file.
- The PDF must be saved for the symbol to stay.

## Open questions
- Does an engineer confirm this decision?
