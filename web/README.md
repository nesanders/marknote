# Marknote web

Your Marknote notebooks from Google Drive, in the browser. It installs like an app
on Android and iPhone (a PWA) and keeps working offline.

It reads and writes the same files as Marknote desktop's Google Drive sync: one Drive
folder per notebook (by default `Marknote/<notebook>`), notes as Markdown with YAML
front matter (`id`, `created`, `icon`, `tags`), folder icons in `.directory` files.

**Try it without an account:** open the app with `?demo` (sample notes in memory,
nothing is saved).

<img src="../screenshots/web/desktop.png" width="640" alt="Marknote web on a wide screen: a note with math, a diagram, an image and a table">
<img src="../screenshots/web/phone.png" width="640" alt="Marknote web on a phone: notes, a note, editing">

<img src="../screenshots/web/live-editor.png" width="320" alt="Live preview editor with rendered math, diagram and image"> <img src="../screenshots/web/slash-menu.png" width="320" alt="Slash menu"> <img src="../screenshots/web/drag.png" width="320" alt="Dragging a note onto a folder"> <img src="../screenshots/web/encrypted.png" width="320" alt="A note in a locked encrypted notebook asks for the password">

## What it does

- Notebooks, folder tree (expand/collapse), note icons/emoji and tags, created dates.
- Filter by name or `tag:name`, tag chips with *All tags* / *Any tag*, *Contents* to
  search inside notes, tag list with counts.
- Read notes rendered, with **math** (`$…$`, `$$…$$`, KaTeX), **Mermaid diagrams**,
  **images**, tables and code; tick checklist items directly.
- **Live preview editor:** formatting shows as you write and the Markdown syntax
  appears only on the line you are editing. Checkboxes tick, and images, math,
  diagrams and tables are rendered; tap one to edit its source. The text is kept
  exactly as written, so desktop and web never reformat each other's notes.
  *Source* shows the plain Markdown. Edits save automatically; the front matter is
  never shown and is kept.
- **`/` menu** at the start of a line inserts blocks (headings, lists, checklist,
  quote, code, table, divider, math, diagram, image), like the desktop slash menu.
  A formatting bar (bold, italic, heading, list, checklist, quote, code, link,
  image) sits at the bottom.
