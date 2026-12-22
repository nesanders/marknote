# Callouts and toggles

Both are quotes whose first line says what they are, so a note stays plain
Markdown and any other app shows at least a quote:

```markdown
> [!NOTE]
> Bring the signed form.

> [!toggle]- What if it rains?
> We move to the **hall**.
>
> - Doors open at 9
```

A **callout** is a tinted box with an icon. GitHub shows the five types as
"alerts", and Obsidian knows them too. A **toggle** is a line with an arrow that
folds what is under it away. Whatever a quote can hold (lists, code, tables,
other callouts and toggles) can be in either.

## The marker line

The first line of the quote is

```
[!type]fold title
```

| Part | |
| --- | --- |
| `type` | A letter, then letters, digits, `-`, `_` or `\|`. Upper and lower case are the same. |
| `fold` | `-`: starts folded, `+`: can be folded, starts open, nothing: cannot be folded. A toggle can always be folded (without a mark it starts open). |
| `title` | The rest of the line, inline Markdown. In a toggle it may begin with `# ` … `###### `: a heading that folds. |

After `]` or the fold mark comes a space or the end of the line, else it is
ordinary text. So is a marker on any other line of a quote.

Types:

| Type | Look | Also written (Obsidian) |
| --- | --- | --- |
| `NOTE` | blue, "i" | `info`, `todo`, `abstract`, `summary`, `tldr`, `example`, `quote`, `cite`, and any other word |
| `TIP` | green, light bulb | `hint`, `success`, `check`, `done` |
| `IMPORTANT` | purple, "!" in a bubble | `question`, `help`, `faq` |
| `WARNING` | amber, triangle | `attention` |
| `CAUTION` | red, octagon | `danger`, `error`, `bug`, `failure`, `fail`, `missing` |
| `toggle` | no box: an arrow and the title | |

The word in the file stays as it was written until the type is changed.

A callout has a **title** when there is text for one or when it can be folded
(then something must be left to see: without text it says "Note", "Tip" …). New
callouts have none: GitHub draws the box only when `[!NOTE]` is alone on its line.

The line after the marker line is the content's first line. No blank quote line
(`>`) is needed between them; one is written only before a divider, which would
turn the marker line into a heading.

## What is folded

The mark in the file is how a note is first shown. Opening or folding one is not
an edit: nothing is saved, synced or put in the version history, and it works in
Viewing mode. Each device remembers it for each note, by the type, the title and
its place among those with the same title (300 notes, the ones used last). For
notes in encrypted notebooks it is only remembered until the app is closed or, on
the desktop, the note is. One that is made in the app is open for whoever makes it.

Finding text, going to a comment, or anything else that puts the caret in folded
content opens it.

## Editing

| | |
| --- | --- |
| `/callout`, `/tip`, `/toggle` … | A new one. "Toggle heading" has a heading for a title. |
| `[!note]` and a space in a quote | Makes it a callout (`[!toggle]`: a toggle). |
| A callout's icon | A menu: the type, "Can Be Folded", "Remove Callout". |
| The arrow, or Ctrl+Enter in the title | Folds or opens. |
| Enter in a title | Goes on in the content. In a folded toggle: a new toggle below. In an empty title: the toggle goes. |
| Enter in an empty last line of the content | Goes on below. |
| Backspace at the start | Takes the box or the toggle away and leaves its content. |
| Up and Down | Pass folded content. |

## Google Docs

The marker line is not in the Doc. A title is a paragraph of its own; it and the
content are indented, as quotes are (docs/gdocs.md). The Doc has no folding:
everything is there.

## Where it is

`web/src/callouts.js` and `src/calloutblock.{h,cpp}` read the marker line the same
way; `src/autotests/data/callouts.json` has the cases both are tested with.
