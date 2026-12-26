# Saving, conflicts and version history

This is how the web app (web/) saves notes to Google Drive when other devices
edit the same notes, and how it keeps earlier versions. Notes are Markdown files
on Drive. Drive's `md5Checksum` of a file identifies a version of it.

## What this device remembers

Each note has a history record in IndexedDB (store `history`, key: the Drive
file id). It is kept on this device only, never uploaded:

- `uploads`: the md5s of the last 50 versions that this device uploaded, newest
  last. Each one records whose edit it was (page and note id) and when it was
  made, because all tabs share this record. A merge is nobody's: it has more in
  it than what that page wrote.
- `bases`: the texts of the last 5 Drive versions that this device saw before
  newer ones replaced them. They are the common ancestors for merging, for
  example for an edit queued offline, whose cache entry holds the queued text.
- `snapshots`: earlier texts of the note (see Version history below).

The `content` cache holds the last version this device saw on Drive: its md5
and its text. (Earlier versions of the app put a queued text there and marked it
`dirty`. Such a text is queued again.)

What is not on Drive yet is kept in two places:

- `outbox` holds edits that wait for an upload. `save:<note id>:<page>` is a
  page's newest text of a note. Each tab has its own entry, so no tab writes over
  another's. `local-…` is a note that Drive does not have yet, under its
  temporary id. Every entry has a stamp that changes with its text, and is only
  removed if the stamp is still the one that was uploaded.
- `listings` also holds drafts, `draft:<page>:<note id>`: what is being typed and
  is not on Drive or in the outbox yet. A draft is written 0.4 s after typing
  starts, then again and again while it goes on, and once more when a save
  starts. It is removed when the save is done or queued. An open page holds the
  Web Lock `marknote-page-<page>`. The next page that opens a notebook, or
  uploads the outbox, puts drafts of pages that are gone in the outbox.

In encrypted notebooks (docs/encryption.md), snapshots and bases are stored as
the files are stored on Drive, encrypted.

## Saving

A save uploads the note's full text, based on `item.md5`, the version that the
text on screen was made from. Before writing, the app reads the file's current
md5 on Drive:

1. If Drive has the base version, the text is uploaded.
2. If Drive has a version that this page made itself, no one else is involved,
   and the text is uploaded. Without this rule there were false "changed on
   another device" conflicts. An edit from another tab counts as another device.
   There are two ways to know:
   - It is the newest of this device's `uploads`, and it was this page's edit.
   - It is one of the texts that this page's text was made from. Every edit
     carries fingerprints of those texts (its lineage). This covers an upload
     that arrived although its answer got lost, and an edit taken over from
     another tab.
3. Otherwise another device changed the note, and the two edits are merged:
   - If both texts are the same (after decryption), there is nothing to do.
   - Three-way merge, line by line, using the base text. The base comes from
     the cache, from `bases`, or from a snapshot with that md5. Changes to
     different lines merge. Changes to the same lines, or to lines next to each
     other, overlap. This is the same rule git uses. Items of a list and rows of
     a table are things of their own, though: an item edited on one device and
     the one next to it edited, added or removed on the other merge. (Not when
     both changed the same item, nor when one would come between an item and
     its notes.) If both sides insert lines at the same place in the open list
     of a to-do block (two devices adding actions or items), both insertions
     are kept, this device's first (docs/todo.md, "Merging appended rows").
   - If only the review data line (docs/review.md) clashes, for example because
     two devices with the same Google Docs link open both recorded a sync, the
     bodies are merged as text and the data is merged by its content. Added
     threads, posts and outbox entries from both sides are kept. Removals from
     either side are applied. Where both sides changed the same value, the side
     whose `google.synced` is newer wins.
   - A clean merge is uploaded with no conflict copy. Open editors receive the
     other device's changes as edits, so the caret and anything typed since the
     save stay where they are.
   - If the edits overlap, or no base text is known, **this device's text
     stays in the note**, because it is what the user is looking at. The other
     device's version is saved next to the note as
     `Name (conflict yyyy-MM-dd HHmm).md`. The desktop app does the same.

If the note is not on Drive any more, or in its trash, edits win, as in the
desktop app: it is made anew in the same folder. `renamed:<old id>` in `listings`
says which file a note is now, for edits still under its old id. This is also
how a note made offline gets its real id.

Edits queued offline go through the same steps when the outbox is flushed. A
successful save drops the note's queued edit, because the new save already
contains it. Uploads of one note take turns over all tabs (Web Lock
`marknote-note-<id>`). While edits wait, the app tries again by itself, first
after a second and then less and less often, at most every five minutes. An
error other than being offline or signed out is shown, and the edit is kept.

A new note is made with an id that Drive gave out before
(`files/generateIds`). If the answer gets lost, making it again is refused with
error 409, and the file that is there is used. There is never a second one.

An editor tells the library which text its own was made from. If the note's text
is another one by then (a merge, or an action card that changed it), the two are
merged before they are saved.

`web/test/random-sync.mjs` checks all of this with random work of several devices
and tabs: nothing typed may get lost, doubled or stuck.

## Refreshing

