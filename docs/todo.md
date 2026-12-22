# To-do blocks

A to-do block is a checklist with its own Done section. Ticking an item moves it
into Done (collapsed by default) and stamps the day it was completed. A note can
hold any number of to-do blocks. The format is plain Markdown plus one HTML
comment, so it reads well in any editor and on GitHub, and the desktop app and
the web app share it exactly.

```markdown
<!-- marknote-todo -->
- [ ] Book flights
- [ ] Renew passport 📅 2026-12-01

<details>
<summary>Done (2)</summary>

- [x] Pack charger ✅ 2026-11-25
- [x] Buy adapter 📅 2026-11-20 ✅ 2026-11-24

</details>
```

## Structure

1. **Marker**: a line that is exactly `<!-- marknote-todo -->`, optionally with
   options: `<!-- marknote-todo sort=due -->`. Unknown options are kept.
2. **Open list**: the task list that follows (blank lines between are allowed).
   It may be empty.
3. **Done section** (optional, written once anything is done): `<details>`,
   `<summary>Done (n)</summary>`, a blank line, the done task list, a blank
   line, `</details>`. The count is rewritten on every change.

The block ends after `</details>`, or after the open list when there is no Done
section. Anything else ends the block early; what was read so far is still a
valid block.

An **item** is a task line (`- [ ]`, `- [x]`, also `*`/`+` bullets) plus the
lines that belong to it and travel with it: lines indented deeper than the
first item (notes, sub-items, even when they are task lines themselves), lazily
wrapped lines, and blank lines inside the list. A sub-item's checkbox ticks the
sub-item in place; only the items themselves move to Done.

The marker must be exactly `marknote-todo` (not `marknote-todo-list`), the
Done section must be summarised as `Done (n)` (another `<details>` after the
list is left alone; `<details open>` is kept), markers inside code fences are
ignored (CommonMark fence rules), and Windows line ends are kept. If the line
after the block is not blank, a blank line is added so it does not join the
block.

## Dates

