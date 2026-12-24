# 0001. Make OkularInk a fork of Okular instead of a companion app

- Status: Accepted
- Date: 2026-12-24
- Origin: Chat
- Source: afc: "Can you create these things in a fork of Okular app? Call it OkularInk and set a cool logo (like that of okular with a pen)."
- Decided by: afc

Supersedes ADR 0001 of the earlier companion app, "Build a companion app instead of an Okular plug-in or fork". It is in a separate repository on afc's laptop: `C:\Users\Startklar\OkularInk\.adr\0001-companion-app-instead-of-okular-plugin-or-fork.md`.

## Context
Okular is KDE's document viewer. OkularInk adds pressure-sensitive pens for PDFs and a canvas for handwritten notes. Its first version was a separate program that shared only the PDF file with Okular.

afc gave these reasons for changing that (paraphrased, not quoted):

- The companion app's Open PDF dialog felt weird and buggy.
- It had a generic globe logo.
- Screenshots were not possible in the app.
- The cursor should be like the one in FineNotes or OneNote.
- Two apps are annoying.

## Decision
OkularInk is a fork of Okular 26.12.0: a modified copy of its source code with its own name and logo. It replaces the companion app. It is never merged into the official Okular repository; afc had set this constraint earlier.

## Alternatives considered
- Keep the companion app: rejected by afc for the reasons above.
- Okular plug-in: not recorded as discussed again. The companion app's ADR 0001 rejected it because no way to add annotation tools from outside was found in the Okular sources that could be read.

## Consequences
- Pens, notes and Okular's own functions are in one program.
- New Okular releases have to be merged by hand. `OKULARINK.md` therefore asks for small changes to existing Okular files, marked `// OkularInk`. Commit `823ee2c` holds the unmodified 26.12.0 sources, so `git diff 823ee2c` shows everything the fork changed.
- We have to build Okular ourselves, also for Windows. See [0004](0004-cross-build-windows-version-on-linux.md).
- The fork is set up to stay apart from an installed Okular: it has its own program name (`shell/CMakeLists.txt`), D-Bus names, used for messages between programs (`shell/okular_main.cpp`), and Windows app ID (`shell/main.cpp`). Crash reports are not sent to KDE (`shell/main.cpp`).
- Nothing has been compiled so far, so it is not yet shown that the fork solves the problems listed above.

## Open questions
- Who merges new Okular releases, and how often? Not stated.
- What happens to the companion app's repository? Not stated. Its ADR 0001 still says `Accepted` and does not link here.
