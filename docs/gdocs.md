# Google Docs link

A note can be published as a Google Doc and kept in sync with it, so people
without Marknote can read it, comment and suggest edits in Google Docs. Their
comments and suggestions show up in Marknote (docs/review.md), and those made in
Marknote show up in the Doc. Accepting, rejecting, replying and resolving work
from either side. Edits to the text sync both ways.

The note stays the original. The Doc is a formatted copy of it.

## Requirements

- The Google Docs API must be enabled in the Google Cloud project whose OAuth
  client Marknote uses. This is a console setting, and no ids live in this
  repository.
- No extra scope is needed. With `drive.file`, Marknote can read and change
  Docs that it created.
- Notes in encrypted notebooks cannot be published, because the Doc would hold
  their plain text.

## The link

The link is stored in the note's review data (docs/review.md) under `google`:

```json
"google": {
  "docId": "1AbC…",
  "base": "The text both sides agreed on at the last sync",
  "revision": "…",
  "synced": "2026-11-30T17:02:00Z",
  "outbox": [{"type": "accept", "google": ["suggest.x1"]}],
  "images": {"\ue000": {"src": "Trip_1.png", "alt": "The beach|300", "title": "\"Our beach\"", "md5": ["…"], "objects": ["kix.…"], "ratio": 1.5}},
  "otherImages": ["kix.…"]
}
```

- `base` is the Doc's *committed* text at the last sync: its text with every
  pending suggestion rejected.
- `outbox` holds actions taken in Marknote that the Doc does not have yet and
  that cannot be read back from the note. These are accepting or rejecting a
  linked suggestion, and deleting a linked thread. Any app can add to it; the
  next sync sends them.
- Linked threads and suggestions carry Google's ids:
  - A thread has `"google": "<commentId>"` and `"gstatus"`, its status at the
    last sync.
  - A post has `"google": "<postId>"`.
  - A suggestion has `"google": ["<suggestionId>", …]`.

- `images` and `otherImages` are the pictures (see Pictures below). They are
  left out when there are none.

Removing the `google` key unlinks the note. The Doc is left as it is.

## How the note maps to the Doc

The Doc shows the note's text, one Doc paragraph per Markdown block:

| Markdown | Doc |
| --- | --- |
| `#` … `######` heading | Heading 1–6 |
| `-`, `*`, `+` and `1.` list items (nesting by indent) | bulleted and numbered lists |
| `- [ ]` items | checkbox list |
| `>` quote | indented paragraph |
| Callout, toggle (docs/callouts.md) | its title and content; paragraphs indented, lists, headings and code as elsewhere. The marker line is not sent |
| fenced code, table rows | monospace paragraphs, one per line, as written (pictures in table rows are pictures) |
| `**bold**`, `*italic*`, `~strike~` or `~~strike~~`, `` `code` ``, `[text](url)` | bold, italic, strikethrough, monospace, link |
| `![alt](src)` | the picture (see Pictures below), or its alt text when it cannot be sent |
| colored text (docs/colors.md) | the text; its color stays in the note |
| soft line break inside a paragraph | line break (U+000B) |
| comment lines (`<!-- … -->`: to-do and database markers, the review data), fence lines, `---` rules | not shown |

Comment anchors become the comment's range. Suggestion markers become the
suggestion's text, suggested in the Doc.

## Paragraphs and blank lines

- **Blank lines only the Doc has** stay in the Doc, and the sync works as if
  they were not there: a note has no blank paragraphs. A blank paragraph the
  note does have, such as an empty list item, is a paragraph like any other.
- **A paragraph typed in the Doc** goes in the note after the paragraph above
  it and continues that one's kind (a list item after a list item).
- **Suggested paragraphs.** A paragraph of the note that consists of suggested
  insertions as a whole (after the first paragraph; list items only in a list)
  includes the break before it in the suggestion, on both sides. In the note:

  ```markdown
  A line.

  {++A suggested paragraph.++}{#s1}
  ```

  In the Doc it is the suggested text `⏎A suggested paragraph.` after "A line.".
  Rejecting it leaves nothing behind. Once accepted, it gets the formatting it
  has in the note.
