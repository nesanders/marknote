# Saving, conflicts and version history

This is how the web app (web/) saves notes to Google Drive when other devices
edit the same notes, and how it keeps earlier versions. Notes are Markdown files
on Drive. Drive's `md5Checksum` of a file identifies a version of it.

## What this device remembers

Each note has a history record in IndexedDB (store `history`, key: the Drive
file id). It is kept on this device only, never uploaded:

- `uploads`: the md5s of the last 50 versions that this device uploaded, newest
  last. Each one records which page (tab) uploaded it, because all tabs share
  this record.
- `bases`: the texts of the last 5 Drive versions that this device saw before
  newer ones replaced them. They are the common ancestors for merging, for
  example for an edit queued offline, whose cache entry holds the queued text.
- `snapshots`: earlier texts of the note (see Version history below).

The `content` cache holds the last version this device saw on Drive: its md5
and its text. When an edit is queued, it holds the queued text instead and is
marked `dirty`.

In encrypted notebooks (docs/encryption.md), snapshots and bases are stored as
the files are stored on Drive, encrypted.

## Saving

A save uploads the note's full text, based on `item.md5`, the version that the
text on screen was made from. Before writing, the app reads the file's current
md5 on Drive:

1. If Drive has the base version, the text is uploaded.
2. If Drive has a version that this page uploaded itself (it is listed in
   `uploads`), no one else is involved, and the text is uploaded. A stale
   `item.md5` can be left behind by a refresh, a slow listing, or a reopened
   cached listing. Before this rule, such a stale md5 caused false "changed on
   another device" conflicts. An upload from another tab counts as another
   device.
3. Otherwise another device changed the note, and the two edits are merged:
   - If both texts are the same (after decryption), there is nothing to do.
   - Three-way merge, line by line, using the base text. The base comes from
     the cache, from `bases`, or from a snapshot with that md5. Changes to
     different lines merge. Changes to the same lines, or to lines next to each
     other, overlap. This is the same rule git uses.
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

Edits queued offline go through the same steps when the outbox is flushed. A
successful save drops the note's queued edit, because the new save already
contains it.

## Refreshing

A refresh lists the notebook again and fetches notes whose md5 changed. It never
takes a note back to an older state:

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

The note view never replaces the editor's text while it has typing that is not
saved yet. When it does take a new text, it changes only the part that differs.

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
