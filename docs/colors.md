# Colored text and highlights

Markdown has no colors of its own. Marknote writes them as an HTML span with a
CSS color, on one line, around the text:

```
Ship it <span style="color:red">today</span>, not
<span style="background-color:yellow">tomorrow</span>.
```

One span can have both (`style="color:red;background-color:yellow"`). The
Markdown in it works as anywhere: bold, links, comments.

## Colors

| Color | Written for text | Written for highlights | Also read as it |
|---|---|---|---|
| Gray | `gray` | `lightgray` | `grey`, `darkgray`, `silver`, `dimgray`, `slategray` … |
| Brown | `sienna` | `tan` | `brown`, `peru`, `saddlebrown`, `chocolate`, `wheat` |
| Orange | `darkorange` | `orange` | `coral`, `peachpuff` |
| Yellow | `goldenrod` | `yellow` | `gold`, `khaki`, `darkgoldenrod`, `lightyellow` |
| Green | `seagreen` | `lightgreen` | `green`, `darkgreen`, `forestgreen`, `limegreen`, `lime` … |
| Blue | `royalblue` | `lightblue` | `blue`, `navy`, `darkblue`, `steelblue`, `dodgerblue`, `skyblue` … |
| Purple | `mediumpurple` | `plum` | `purple`, `violet`, `indigo`, `orchid`, `lavender` … |
| Pink | `deeppink` | `pink` | `hotpink`, `lightpink`, `magenta`, `fuchsia` |
| Red | `red` | `salmon` | `crimson`, `darkred`, `firebrick`, `tomato`, `lightcoral` |

The names written can be read on a light and on a dark page in apps that take
them literally. Marknote shows each in a shade that suits its own theme, light
or dark, so the note does not have to change with it.

Only spans with these colors and nothing else in their `style` count, also when
written by hand (any case and quotes, `background` for `background-color`). The
web app shows all other HTML as text, as before; the desktop shows what Qt can
show of it.

## Where the spans go

A span is on one line, like the markers of comments and suggestions
([review.md](review.md)). Coloring more than that makes one span for each
paragraph, list item and table cell. It also makes several where Markdown needs
it: a span never crosses the end of bold text, a link, a comment or a
suggestion. Bold text that has the color as a whole is in the span; the text of
a link has the span in the brackets.

Not colored: code blocks, formulas over several lines, rules, comments
(`<!-- … -->`), the cells of a database, attachments, and what a line begins
with (`- [ ]`, `##`, `> [!NOTE]`) or a to-do ends with (its dates and id).

## In the editors

The tags are hidden while the text is edited, as review markers are, and edits
keep them whole ("Editing around markers" in [review.md](review.md)): typing at
the end of a colored text goes on in its color, typing over all of it keeps the
color, Enter in it makes two spans, and a span with nothing left in it goes. The
Markdown source shows them, and so does an item of a to-do block on the desktop
while it is edited.

- The toolbar's color button has the palette, for the selected text or the word
  at the cursor.
- The menu of a block's handle has the colors for all of the block (or the
  blocks selected). On the desktop they are also in *Edit › Format* and in the
  right-click menu.
- <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>H</kbd> uses the last color again, or
  takes it off where the text has it already (as in Notion).

A color cannot be a suggestion: while suggesting, the apps say so.

## Elsewhere

- **GitHub** removes the `style` and shows the words as ordinary text.
- **Obsidian** shows the colors.
- An app or viewer that does not allow HTML may show the tags as text, and a
  plain text editor always does.
- In a **linked Google Doc** the words are there without the color, and the note
  keeps it when the Doc is edited ([gdocs.md](gdocs.md)).
- Word counts, links to blocks and changes of case leave the tags out.

Both apps follow the same rules: `src/colors.cpp` and `web/src/colors.js`, with
shared cases in `src/autotests/data/colors.json`.