- **Touching suggestions** by the same person are one suggestion to Google: it
  adds the new text to the first one (`updatedSummarySuggestionIds`). They then
  become one in the note too, and are accepted or rejected together.
- Several suggestions at the same place keep their order on both sides. Where
  text typed beside a suggestion leaves the sides in a different order, the
  note follows the Doc.

## Pictures

**In the texts a sync compares**, a picture is one character of Unicode's private
use area, the same one in the note and in the Doc. So it is merged like any other
text: it can be added, moved, deleted, suggested and commented on from both
sides. `images` in the link says which character is which picture:

- `src` and `alt` are as written in the note.
- `objects` are the ids of its inline objects in the Doc, one for each place it is
  in.
- `md5` lists the checksums of the files that were sent. A file whose checksum is
  not among them was changed: it gets a new character, so it replaces the old
  picture. (A list, so that a device that still has the old file does not put it
  back.) A file with a known checksum under another name was renamed.
- `ratio` is the width by the height of the picture in the Doc. Moving a picture
  in Google Docs makes another object of it. When an object is gone and a new one
  has the same shape, the two are compared: scaled down to 32 by 32 pixels, no
  colour of a pixel may differ by 24 or more (Google saves pictures anew, so the
  files differ). If they look the same, or cannot be compared, it is the same
  picture. This holds for ten minutes, counted from `gone`, so that a picture can
  be cut and pasted while syncs go on.

A new picture gets the character after the highest one in use.

**A picture the Doc has beside its text** ("Wrap text", or in a table) stays in
the note where it is. Until it is back in the text, both sides are compared
without it.

**Pictures added in the Doc come into the note.** Each gets a character and is
merged like text. Then the ones that are in the note's text are fetched: Drive gives
the Doc as one HTML file with its pictures in it (`files.export`). The HTML names
no objects, but has the pictures in the Doc's order and in their size, by which
they are told apart. Each becomes a file next to the note,
`<note>_<10 hex digits>.<type>`. The digits are the start of the SHA-256 of the Doc's
id, a space and the object's id, so that two devices that sync at once make the same
file and the same link. Its description in the Doc is the alt text. A further
copy of a picture the note has is that picture again, not another file.

**What the note cannot hold stays in the Doc**: pictures beside the text or in the
Doc's own tables, in code, only suggested so far, or that cannot be fetched
(the Doc is over Drive's 10 MB for an export; two of one size cannot be told
apart). `otherImages` lists them, so that they are not taken for a moved one.
People, dates, equations and so on stay there too. All of these are left out of the
comparison, like the Doc's own blank lines.

**Sending.** The Docs API takes no files, only an address that Google can open,
and a notebook's files are private. So the pictures of a sync go to Drive in a
temporary Doc: an HTML file with the pictures in it, which Drive converts. In
that Doc, Google gives each picture an address of its own (`contentUri`) that works
for half an hour. The pictures are inserted from there, and the temporary Doc is
deleted for good at the end of the sync. No file is shared with anyone at any
time. A temporary Doc that was left behind (the app was closed) has the property
`marknote: temporary-pictures` and is deleted when pictures are next sent.

PNG, JPEG and GIF files up to 2.5 MB go as they are. Others are converted to PNG,
and larger ones are made smaller (2000 pixels at most; JPEG if it is still too
large). Pictures on the web go by their address. A picture that cannot be sent
(the file is missing, Google does not take it) goes as its alt text. It is
tried again when the app is started anew or the file changes.

In a row of a table, a picture is made at most 150 by 75 points large, unless the
note also has it in its text. Images in code are text, as everything there.

## A sync

A sync runs when a linked note is opened, every few seconds while it stays open,
and shortly after it changes. Each sync:

1. **Sends the outbox.** Accepts and rejects suggestions, deletes threads.
2. **Pulls resolved suggestions.** A linked suggestion the Doc no longer has is
   accepted or rejected in the note, as it was in the Doc. One with no record
   counts as rejected.
3. **Merges the text.** The merge is three-way, on committed text: the base,
   the Doc and the note.
   - The Doc's changes that do not overlap the note's are made in the note.
     Inserted text is escaped as Markdown.
   - Then the Doc is made to match the note with small edits. They never
     delete the Doc's last newline, which Google does not allow.
   - Where both sides changed the same text, the note wins.
   - New and changed paragraphs get their formatting. Formatting changed in the
     Doc is not read back.
