# 0007. Show files side by side as a row of equally wide views in one window

- Status: Proposed
- Date: 2026-12-27
- Origin: Chat (the feature), agent (the details)
- Source: afc: "I would like to have the opportunity to drag the file or note to the screen and have 2 files open in the same view (like what vscode does with the scripts)"; "it would be nice to drop more files in, and therefore each of the files get's assigned its space (its equal percentage of the space). But yeah, main use case is 2 files (like the same paper twice or an exercise sheet and my note answering it)".
- Decided by: afc asked for the feature. The details below are the coding agent's and not yet confirmed by an engineer.

## Decision
- The window holds a row of views, each with its own tabs. Adding or removing a view gives all of them the same width.
- Menus, tools and sidebar belong to the view touched last. The switch happens before the touch is delivered, so the first stroke already uses the right pen.
- Dragging a tab is done with ordinary mouse events, not with the drag and drop of the system.
- The same PDF twice means two independent documents. The one without changes reloads when the other is saved.
- A note cannot be shown twice, because both copies would save themselves over each other.

## Alternatives considered
- Views above each other as well, as in VS Code: left out, "equal percentage" is clear only for a row.
- Two views on one document object: would share unsaved ink at once, but Okular's part owns its document, so it needs large changes to Okular files.

## Consequences
- If both views of one PDF have unsaved ink, saving the second one brings Okular's warning that the file was changed by another program.
- Tabs cannot be dragged from one OkularInk window to another.
- The arrangement is not remembered after closing the program.
