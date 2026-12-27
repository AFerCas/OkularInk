# 0009. Show typed texts of notes as Markdown with a small renderer of our own

- Status: Proposed
- Date: 2026-12-27
- Origin: Chat (the feature), agent (the details)
- Source: afc: "would it be possible to have also markdown support directly in the notes? In particular, if I want to type in code, it would be nice to have a code block rendered".
- Decided by: afc asked for Markdown and code blocks. The details below are the coding agent's and not yet confirmed by an engineer.

## Decision
- A text shows its source while it is edited and is rendered when editing ends. The file keeps the source.
- `"markdown": true` is saved per text. New texts have it. Texts without the key look as before, because `# Carreguem les sèries` in an existing note is a comment in R, not a heading. It can be switched for each text.
- Code blocks between ``` lines are rendered in every text, also without the key.
- `ink/markdown.cpp` lays the text out itself with QTextLayout: headings, lists, bold, italic, struck out, inline code, links as text, rules and code blocks. Line breaks stay where they were typed.
- One function computes the height and paints, so the screen, the selection and the PDF export agree.
- HTML is shown as typed text and a picture as its description. Nothing is loaded.

## Alternatives considered
- `QTextDocument::setMarkdown`: joins lines that are not separated by an empty line, which changes notes people typed line by line. It has no background with inner spacing for a code block, no colours for code, and no indent for wrapped code. HTML and pictures have to be switched off separately. Texts would also get other line heights than the existing layout.
- KSyntaxHighlighting for the colours: knows many languages, but is one more library to build for Windows ARM64. A few rules are enough for R and Python.

## Consequences
- Tables, quotes, footnotes and formulas are not rendered; they stay as typed.
- The colours are simple. Languages other than R and Python get comments, strings, numbers and common keywords at best.
- The size of a text can change when editing ends, because the source and the rendered text need different heights.