Dates use the [Obsidian Tasks](https://publish.obsidian.md/tasks/) emoji form so
other tools understand them:

- `📅 YYYY-MM-DD`: due date, optional, on open or done items. Kept on completion.
  Dates are only read at the end of the item's line (not inside its text or code).
- `✅ YYYY-MM-DD`: completion date, on every done item.

They are written at the end of the item's first line, due first, then done. A
[row id](#row-ids) (`^a3f9`) comes after the dates, as the last token.

## Operations

- **Check** an open item: it moves to the **top** of Done and gets `✅ today`
  (replacing any earlier one).
- **Uncheck** a done item: it moves to the **bottom** of the open list and
  loses `✅`.
- **Set/clear due date**: on any item.
- **Move**: drag an open item to another place; the block switches to `manual` order.
- **Move to another block**: drag an open item (with its notes and sub-items)
  onto another to-do block in the same note. It takes that list's indent and
  lands where it was dropped (a block sorted by due date keeps its order). Both
  blocks change in one undo step on the desktop.
- **Sort**: `manual` (default; the order in the file is the order you see) or
  `due` (`sort=due` in the marker): open items are kept sorted by due date,
  earliest first, undated last, ties in their existing order. The file is
  rewritten in that order.
- **Normalise** (after every operation): checked items in the open list move to
  Done, unchecked items in Done move to the open list, the count is updated, and
  an empty Done section is removed.

`src/autotests/data/todo.json` holds shared cases (input, operation, expected
output) run by both the web and desktop tests.

Every operation keeps an item's row id.

## Actions

An **action** is a task captured from any note: a **row** (an ordinary to-do
item) in a to-do block of another note, and a **card** in the note where you
captured it that is a live view of that row. The row is the only copy of the
task: ticking, editing or re-dating the card edits the row, and editing the row
in its list changes the card. A notebook's **Inbox** is the default place for
rows. Everything here is plain Markdown plus one HTML comment, shared by the
web and desktop apps; `src/autotests/data/action.json` holds shared cases
(`kind` says what is called: `items`, `find`, `edit`, `todo-op`, `append`,
`move`, `move-within`, `card-read`, `card-write`, `cards`, `inbox`,
`destinations`, `merge`), run by `web/test/actions.test.js`.

```markdown
<!-- marknote-todo -->
- [ ] Call Sam 📅 2026-12-20 ^a3f9
```

```markdown
<!-- marknote-action {"id":"a3f9","to":"01HXYZ…"} -->
```

### Row ids

A to-do item may end with a block id in the Obsidian style: a space, `^`, and
4 to 8 characters of `[a-z0-9]`, as the **last token of its first line**, after
the dates: `- [ ] Call Sam 📅 2026-12-20 ✅ 2026-12-21 ^a3f9`. Dates are read
before the id. `^…` anywhere else on the line (inside the text, before the
dates, shorter than 4 or longer than 8 characters, capitals) is ordinary text.
An item may be only an id (`- [ ] ^a3f9`).

- The id belongs to the item and stays through every operation: check,
  uncheck, set or clear the due date, change the text, move, move to another
  block, sort, normalise.
- Ids are unique within a note (open and done rows, every block). If a note has
  the same id twice (pasted), the first one in the note is the row.
- A new id is 4 random characters of `[a-z0-9]` not used in that note; longer
  (up to 8) only if a note is nearly full of ids.
- Sub-items and notes under an item are not rows and have no id of their own
  (an `^id` on them is just text).
- Items without an id are ordinary items and work as before.

### Action card

A line that is exactly

    <!-- marknote-action {"id":"a3f9","to":"01HXYZ"} -->

is a card; it is a block of one line. The comment holds a JSON object:

- `to`: the **front-matter `id`** of the note that holds the row (so renaming or
  moving that note does not break the card). A note without one gets one the
  first time something is captured into it.
- `id`: the row id in that note. The row is found by searching the **whole**
  target note for the id: any to-do block, open or Done. A conflict copy of a
  note (same front-matter id, `Name (conflict …).md`) is never the target while
  the note itself exists.
- Written like the database marker: keys sorted, no spaces, `<` and `>` escaped
  as `\u003c` and `\u003e`, other characters as they are. Unknown keys are read
  and written back. When reading, spaces and a Windows line end are accepted.
- A line is a card only if the JSON is an object with a valid `id` and a
  non-empty string `to`; otherwise it is an ordinary HTML comment. Lines inside
  code fences are not cards. Other apps show the line as nothing (it is a
  comment).

A card shows, read live from the target note's text: a checkbox, the row's text,
its due date chip, a chip with where the row is now (a dropdown), and a link to
open the list.

- **Ticking** the checkbox follows the to-do rules in the target note (the row
  moves to Done, dated today, or back). A done row shows ticked and struck through.
- Editing the text or the due date on the card edits the row in the target
  note (its other dates and its id stay). The text must not be empty.
- If the row or the note is not found the card says "Action not found" and
  offers Remove, which deletes only the card line (and one of the blank lines
  around it). If the target note is encrypted and locked: "Locked note: unlock
  to edit", read-only.
- **Deleting the card** (its block) leaves the row in its list; there is no
  cascade. **Deleting the row** in the list leaves the card "Action not found".
- A card whose list is in the same note works the same; the note is saved once
  and the card follows what is typed in the note.

### The Inbox

The notebook's inbox is the note whose front matter has `inbox: true` (a YAML
boolean; `"true"` and `yes` are also read; unknown front-matter keys are kept as
always). Only one inbox is used per notebook: if several notes say so, the first
by path (compared case-insensitively). A conflict copy never counts.

If the notebook has none, the first capture into "Inbox" creates `Inbox.md` at
the notebook root (named `Inbox 2.md` etc. if the name is taken) with:

    ---
    id: <new id>
    created: <now>
    inbox: true
    ---

    # Inbox

    <!-- marknote-todo -->

The inbox's list for captures is its **first** to-do block (one is added if the
note has none).

