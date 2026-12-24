# Sub-pages, page links and emoji shortcodes

## Sub-pages

A note can have **sub-pages**: notes nested under it, as in Notion. They are
stored as an ordinary folder next to the note, with the note's file name
without `.md`:

```
Projects/
  Launch plan.md        ← the parent note
  Launch plan/          ← its sub-pages
    Budget.md
    Venues.md
    Venues/             ← sub-pages of Venues
      Lisbon.md
```

So a notebook with sub-pages is still plain Markdown files and folders, and
any other tool, or an older Marknote, shows the folder as a folder. The
pairing is by name only: a folder with the same name as a note in the same
folder is that note's sub-pages folder, whoever made it. In encrypted
notebooks file and folder names are not encrypted (docs/encryption.md), so the
pairing works there too.

In the note tree:

- The parent note can be expanded, and shows the sub-pages folder's contents
  (notes, their own sub-pages, and any plain folders) as its children. The
  folder itself is not shown.
- A note with an empty sub-pages folder shows no expander.
- Sorting and manual order apply inside the sub-pages folder as in any folder.
- The filter bar lists matching sub-pages like other notes.

Operations:

| Operation | Effect |
| --- | --- |
| New sub-page (note menu, or `/page` in a note) | Creates the sub-pages folder if needed, and the note in it. |
| Rename a note | Renames its sub-pages folder too. A rename is refused if the new name is taken by a note or by a folder. |
| Move a note | Moves its sub-pages folder with it. |
| Drop a note onto a note in the tree | Moves the dropped note (with its own sub-pages) into the target's sub-pages folder. Dropping onto a folder works as before. |
| Delete a note | If it has sub-pages, the confirmation says how many and deletes them too. |
| Delete the last sub-page | Leaves the empty folder; it is not shown. |

Links between notes are relative Markdown links (`[Budget](Launch%20plan/Budget.md)`).
A rename or move does not rewrite links in other notes.

## Page links

A link to a note in the notebook (a relative link whose target ends in `.md`,
not an image) is shown as a **page chip** in the rendered note and in the
editors' formatted view, including database cells, to-do items and table
cells: a rounded chip with the target note's icon (its
`icon:`, or a note icon) and the link text. Clicking it opens the note. A
link whose target does not exist is shown struck through in a muted chip,
with the tooltip "Note not found". The Markdown is unchanged: a plain link.

### Links to a block

*Copy Link* in the menu of a block copies a link to it. Pasted into a note it is
a page link that ends with the block's first words (at most eight, in small
letters, with hyphens between them), and for a heading its text is in the link's
text too:

```
[Launch plan › Budget for May](Launch%20plan.md#budget-for-may)
```

Following it opens the note and shows the block that begins with these words;
when there is none (anymore), the note is just opened. In the web app the copied
text is the note's web address with `&at=budget-for-may`, for use anywhere; on the
desktop it is the link as seen from the top folder of the notebook. Both apps
make and find these words the same way (`src/turninto.cpp`, `web/src/turninto.js`).

In the web editor a click puts the caret into a link; Ctrl+click follows it. On the
desktop a click on a page chip follows it; a link to a block of the same note is no
chip there, and is followed with Ctrl+click.

### `/page`

The slash command **Page** (also found as "link", "note", "subpage") opens a
picker:

- It lists the notebook's notes, filtered as you type (title and path),
  with the note's icon and folder.
- Its last entry, **New sub-page “…”**, shows what you typed (or "Untitled")
  and creates a sub-page of the current note with that title.
- Choosing a note inserts a link to it with the note's title as the text,
  as a paragraph of its own when the line is empty, otherwise inline.

## Emoji shortcodes

Typing `:` followed by at least two letters, digits, `_`, `+` or `-` (at the
start of a line or after a space or opening punctuation) offers matching emoji
in a pop-up, as in Slack and GitHub. The list is `shared/emoji.json`:
`[emoji, shortcodes, name, keywords]`, from
[Emojibase](https://emojibase.dev) (MIT) with GitHub shortcodes.

- Matches: shortcodes that start with the text (an exact one first, then
  shorter ones), shortcodes that contain it, then names, then keywords; at
  most 8 are shown.
- Enter, Tab or a click inserts the emoji in place of `:` and the typed
  letters. Escape or a space closes the pop-up and keeps the text.
- Typing a whole shortcode and its closing colon (`:tada:`) replaces it with
  the emoji right away.
- Nothing is offered in code blocks, inline code or URLs, or in the source view.
