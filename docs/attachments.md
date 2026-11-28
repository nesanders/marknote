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
  one block each (images go in as images, other files as attachments).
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

## Moving notes

A note moved to another folder takes its attachments (files next to it that no
other note in that folder links) along, so its links keep working; links to
files that stay behind are rewritten to point at them.

## Encrypted notebooks

Attachments, like images, are **not encrypted**: both apps ask before attaching
a file to a note in an encrypted notebook.