**Visibility.** The inbox is hidden from the note tree, the note and folder
counts and the filter-bar results while it is **empty**: no to-do rows (open or
done) and no other content than its title (a single heading line) and empty
to-do blocks (a block with only a marker, or an empty Done section). Any other
text, a card, or any row makes it appear, at once. The destination dropdown
always lists it, first, as "Inbox", whether it is hidden or does not exist yet.

### Capturing

`/action` in the editor (also under Blocks in the + menu) asks for the **text**
(required), an optional **due date** and the **destination** (default Inbox),
then:

1. appends the row to the **bottom of the open list** of the chosen to-do block
   with a fresh id (a block sorted by due date puts it where the order rules say;
   in a block with an indent the row takes it), and saves the target note;
2. only when that succeeded, writes the card at the cursor as a block of its own
   in the source note.

If the source is the target, it is one change of one note. Cancel does nothing.
A row's text is one line (line breaks and runs of spaces become one space).

### Destinations

The dropdown (in the dialog and on every card) lists every to-do block of the
notebook: **Inbox** first, then for each block of each note (by note path,
compared case-insensitively, then block order):

    Note title › nearest heading above the block (n open)
    Note title › to-do list N (n open)        (no heading above; N counts the note's blocks from 1)

A heading that is just the note's title does not count as "nearest heading".
`n` is the number of open rows. Notes that are not loaded or locked are
skipped; the dropdown says how many. The list is built when it opens, from the
notes' texts in memory (a note without the text `marknote-todo` is not
parsed), and a search box filters it when it is long.

### Moving an action

Choosing another destination on a card **moves the row** with its notes and
sub-items: it is taken out of its block (normalised: an empty Done section
goes, counts are rewritten), appended to the bottom of the open list of the new
block (a done row goes to the **top of the Done section** of the new block,
keeping its `✅` date), and the card's `to` is changed. The row keeps its id
unless the new note already has that id, in which case it gets a fresh one and
the card's `id` changes too. The writes are ordered so that a failure cannot
lose the row: **the new place first, then the note holding the card, then the
old place**. A failure in between leaves the row in both lists, never in none.
When several of these are the same note, it is written once.

### Merging appended rows (see docs/sync.md)

The line-based three-way merge treats edits to neighbouring lines as an
overlap, except in lists and tables (an item edited here and the next one there
merge). Lines inserted by both sides at the same place are merged in one case:
the place is inside or at the end of the **open list** of a to-do block
(or right after the marker of an empty one), and the inserted lines are task
items (with their notes). Both insertions are kept, **ours first, then
theirs**. Anything else (text lines, insertions in Done) conflicts.

### Performance

- A card is resolved by a lookup, never a scan: note by front-matter id (a map
  rebuilt only when the tree changes), the note's text from memory, the row by
  id in an index of that text `{blocks, rows: id → place}` kept for as long as
  the note's text is the same string (many cards on one note parse it once).
- Cards listen to the library once; a card is drawn again only when what it
  shows (row text, dates, ticked, place, note title) has changed.
- Saving from a card writes only the target note (a move writes the two or
  three notes involved, once each).

### Desktop

The desktop app follows the same format and behaviour (`src/actionblock.cpp`
ports `web/src/actions.js` and runs the same shared cases in
`src/autotests/actiontest.cpp`). Where it differs in how it works: notes are read
from their files, not from a library in memory, so a note is remembered by its
path, modification time and size (a rewritten file is parsed once, however many
cards point at it), the Inbox is hidden by not listing it, and the destination
list is read in a background thread when the dialog or a dropdown opens. A card
whose list is in the note being edited reads and edits that list's block in the
editor (one undo step). `MARKNOTE_ACTION_TRACE=1` prints how long cards and the
list take.