A refresh lists the notebook again and fetches notes whose md5 changed. It runs
when a notebook is opened, when the connection is back, when the page is looked
at again, and every two minutes while it is. It never takes a note back to an
older state:

- A note with a save in progress, or an edit waiting in the outbox, keeps this
  device's text and its base version. The upload merges if Drive changed.
- A listing can show a version older than the one this device just uploaded,
  because Drive's listings can lag behind a write for a few seconds. The listed
  md5 is ignored if it is an earlier upload from this device, or if its
  modification time is older than this device's upload.
- A newer text fetched from Drive is applied only if the note was not edited
  while it was being fetched. If it was, the next save merges the two. The
  replaced text is kept as a snapshot.
- Items already shown are updated in place. An upload that finishes during a
  refresh therefore updates the item that the next save uses.
- A note made here less than a minute ago stays, even if the listing lacks it.

The note view never replaces the editor's text while it has typing that is not
saved yet. When it does take a new text, it changes only the part that differs.

## Desktop app

The desktop app syncs whole notebook folders (src/sync/syncengine.cpp) and
follows the same rules:

- A sync replaces or trashes a local file only if it still has the content the
  sync read when it started. A note saved during a sync keeps its text; the
  next sync sends or merges it.
- The sync settings are in the notebook's folder (`.marknote/sync/config.json`,
  never synced), so they can come with a notebook from someone else. A sync with
  another folder therefore runs only if that folder was chosen on this computer
  (`syncFolders` in the app's settings), or the user presses Sync Now in the
  notebook's sync settings.
- The vault file of an encrypted notebook is not deleted while a note is still
  encrypted, but copied back (docs/encryption.md).
- For an hour after this device sends a file, a listing that still shows the
  version it replaced (or does not show a new file yet) is checked against the
  file itself on Drive. A lagging listing is not taken for a change or deletion
  made elsewhere.
- The content both sides had at the last sync is kept next to the sync state
  (`.marknote/sync/<state>.json.base/`, never synced; encrypted in encrypted
  notebooks). When both sides changed a note, it is merged three-way with the
  same rules as above: different lines merge, the review data line merges by
  content, and only overlapping edits keep the other version as
  `Name (conflict yyyy-MM-dd HHmm).md`, with this device's text in place.
  Notes last synced before this existed have no base yet, so their first
  conflict still makes a copy.
- If a sync changes the open note while it has typing that is not saved yet,
  the changes are merged into the editor as one undo step. If they overlap,
  the typing stays and the version on disk is saved as a separate note.
- The editor knows what the note's file held when it last read or wrote it. If a
  save finds something else there (a sync still running, another program), it
  merges first, by the same rules. It never writes over it. A note opened again
  after its file changed is read again.
- Typing is saved after a pause of a second, or after 10 seconds without one,
  and at once when the note, the notebook or the app is left. If the file cannot
  be written, the note says so and tries again every 5 seconds. If it is left
  before that works, its text goes into Version History.
- A Google Doc sync whose note was closed or left before it finished writes its
  result into that note's file. Without it, the next sync would take what was
  sent for the Doc's own text and add it again.
- A Google Docs link rewrites the note only when its text or link data changes,
  not when only the Doc's revision or sync time does.

Version History… is in the notes list's context menu and the Note menu.
Versions kept on this computer are stored in
`~/.local/share/marknote/history/<notebook hash>/<note id>/`, by the note's
front-matter id (so history follows renames). They are kept before a save that
changes the text (at most one every 10 minutes while typing), before a sync
replaces or merges the text, before a restore, and before a Google Doc changes
the text, with the same limits (50 per note; older than 30 days dropped except
the newest 5). In an encrypted notebook they are stored encrypted, and
encrypting a notebook encrypts the versions kept before. Notebooks synced with
Google Drive also list Drive's revisions. Restore replaces the note's text
(front matter is kept) as one undo step if the note is open; the current text
is kept as a version first.

## Version history

The note menu has **Version History…**. It lists versions newest first, from
two sources:

- **This device**: snapshots taken before the note's text is overwritten. This
  happens when typing starts after a pause (at most one snapshot every 10
  minutes), when a refresh brings a newer version, when another device's
  version is merged or kept as a copy (both sides are snapshotted), and before
  a version is restored. Identical texts are kept once. The device keeps at
  most 50 snapshots per note. Snapshots older than 30 days are dropped, except
  for the newest 5.
- **Google Drive**: the file's revisions, from
  `GET /drive/v3/files/{id}/revisions` (time and the name of the person who made
  the change) and `…/revisions/{revisionId}?alt=media` (the text). Drive keeps
  revisions that are not pinned ("keep forever") for about 30 days, and at most
  100 of them, and it may merge revisions made close together. In encrypted
  notebooks a revision is ciphertext. It is decrypted with the notebook key, and
  while the notebook is locked the dialog says to unlock it.

The dialog shows each version as a line diff against the current text, or as
plain text. It has two actions:

- **Restore** makes the version the note's text with a normal save. The current
  text becomes a snapshot first, so a restore can be undone from the same
  dialog.
- **Save as Copy** creates `Title (version yyyy-MM-dd HHmm).md` next to the
  note. The copy gets a new front-matter id, so links to the note keep opening
  the note.
