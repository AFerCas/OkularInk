# 0006. Save handwritten notes automatically, but never over a file changed elsewhere

- Status: Proposed
- Date: 2026-12-24
- Origin: Chat (the wish), agent (the design)
- Source: afc asked for a canvas as good as OneNote or FineNotes: "I just want better/improved functionalities for the canvas"
- Decided by: coding agent. Not yet confirmed by an engineer.

## Context
OneNote and FineNotes have no save button. A note is a plain file (`*.okink.json`) that another program or a sync service may change at the same time.

## Decision
- A note that has a file is saved four seconds after the last change, at the latest 30 seconds after the first one if writing never pauses, and also when the program loses focus, when its tab is left, and before the window asks anything on closing. Never in the middle of a stroke.
- Text that is still being typed is saved as well. The editor stays open and undo gets no extra step.
- The JSON is built and written in another thread. The file is compared with the version last read or written before the work starts and again directly before it is replaced.
- If the content differs, nothing is written until Ctrl+S decides. If the file is gone, it is not created again; Ctrl+S decides. If it cannot be read or written, for example because a sync service holds it, that is an error and no conflict.
- After an error or a missing file it tries again after 5 seconds, then at doubled intervals up to 5 minutes. The note shows a line, its tab a warning icon.
- A new note without a file is kept as a draft in the local application data folder. A lock file per draft tells whether its program still runs, so windows and programs do not mix. After a crash the next start offers to open or delete it. Saving, discarding or undoing everything removes it.
- Every element keeps the JSON it was read from and is written back unchanged until it is edited. A note with a `version` other than 1 is refused.

## Alternatives considered
- Saving only by hand, as before: changes are lost when the program ends unexpectedly.
- Saving in the interface thread: measured with 4,000 strokes 243 ms, with four large images more than a second. In another thread the longest pause was 5 ms.

## Consequences
- Closing a note that has a file no longer asks whether to discard changes. Undo works only as long as the note is open. A new note still asks for a name.
- A note whose file was changed by another program is not saved anywhere until somebody decides. After a crash in that state the changes since then are lost.
- Between the last comparison and the replacement of the file remains a gap of a few milliseconds.
- PDFs are not affected, they are saved by hand as in Okular.

## Open questions
- Does an engineer confirm this decision?
