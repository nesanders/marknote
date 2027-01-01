# Comments and suggested edits

A note can carry **comments** (threads on a span of text, with replies, open or
resolved) and **suggested edits** (proposed insertions and deletions, which
anyone can accept or reject). Both live inside the note's Markdown file, so
they sync with the note and survive edits made anywhere. The desktop app and the web
app share the format exactly, and it maps onto Google Docs comment and
suggestion threads.

```markdown
The launch is {--Friday--}{#s1}{++Monday++}{#s1} and the budget is {==£40k==}{#c1}.

<!-- marknote-review {"comments":{"c1":{"posts":[{"author":"Ann","text":"Is this confirmed?","time":"2026-11-30T17:02:00Z"}],"quote":"£40k","status":"open"}},"suggestions":{"s1":{"author":"Ann","time":"2026-11-30T17:01:00Z"}}} -->
```

## Markers

Markers are written in the note's text, using
[CriticMarkup](https://github.com/CriticMarkup/CriticMarkup-toolkit) syntax:

| Marker | Meaning |
| --- | --- |
| `{++text++}` | suggested insertion |
| `{--text--}` | suggested deletion |
| `{==text==}` | the text a comment is on (its **anchor**) |

Each marker may be followed directly by `{#id}`, which ties it to a
suggestion or a comment thread. An id is 1–64 letters, digits, `_` or `-`.
Several markers can share an id. For example, a replacement is a
deletion and an insertion with the same id:

```markdown
{--old--}{#s1}{++new++}{#s1}
```

A suggestion or comment that spans lines is written as one marker per line,
all with the same id.

Rules:

- A marker starts and ends on the same line, and its text is not empty.
- Markers are not recognised inside fenced code blocks or inline code spans.
- Suggestion markers do not nest. A comment anchor can contain whole suggestion
  markers (a comment on suggested text); it cannot contain another anchor.
- The text of an insertion cannot contain `++}`, of a deletion `--}`, and of an
  anchor `==}`.
- A marker without an id is a suggestion or highlight of its own. It can be
  accepted or rejected, but has no author or thread.

- In a heading an id is no label of the heading (`# Title {#label}`), which a
  Markdown parser may take it for: the desktop app reads such headings again.
- In suggesting mode, code cannot be marked. Where all of a piece of inline code
  is deleted along with text around it, the marks go around it; a part of it is
  edited directly, and code blocks are not changed on the desktop.

Anything that breaks these rules is ordinary text.

## The review data

The threads are in one HTML comment line, the last line of the note,
separated from the text above it by a blank line:

```
<!-- marknote-review {json} -->
```

It is written the same way as a database block's JSON (docs/database.md):
keys sorted, no spaces, and `<` and `>` written as `<` and `>`.
A line that is not valid JSON is ordinary text. If a note has more than one
such line, only the last counts.

The line is not shown, and it is not a place for the caret or for text: what is
typed at the end of the note goes before the blank line over it, which is not
of the note as people see it. Other blank lines there are new paragraphs that
are still empty; they stay while the note is edited.

```json
{
  "comments": {
    "c1": {
      "quote": "£40k",
      "status": "open",
      "posts": [
        {"author": "Ann", "time": "2026-11-30T17:02:00Z", "text": "Is this confirmed?"},
        {"author": "Ben", "time": "2026-11-30T18:10:00Z", "text": "Yes."}
      ]
    }
  },
  "suggestions": {
    "s1": {"author": "Ann", "time": "2026-11-30T17:01:00Z"}
  }
}
```

- `comments`: threads keyed by id.
  - `quote` is the anchored text when the comment was made.
  - `status` is `open` or `resolved`.
  - `posts` lists the first post and then the replies, each with an `author`,
    a UTC `time` (`YYYY-MM-DDTHH:MM:SSZ`) and its `text`.
- `suggestions`: who suggested what and when, keyed by id.
- Other keys, at either level, are kept as they are. A later Google Docs
  link will store its ids here.

A thread whose anchor is gone (its text was deleted) is kept and shown as
"text removed" until someone deletes it. A suggestion entry without markers is
dropped on the next change. When nothing is left, the line is removed.

## Operations

These are shared by both apps and tested by `src/autotests/data/review.json`.
Offsets count UTF-16 code units in the whole note.

| Operation | Effect |
| --- | --- |
| `comment {from, to, id, author, time, text}` | Wraps the range in an anchor and starts a thread. The range must be on one line, outside code, and must not touch another anchor. A suggestion marker it touches is taken in whole. |
| `reply {id, author, time, text}` | Adds a post. |
| `resolve {id}` / `reopen {id}` | Sets the thread's status. The anchor stays. |
| `deleteComment {id}` | Removes the thread and unwraps its anchors. |
| `suggest {from, to, insert, id, author, time}` | Suggests replacing the range with `insert`. An empty range is an insertion, an empty `insert` is a deletion. The range must be on one line, outside code, and must not touch any marker. It can be inside an anchor's text. `insert` is one line. |
| `accept {id}` / `reject {id}` | Resolves every marker with that id. Accepting keeps an insertion's text and drops a deletion's; rejecting does the reverse. A marker without an id is named `@` and its offset. An anchor left empty is removed. |
| `acceptAll` / `rejectAll` | All suggestions. |

An operation that does not fit (a bad range, an unknown id) changes nothing.

In a note linked to a Google Doc (docs/gdocs.md), accepting or rejecting a
linked suggestion and deleting a linked thread also add an entry to the link's
`outbox`, unless the operation has `"quiet": true` (the sync itself).

## Suggesting mode

In suggesting mode, edits become suggestions by the current author. Both apps
follow these rules (`suggestEdit` in the shared code, cases under `edits` in
`src/autotests/data/review.json`).

- **Typing** goes into the author's insertion marker at the cursor, including
  when the cursor is just after one. Otherwise it starts a new marker. Typing
  inside someone else's marker goes after it.
- **Deleting** wraps the text in a deletion marker. Deleting the author's own
  suggested insertion really deletes it, and the marker goes when it is empty.
  Text already suggested for deletion, other people's insertions and marker
  syntax are left as they are. Backspace or Delete next to them moves on to
  the next character that can be deleted.
- **Replacing a selection** gives a deletion and an insertion with the same id.
- **Merging:** the author's adjacent markers of the same kind merge into the
  one that was there first. Typing on in a suggestion already linked to a
  Google Doc changes it, and the next sync replaces the Doc's copy
  (docs/gdocs.md); two suggestions that are both in the Doc are never merged.
- **Not tracked:** line breaks (typed directly; deleting one does nothing) and
  text in code, which is edited directly.
- **Line breaks never split a marker** (`lineBreakAt` in the shared code,
  cases under `breaks`). A break typed inside a marker's text closes the
  marker before it and reopens it after it, with the same id; at the edge of
  its text or in its syntax, the break goes just outside the marker. This holds
  for Enter (a new block or paragraph) and for line breaks in pasted text, in
  either mode.

## Modes and accepting several at once

The desktop editor has three modes, chosen in its toolbar as in Google Docs:
**Editing** (the default each time the app starts), **Suggesting** (above) and
**Viewing**, where the note cannot be changed but comments can still be added
and replied to. Selected text or blocks holding suggestions offer to accept or
reject every suggestion whose markers the selection touches, as one undo step;
the Comments panel can accept or reject them all.

## Editing around markers

In the editors' formatted view, marker syntax (`{++`, `++}{#s1}` and so on) is
hidden in every mode, and the caret steps over it. Edits made directly (not
suggesting) follow these rules (`directEdit` in the shared code, cases under
`direct` in `src/autotests/data/review.json`):

- Marker syntax is never cut in part. Backspace or Delete that reaches it
  deletes the next character people see instead.
- A marker whose text is all deleted goes as a whole.
- Typing at either end of a marker's text goes into it; typing at a position
  inside its syntax goes into its text (opening syntax) or after it (closing
  syntax).
- A line break inside a marker's text closes the marker before it and reopens
  it after, with the same id.

The Markdown source views show the syntax as it is.

The tags of colored text ([colors.md](colors.md)) are hidden and kept whole in the
same way. Two things differ: text typed over all of a colored text has its color,
and blanks before a line break end the line, after the tag that is closed there.

## Display

Open comment anchors are highlighted, and resolved ones are not. Insertions
are underlined and deletions struck through, both in the suggestion colour.
The ids are not shown. In the source editors the markers are shown dimmed.
