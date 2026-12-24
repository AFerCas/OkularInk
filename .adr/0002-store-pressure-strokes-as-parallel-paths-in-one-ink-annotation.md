# 0002. Store a pressure-sensitive stroke as many thin paths in one PDF ink annotation

- Status: Proposed
- Date: 2026-12-24
- Origin: Agent
- Source: Taken by the coding agent; written down in `OKULARINK.md`, "Ink on PDFs": "One stroke = one ordinary `Okular::InkAnnotation`, whose ink paths are the lanes from `ink/inkbrush.h`".
- Decided by: coding agent. Not yet confirmed by an engineer.

The code already implements this decision. The status stays Proposed until an engineer confirms it.

## Context
A pen stroke gets wider and narrower with pressure. A PDF ink annotation, the standard way to store freehand drawing in a PDF, can hold many paths but only one line width for all of them. The strokes should also look right in other PDF readers.

The code affected is `ink/inkbrush.h` and `ink/inkbrush.cpp` (stroke shape) and `part/inkengine.cpp` (creates the annotation).

## Decision
One stroke is one ordinary PDF ink annotation. It holds many thin parallel paths, called lanes, that share one pen width and together cover the varying width of the stroke. A translucent stroke (opacity below 1) is always a single path of constant width.

The exception exists because Poppler, the PDF library Okular uses, blends every path on its own. Overlapping translucent paths would darken each other (comment at the top of `ink/inkbrush.cpp`).

## Alternatives considered
None recorded as a comparison. The companion app did it differently: its own drawing instructions (an appearance stream) plus the full stroke as JSON in a custom `/OkInk` key (its ADR 0003).

## Consequences
- Other PDF readers should show the strokes, because nothing in the format is specific to OkularInk.
- Undo, move, delete and saving are Okular's own functions (`OKULARINK.md`).
- Translucent strokes, such as the highlighter, do not vary in width with pressure.
- The original pen points and pressure values are not stored in the PDF. A saved stroke cannot be recalculated later with another pen or other settings.
- `Ink::paint` must draw exactly as Poppler does: butt caps (flat line ends), miter joins (pointed corners) and one width. Otherwise the screen and the saved PDF differ.
- Annotations made by OkularInk have a unique name starting with `okularink-`.
- The fork's code does not read the companion app's `/OkInk` data.

Nothing has been compiled so far. The display in Okular and in other PDF readers is untested.

## Open questions
- Does an engineer confirm this decision, including the constant width of translucent strokes?
- Do other PDF readers show the strokes correctly? Which ones matter is not stated.
- Do PDFs already annotated with the companion app need support? Not stated.
