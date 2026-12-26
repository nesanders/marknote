# File attachments

Any file can be attached to a note. It is stored **next to the note** (same
folder), so it syncs with the notebook like images do, and the note links to it
with an ordinary Markdown link, so other Markdown tools show a working link:

```markdown
[📎 Itinerary.pdf](Itinerary.pdf)
```

## What makes a link an attachment

A paragraph that consists of exactly one link whose text starts with `📎`
(optionally followed by a space) and whose target is a relative path (not a URL
with a scheme, not a `.md` note) is shown as an attachment **card**. The link
text after `📎 ` is the name shown; the target is the file, relative to the
note's folder, URL-encoded (`My%20file.pdf`; also `#`, `?`, `:` and `%`). The
file must be in the note's folder or below it: absolute paths (also encoded
ones) and `..` steps are not attachments. Links anywhere else stay links.

Only top-level paragraphs are cards (in a quote or a list item it stays a
link), the same in both apps.

## Adding one

- Web: `/` › *File…*, or the toolbar's **+** › *File…*.
- Desktop: `/` › *File…*, *Insert › File…*.
- **Drag and drop**: files dropped on a note are added where they are dropped,
  one block each (images go in as images, other files as attachments). A mark
  shows the place: above or below the block under the pointer (not above the
  title), or in place of a new block with nothing in it, which becomes the file.
  In the desktop app also in the source mode, below the line.
- In a Flatpak the desktop app sees only the Documents folder. Files from
  elsewhere come with a key (`application/vnd.portal.filetransfer`, Dolphin and
  Nautilus give one) with which the desktop hands them over; without one the app
  says that it has no access, and *File…* does.
- **An empty attachment block**, `[📎]()` (`/` › *Attachment*, the **+** menu,
  *Insert › Attachment Block*), shows a drop zone: drop a file on it, or click it
  to choose one, and it becomes that attachment.

The file keeps its name. If that name is taken in the folder, a number is added
before the extension: `Report (2).pdf`, `Report (3).pdf`, …

## The card

Icon by file type, the name, the size when known, and:

- a click opens the file's page on Google Drive (preview, download, share),
  `https://drive.google.com/file/d/<id>/view`;
- a download button: `https://drive.google.com/uc?export=download&id=<id>`;
- on the desktop, *Open* opens the local copy (and *Show in Google Drive* is
  available when the notebook syncs to Google Drive).

A file that is not on Drive (yet) shows as such, without the Drive links.

## CSV files

A card of a `.csv`, `.tsv` or `.tab` file has a *Convert* button (and the
block's menu the same) that puts what is in the file in place of the card, as a
**table** or a **database** block (docs/database.md). It is one step to undo, and
the file stays in the notebook's folder. The desktop app (`src/csv.cpp`) and the
web app (`web/src/csv.js`) do the same, checked with the cases in
`src/autotests/data/csv.json`.

- **Reading**: UTF-8, UTF-16 with a byte order mark, else Windows-1252. Between
  the values is a comma, semicolon, tab or `|`: what makes most of the first
  lines as wide as the first one (or what a `sep=` line says). Values in quotes
  can hold it, line ends and `""`. A quote that is never closed is text.
- Empty rows and columns are left out, short rows filled up. Line ends in a
  value become spaces.
- The first line is the **header**, unless it has only numbers, dates and
  true/false; then the columns are `Column 1`, `Column 2`, … A database also
  names columns without a name so, and numbers names that are there twice.
- **Table**: the values as they are, with what Markdown would take for markup
  escaped. Columns of numbers are aligned right.
- **Database**: a column gets a type when all its values fit it.
  - *checkbox*: only yes/no, true/false or `[x]`/`[ ]`; or a mark (`x`, `✓`) in
    some rows and nothing in the others.
  - *number*: also `1,234.5`, and in files with semicolons `1.234,5`. Not what
    only looks like one: zeros in front (`007`), a plus, more than 15 digits.
  - *date*: `2026-12-31`, `31.12.2026`, `Dec 31, 2026`, and `12/31/2026` or
    `31/12/2026` when a value of the column tells which of the two it is.
  - *select*: text with at most 12 different values, each there twice on average.
  - else *text*.
- At most 2000 rows, 200 columns and 40000 cells (every edit of a longer note
  would take long), and 8 MiB. A larger file stays a file, and the app says why.

## Moving notes

A note moved to another folder takes its attachments (files next to it that no
other note in that folder links) along, so its links keep working; links to
files that stay behind are rewritten to point at them.

## Encrypted notebooks

Attachments, like images, are **not encrypted**: both apps ask before attaching
a file to a note in an encrypted notebook.
