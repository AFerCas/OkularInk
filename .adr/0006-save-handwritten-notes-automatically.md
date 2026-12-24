# 0006. Save handwritten notes automatically, but never over a file changed elsewhere

- Status: Proposed
- Date: 2026-12-24
- Origin: Chat (the wish), agent (the design)
- Source: afc asked for a canvas as good as OneNote or FineNotes: "I just want better/improved functionalities for the canvas"
- Decided by: coding agent. Not yet confirmed by an engineer.

## Context
OneNote and FineNotes have no save button. A note is a plain file (`*.okink.json`) that another program or a sync service may change at the same time.

## Decision
A note that already has a file is saved four seconds after the last change, when its tab is left and when it is closed. Before each saving the file is compared with the version last read or written. If it differs, nothing is written, a line in the note says so, and saving by hand asks which version to keep. A new note without a file still asks for a name when closed.

## Alternatives considered
- Saving only by hand, as before: changes are lost when the program ends unexpectedly.

## Consequences
- Closing a note no longer asks whether to discard changes. Undo works only as long as the note is open.
- PDFs are not affected, they are saved by hand as in Okular.

## Open questions
- Does an engineer confirm this decision?