- **Images:** add from a file or the phone camera, or paste/drop them into the
  editor. They are stored next to the note as `<Note>_<timestamp>.<ext>` (the
  desktop's sketch naming) and linked relatively. Desktop links of the form
  `file:///…/Notes/<Notebook>/…` are found in the notebook too. Images you viewed are
  kept for offline use.
- **Drag and drop** in the tree, as on the desktop: onto a folder moves into it, onto
  a note moves next to it, onto empty space moves to the top level. With touch, hold
  a note, then drag (hold and release opens its menu).
- **Move blocks while editing:** a grip beside the paragraph, heading or list item you are
  in; drag it (on a phone too, no long press) to move the block, or tap it for its menu:
  *Turn into* another kind of block, *Duplicate* (<kbd>Ctrl</kbd>+<kbd>D</kbd>), *Copy link*, *Change case*, *Color*,
  *Move up* / *Move down* (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>↑</kbd> / <kbd>↓</kbd>), *Delete* (<kbd>Ctrl</kbd>+<kbd>K</kbd>; with text
  selected that makes a link). List items take their sub-items along, and with several blocks
  selected all of them go.
- **Quick open** (<kbd>Ctrl</kbd>+<kbd>P</kbd> or <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>O</kbd>, or the notebook's menu): a note by part
  of its name, in all notebooks opened on this device before; the last ones first.
- **Change case** with <kbd>Ctrl</kbd>+<kbd>U</kbd>, <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>U</kbd> and <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>U</kbd>, or *Aa* in the
  Format bar. **Word count** at the right above the note, also of what is selected.
- **Colored text and highlights:** the color button in the Format bar, or *Color* in the block menu;
  <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>H</kbd> uses the last one again ([docs/colors.md](../docs/colors.md)).
- **Image widths and captions:** drag the handle at an image's side; *Add caption…* is in its
  block menu ([docs/images.md](../docs/images.md)).
- **Manual order** (Settings › Sort notes › Manual): drag a note above or below another;
  the order is the same as on the desktop.
- **Links to notes:** the address bar always shows the open note's link,
  `…/marknote/?note=<id>&nb=<notebook>`, ready to copy (or *Copy Link* in the note
  menu). *Copy link* in a block's menu adds `&at=` and the block's first words, and opens the
  note there; pasted into a note it is a page link. The id is the random one in the note's front matter, so a link keeps
  working when the note is renamed or moved, and says nothing about its title. A note
  without one gets it the first time it is opened. Opening a link needs the same
  Google account; a note in an encrypted notebook opens after you unlock it.
- **File attachments** (`/` › *File…*, the + menu, or files dropped on the note or on a
  new block; a CSV file can be converted to a table or a database): any file is uploaded next to the
  note and shown as a card with its type and size; tap it to open the file on Google
  Drive (preview, download, share), or use the download button. The note holds a plain
  link, `[📎 Report.pdf](Report.pdf)` ([docs/attachments.md](../docs/attachments.md)).
  In encrypted notebooks you are asked first: attachments are not encrypted.
- **To-do blocks** (`/todo`, or the + menu): ticked items move to a collapsible Done
  section with the date; due dates with a picker; ordered by hand or by due date; drag rows by their grip to reorder them or
  move them to another to-do block (see [docs/todo.md](../docs/todo.md)).
- **Actions** (`/action`): capture a task from any note. It goes to the bottom of a to-do
  list (the notebook's **Inbox** by default, or any to-do list, chosen from a dropdown), and the
  note gets a live card for it: tick it, edit its text or due date, move it to another list, or
  open the list. The Inbox is a note that appears only while it has something in it
  (see [docs/todo.md](../docs/todo.md#actions)).
- **Database blocks** (`/database`, or the + menu): a table with typed columns
  (text, number, select, date, checkbox) and a saved view with nested filters
  (and/or groups), multi-level sorts and nested group-bys. Drag the edge of a
  column's header to resize it. Stored as a plain
  Markdown table plus a comment with the types and view
  (see [docs/database.md](../docs/database.md)).
- **Comments and suggested edits**: select text, then Comment or Suggest (in the
  bubble beside the selection, the editor's format bar, or Ctrl+Alt+M). The panel
  beside the note lists threads and suggestions in order: reply, resolve, delete,
  accept or reject (one by one or all at once). Insertions show underlined, deletions
  struck through, commented text highlighted. All of it is stored in the note itself,
  as CriticMarkup markers and one hidden line at the end, so it syncs and works the
  same on the desktop (see [docs/review.md](../docs/review.md)). Set your name in Settings.
- **Suggesting mode** (the Editing / Suggesting switch in the editor's format bar), like
  Google Docs: what you type and delete becomes suggested edits others can accept or
  reject, shown underlined and struck through as you type.
- **Share as Google Doc** (in the comments panel): publishes the note as a Google Doc
  and keeps them in sync while the note is open. Text edits go both ways, and
  comments, replies, resolving and suggested edits made in Google Docs show up here
  (accept or reject them from either side). Needs the Google Docs API enabled in your
  Google Cloud project; notes in encrypted notebooks cannot be published
  (see [docs/gdocs.md](../docs/gdocs.md)).
- **Show in Google Drive** on notes, folders and notebooks opens them on drive.google.com,
  to share them with Google's own Share dialog.
- New note / folder, rename, move, delete (to the Drive trash), set icon, edit tags,
  new notebook.
- **Never overwrites another device's edit.** If a note changed elsewhere meanwhile
  (say, on the desktop), both edits are merged. If they touch the same lines, your
  text stays in the note and the other device's version is saved next to it as
  `Name (conflict 2026-11-24 0915).md`, like desktop sync (see [docs/sync.md](../docs/sync.md)).
- **Version History…** in the note menu: earlier versions kept on this device and
  Google Drive's revisions, with what changed. Restore one or save it as a copy.
- **Offline:** notebooks and notes you have opened stay on the device. Edits and new
  notes made offline (or after the Google sign-in expired) wait on the device and
  upload when you are back. Rename/move/delete and new folders need a connection.
- **Encrypted notebooks** made by Marknote desktop: unlock with the password or the
  recovery key, then read and edit as usual. Drive, this device's cache and the offline
  queue only ever hold the encrypted files; the decrypted text lives in memory until
  you lock (Ctrl+Shift+L, the padlock) or after an idle time (Settings). The demo has
  one, "Private" (password `demo password`).
- Light/dark theme, text size, sorting.

## Privacy: your OAuth client stays private

This repository is public, so it contains **no** Google OAuth client and the published
site contains none either (CI checks both). You enter your client ID on each device:

- in the app's first screen, or
- by opening a **setup link** (`…/marknote/#setup=<client id>`, shown in Settings). The
  part after `#` is never sent to the web server; the app stores it in the browser and
  removes it from the address bar. When another client ID is in use already, it asks
  first: signing in gives the owner of that client access to the notes.

The client ID is kept in that browser's `localStorage`; sign-in tokens only in
`sessionStorage` (they expire within an hour). A web client needs no client secret.
Even if someone learns the client ID, Google only accepts it from the origins you list
in step 3 below.

## Set up Google sign-in (once)

Use **the same Google Cloud project as Marknote desktop.** With the `drive.file`
scope, an app only sees files created by that same project, so a client in a
different project would see an empty Drive.

1. [Google Cloud console](https://console.cloud.google.com/) › your Marknote project.
   (No project yet: create one, enable the **Google Drive API**, and set up the
   **OAuth consent screen** as described in the main README: External, scope
   `https://www.googleapis.com/auth/drive.file` (full URL), publishing status **In production**.)
2. *APIs & Services › Credentials › Create credentials › OAuth client ID* ›
   **Web application**.
3. Add where the app runs (exact values; the app's first screen shows them too):
   - **Authorized JavaScript origins:** `https://nesanders.github.io`
   - **Authorized redirect URIs:** `https://nesanders.github.io/marknote/`
   For local testing also add `http://localhost:8080` and `http://localhost:8080/`.
4. Copy the **client ID** (not the secret) and paste it into the app, or open
   `https://nesanders.github.io/marknote/#setup=<client id>` on the device.
5. *Sign in with Google*.

Sign-in uses Google's flow for browser apps: the page goes to Google and comes back
with an access token valid for about an hour. When it expires the app renews it
quietly if you are still signed in to Google in that browser; otherwise it asks you to
sign in again. Your edits are kept on the device meanwhile.

## Install on a phone

- **Android (Chrome):** open the site › menu ⋮ › *Install app* (or *Add to Home screen*).
- **iPhone/iPad (Safari):** Share › *Add to Home Screen*.

On iPhone, Safari may delete the offline copy of a home-screen web app that has not
been opened for a few weeks. Your notes are safe in Drive; just open it online once.

## Develop

```sh
cd web
npm ci
npm test                      # unit tests (front matter, notebooks, conflicts, merging, history, offline)
node test/random-sync.mjs     # saving, with random work of several devices and tabs (options: see the file)
node build.mjs --serve        # http://localhost:8080/  (and /?demo)
node test/e2e.cjs [shots/]    # browser test; needs Playwright with Chromium (E2E_PART=0/3, 1/3, 2/3: a third each, side by side)
```

The site is plain static files built with esbuild (Preact, CodeMirror 6,
markdown-it, DOMPurify) and deployed to GitHub Pages by
`.github/workflows/web-pages.yml`.

## Limits

- No WYSIWYG block editor like the desktop app: the web app edits Markdown with a
  live preview instead (this keeps notes byte-for-byte as written).
- Adding images, moving, renaming and deleting need a connection; text edits and new
  notes work offline.
- Encrypting a notebook, changing its password and removing encryption are done in
  Marknote desktop. (Encryption needs WebAssembly: the page's Content Security Policy
  allows `wasm-unsafe-eval`, which permits compiling WebAssembly but not JavaScript `eval`.)
- Math and diagram libraries load the first time a note uses them (cached afterwards).