4. **Syncs suggestions.**
   - The Doc's new suggestions become markers in the note, signed with their
     author's name.
   - The note's new suggestions are made in the Doc as suggestions.
   - A linked suggestion changed on one side since the last sync (typing on in
     a suggested insertion, say) is replaced on the other. Each linked entry
     keeps `sig`, its inserted texts (line breaks as spaces) and deleted length
     as both sides last agreed. If the note differs from `sig`, the Doc's copy is rejected and the
     note's is sent again. If the Doc differs, the note's copy is dropped and
     the Doc's is taken in again.
5. **Syncs comments.**
   - Threads are matched by id.
   - New threads, new posts and status changes go across in whichever
     direction they are missing.
   - A thread deleted on one side is deleted on the other.
6. **Records** the new base, revision and time.

Steps 4 and 5 only run when the committed text matches on both sides after
step 3. If someone was typing in the Doc at that moment, the next sync finishes
them.

### When a call fails

Google allows 60 edits a minute for each user, and a connection can drop. A
sync that fails before it sent anything leaves the note unchanged. After that,
it returns what it did send together with the error, and the note takes it in:
`base` is the text that went to the Doc, and new threads and suggestions have
their ids. The next sync goes on from there. `"unstyled": true` in the link
means that text was sent without its formatting; the next sync formats the whole
Doc. If a result is lost altogether (the app was closed), text of the note that
starts with what the Doc has at that place counts as sent.

## Limits

- Only pictures inside the notebook's folder reach the Doc. Others can write in the
  Doc too, and an address like `![](/home/…)` must not bring them a file from
  elsewhere on the computer.
- A break suggested in the middle of a paragraph in the Doc is shown in the note
  as a space. Whole suggested paragraphs are shown as they are.
- A comment on text the note shows differently, such as across a table row or
  inside code, is kept as a thread whose text is "removed" (docs/review.md).
- Tables and drawings added in the Doc are not brought into the note, nor are the
  pictures the note cannot hold (see Pictures). They stay in the Doc.
- A picture cropped in the Doc comes into the note whole.
- An image's alt text does not reach the Doc: the API cannot set it. Nor do its
  width and its caption (docs/images.md); the note keeps them.
- Formatting changed in the Doc does not come back. The next edit to that
  paragraph in Marknote sets it again.

## Debugging

Start the desktop app with `MARKNOTE_GDOCS_TRACE=1` to append one JSON line per sync to `gdocs-trace.log` in the app data folder: time, doc id, status, whether the note, the Doc and the result changed, text lengths, and for a sync that ends pending (or where the Doc and note differ after the push) the first differing hunk. No titles or tokens.

## Testing against Google

`web/test/live-gdocs.mjs` runs publishing, typing, Doc edits and suggestions
against the real Docs API, prints how long the calls took, and deletes the Docs
it made. `--fake` runs the same steps on the fake API, and `--record <file>`
saves the requests and responses (no headers or tokens) as material for tests.
`--only pictures` runs only the steps with that in their name.

Use a throwaway Google account, never your own. It needs a Google Cloud project
with the Docs and Drive APIs enabled, a "Web application" OAuth client with the
redirect URI `https://developers.google.com/oauthplayground`, and a refresh
token for the scope `https://www.googleapis.com/auth/drive.file` alone, made in
the [OAuth Playground](https://developers.google.com/oauthplayground) with "Use
your own OAuth credentials". The script reads them from the environment and
refuses a token with any other scope:

- `MARKNOTE_TEST_GOOGLE_CLIENT_ID`
- `MARKNOTE_TEST_GOOGLE_CLIENT_SECRET`
- `MARKNOTE_TEST_GOOGLE_REFRESH_TOKEN`

The desktop's own code runs against Google in `gdocslivetest`
(`src/autotests`), with the same variables; without them it skips itself. It also
measures how long a sync holds up the main thread.

The values never belong in this repository. Behind a proxy, set `NODE_USE_ENV_PROXY=1`.
