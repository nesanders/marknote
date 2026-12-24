// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Actions and the Inbox (docs/todo.md, "Actions"): a card in one note that is a
// live view of a row (a to-do item with an id) in a to-do block of another
// note. Everything here works on note texts as plain strings and has no UI and
// no library, so the desktop app can port it and check it against the same
// fixtures (src/autotests/data/action.json).

import * as Todo from './todo.js';
import * as FM from './frontmatter.js';
import { withoutColors } from './colors.js';
import { stringify } from './database.js';

export const INBOX_NAME = 'Inbox.md';
export const INBOX_TITLE = 'Inbox';
const ID_RE = /^[a-z0-9]{4,8}$/;
const CARD_RE = /^<!--\s*marknote-action\s+(\{.*\})\s*-->\s*$/;
const ID_ALPHABET = 'abcdefghijklmnopqrstuvwxyz0123456789';

// ---------------------------------------------------------------------------
// Row ids

/** A fresh row id (4 characters of a-z0-9; longer only when a note is nearly full of ids). */
export function newRowId(taken = new Set(), rand = Math.random) {
    for (let len = 4; len <= 8; ++len) {
        for (let tries = 0; tries < 40; ++tries) {
            let id = '';
            for (let i = 0; i < len; ++i) id += ID_ALPHABET[Math.floor(rand() * ID_ALPHABET.length)];
            if (!taken.has(id)) return id;
        }
    }
    throw new Error('No free row id');
}

export const isRowId = (id) => typeof id === 'string' && ID_RE.test(id);

// ---------------------------------------------------------------------------
// The card line

/** The card on a line: {id, to, meta} (meta holds every key, unknown ones too), or null. */
export function parseCardLine(line) {
    const m = CARD_RE.exec(line.replace(/\r$/, ''));
    if (!m) return null;
    let meta;
    try {
        meta = JSON.parse(m[1]);
    } catch {
        return null;
    }
    if (meta === null || typeof meta !== 'object' || Array.isArray(meta)) return null;
    if (!isRowId(meta.id) || typeof meta.to !== 'string' || !meta.to) return null;
    return { id: meta.id, to: meta.to, meta };
}

/** The line for a card: keys sorted, no spaces, "<" and ">" escaped (as the database marker). */
export function cardLine({ id, to, meta = {} }) {
    return `<!-- marknote-action ${stringify({ ...meta, id, to })} -->`;
}

/** The cards in a body (not in code fences): [{start, end, id, to, meta}], each one line. */
export function findCards(body) {
    const lines = body.replace(/\r\n/g, '\n').split('\n');
    const cards = [];
    let fence = null;
    for (let i = 0; i < lines.length; ++i) {
        const f = /^ {0,3}(`{3,}|~{3,})(.*)$/.exec(lines[i]);
        if (fence) {
            if (f && f[1][0] === fence.ch && f[1].length >= fence.len && !f[2].trim()) fence = null;
            continue;
        }
        if (f && !(f[1][0] === '`' && f[2].includes('`'))) {
            fence = { ch: f[1][0], len: f[1].length };
            continue;
        }
        if (!lines[i].includes('marknote-action')) continue;
        const card = parseCardLine(lines[i]);
        if (card) cards.push({ ...card, start: i, end: i + 1 });
    }
    return cards;
}

/** Which card line a card is: the one at line `hint` if it is that card, else the first with its id and target. */
function cardAt(body, card, hint) {
    const cards = findCards(body);
    return cards.find((c) => c.start === hint && c.id === card.id && c.to === card.to) ?? cards.find((c) => c.id === card.id && c.to === card.to) ?? null;
}

/** The text with a card's row id and target changed ({id, to}; other keys stay), or null when the card is not there. */
export function replaceCard(text, card, next, hint = -1) {
    const { raw, body } = FM.split(text);
    const hit = cardAt(body, card, hint);
    if (!hit) return null;
    const lines = body.split('\n');
    const cr = lines[hit.start].endsWith('\r') ? '\r' : '';
    lines[hit.start] = cardLine({ id: next.id, to: next.to, meta: hit.meta }) + cr;
    return FM.join(raw, lines.join('\n'));
}

/** The text without a card's line (and one of the blank lines around it), or null when the card is not there. */
export function removeCard(text, card, hint = -1) {
    const { raw, body } = FM.split(text);
    const hit = cardAt(body, card, hint);
    if (!hit) return null;
    const lines = body.split('\n');
    const blank = (i) => i < 0 || i >= lines.length || !lines[i].trim();
    const both = hit.start > 0 && blank(hit.start - 1) && hit.start + 1 < lines.length && blank(hit.start + 1);
    lines.splice(hit.start, both ? 2 : 1);
    return FM.join(raw, lines.join('\n'));
}

// ---------------------------------------------------------------------------
// Rows by id: a memoised index per note text

/** Headings (ATX, outside code) above each block, and the block's number. */
function annotate(body, blocks) {
    if (!blocks.length) return;
    const lines = body.replace(/\r\n/g, '\n').split('\n');
    let fence = null;
    let heading = '';
    let b = 0;
    for (let i = 0; i < lines.length && b < blocks.length; ++i) {
        while (b < blocks.length && blocks[b].start === i) {
            blocks[b].heading = heading;
            blocks[b].ordinal = b + 1;
            b += 1;
        }
        if (b >= blocks.length) break;
        const f = /^ {0,3}(`{3,}|~{3,})(.*)$/.exec(lines[i]);
        if (fence) {
            if (f && f[1][0] === fence.ch && f[1].length >= fence.len && !f[2].trim()) fence = null;
            continue;
        }
        if (f && !(f[1][0] === '`' && f[2].includes('`'))) {
            fence = { ch: f[1][0], len: f[1].length };
            continue;
        }
        const h = /^ {0,3}#{1,6}[ \t]+(.*?)(?:[ \t]+#+)?[ \t]*$/.exec(lines[i]);
        if (h && h[1].trim()) heading = withoutColors(h[1].trim());
    }
}

const EMPTY_INDEX = Object.freeze({ blocks: Object.freeze([]), rows: new Map(), body: '' });

/** A note text's to-do blocks and its rows by id: {body, blocks, rows: Map(id → {block, list, index, item, line})}. */
export function buildIndex(text) {
    // Cheap pre-test: no marker, no blocks (the common case in a big notebook).
    if (!text || !text.includes('marknote-todo')) return EMPTY_INDEX;
    stats.parses += 1;
    const body = FM.split(text).body;
    const blocks = Todo.findBlocks(body);
    annotate(body, blocks);
    const rows = new Map();
    blocks.forEach((block, b) => {
        for (const list of ['open', 'done']) {
            block[list].forEach((item, index) => {
                if (item.id && !rows.has(item.id)) rows.set(item.id, { block: b, list, index, item, line: item.line });
            });
        }
    });
    return { body, blocks, rows };
}

/** Counts, for tests: how often a note text was parsed. */
export const stats = { parses: 0 };

const MEMO_MAX = 256;
const memo = new Map(); // key → {text, index}, least recently used first

/**
 * buildIndex(text), remembered per key (a note's id) for as long as the note's
 * text is the exact same string: looking up a row costs a map lookup, and
 * many cards on one note parse it once. A changed text is parsed again.
 */
export function indexFor(key, text) {
    const hit = memo.get(key);
    if (hit && hit.text === text) {
        memo.delete(key);
        memo.set(key, hit);
        return hit.index;
    }
    const index = buildIndex(text);
    memo.delete(key);
    memo.set(key, { text, index });
    if (memo.size > MEMO_MAX) memo.delete(memo.keys().next().value);
    return index;
}

export function clearIndexMemo() {
    memo.clear();
}

/** Where a row is, or undefined. */
export const findRow = (index, id) => index.rows.get(id);

/** The row's data as plain values (what moves with it). */
function rowData(item) {
    return { indent: item.indent, bullet: item.bullet, checked: item.checked, text: item.text, due: item.due, done: item.done, id: item.id, extra: [...item.extra] };
}

/** All ids used in a text's rows. */
export function usedIds(text) {
    return new Set(buildIndex(text).rows.keys());
}

function viaBody(text, fn) {
    const { raw, body } = FM.split(text);
    const out = fn(body);
    return out === null ? null : FM.join(raw, out);
}

// ---------------------------------------------------------------------------
// Operations (text in, text out; null when they do not apply)

/**
 * A row edited in its note: {type: 'toggle', checked}, {type: 'due', date|null}
 * or {type: 'text', text}. Ticking follows the to-do rules (it moves to Done).
 */
export function editRow(text, id, edit, today = Todo.localToday()) {
    const loc = findRow(buildIndex(text), id);
    if (!loc) return null;
    return viaBody(text, (body) => Todo.apply(body, { ...edit, line: loc.line }, today));
}

/** Takes a row out of its note: {text, row} (row: what putRow takes), or null. */
export function takeRow(text, id, today = Todo.localToday()) {
    const loc = findRow(buildIndex(text), id);
    if (!loc) return null;
    const row = rowData(loc.item);
    const out = viaBody(text, (body) => Todo.apply(body, { type: 'remove', line: loc.line }, today));
    return out === null ? null : { text: out, row };
}

/**
 * Puts a row at the bottom of the open list of the `block`th to-do block of a
 * note (a ticked row goes to the top of Done). A row keeps its id unless the
 * note already has it; a row without one gets a fresh one. Returns
 * {text, id}, or null when there is no such block.
 */
export function putRow(text, block, row, { today = Todo.localToday(), rand = Math.random } = {}) {
    const index = buildIndex(text);
    const target = index.blocks[block];
    if (!target) return null;
    const taken = new Set(index.rows.keys());
    const id = row.id && !taken.has(row.id) ? row.id : newRowId(taken, rand);
    const out = viaBody(text, (body) => Todo.apply(body, { type: 'insert', line: target.start, item: { ...row, id } }, today));
    return out === null ? null : { text: out, id };
}

/** A new open row (text, optional due date, optional fixed id) at the bottom of a block. */
export function appendRow(text, block, { text: rowText, due = null, id = null }, opts = {}) {
    return putRow(text, block, { text: rowText, due, id, checked: false }, opts);
}

/** Adds a note's front-matter id if it has none: {text, id}. */
export function withNoteId(text, newId = FM.newId) {
    const { raw, body } = FM.split(text);
    const have = FM.value(raw, 'id');
    if (have && typeof have === 'string') return { text, id: have };
    const id = newId();
    return { text: FM.join(FM.setValue(raw, 'id', id), body), id };
}

/** The text with one more empty to-do block at its end (a note with none). */
export function withTodoBlock(text) {
    const { raw, body } = FM.split(text);
    const lines = body.replace(/\s+$/, '');
    return FM.join(raw, `${lines}${lines ? '\n\n' : ''}<!-- marknote-todo -->\n`);
}

// ---------------------------------------------------------------------------
// The Inbox

/** A new Inbox note: front matter with `inbox: true`, the title and one empty to-do block. */
export function newInboxText(now = new Date()) {
    return FM.join(FM.setValue(FM.initialRaw(now), 'inbox', true), `# ${INBOX_TITLE}\n\n<!-- marknote-todo -->\n`);
}

/** Whether a note's front matter marks it as the Inbox. */
export function isInboxText(text) {
    return FM.parse(FM.split(text ?? '').raw).inbox;
}

/**
 * Whether an Inbox has nothing in it: no rows (open or done) and nothing but
 * its title (one heading line) and empty to-do blocks. Such an Inbox is hidden.
 */
export function isEmptyInbox(text) {
    const { body } = FM.split(text ?? '');
    const lines = body.replace(/\r\n/g, '\n').split('\n');
    const covered = new Set();
    for (const block of Todo.findBlocks(body)) {
        if (block.open.length || block.done.length) return false;
        for (let i = block.start; i < block.end; ++i) covered.add(i);
    }
    let title = false;
    for (let i = 0; i < lines.length; ++i) {
        if (covered.has(i) || !lines[i].trim()) continue;
        if (!title && /^ {0,3}#{1,6}[ \t]/.test(lines[i])) {
            title = true;
            continue;
        }
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Destinations: every to-do block of the notebook

/**
 * The destination list for a notebook: notes = [{id, title, path, text}], text
 * undefined for a note that is not loaded or locked (counted in `skipped`).
 * Returns {entries, skipped}; an entry is {key, itemId, block, label, open, inbox}.
 * "Inbox" is always first: the first block of the Inbox note (itemId null when
 * there is none yet). The others follow by note path, then block order.
 * `index(note)` gives a note's index (default: memoised by note id).
 */
export function destinations(notes, inboxId = null, index = (n) => indexFor(n.id, n.text)) {
    const entries = [{ key: 'inbox', itemId: inboxId, block: 0, label: INBOX_TITLE, open: 0, inbox: true }];
    let skipped = 0;
    // By path, compared case-insensitively by UTF-16 code unit (the same everywhere).
    const key = (n) => (n.path ?? n.title).toLowerCase();
    const sorted = [...notes].sort((a, b) => (key(a) < key(b) ? -1 : key(a) > key(b) ? 1 : 0));
    for (const note of sorted) {
        if (note.text === undefined) {
            skipped += 1;
            continue;
        }
        if (!note.text.includes('marknote-todo')) continue;
        const idx = index(note);
        idx.blocks.forEach((block, b) => {
            if (note.id === inboxId && b === 0) {
                entries[0].open = block.open.length;
                return;
            }
            const where = placeName(note.title, block);
            entries.push({ key: `${note.id}#${b}`, itemId: note.id, block: b, label: `${note.title} › ${where} (${block.open.length} open)`, open: block.open.length, inbox: false });
        });
    }
    return { entries, skipped };
}

/** The nearest heading above a block, else "to-do list N" (a heading that is just the note's title does not count). */
function placeName(title, block) {
    return block.heading && block.heading !== title ? block.heading : `to-do list ${block.ordinal}`;
}

/** The label of the place a row is in: "Inbox", or "Note title › heading". */
export function locationLabel(title, index, loc, isInbox) {
    const block = index.blocks[loc.block];
    if (isInbox && loc.block === 0) return INBOX_TITLE;
    return `${title} › ${placeName(title, block)}`;
}

// ---------------------------------------------------------------------------
// Merging appends (docs/sync.md)

const TASK_LINE = /^ {0,3}[-*+][ \t]+\[[ xX]\]/;

/**
 * Whether inserting lines at line `at` of `base` (lines, with their line
 * breaks) lands inside or at the end of the open list of a to-do block, and
 * the inserted lines are task items (with their notes). Used by merge3.
 */
export function isListAppend(baseText, at, inserted) {
    if (!inserted.length || !TASK_LINE.test(inserted[0])) return false;
    for (const block of Todo.findBlocks(baseText)) {
        const last = block.open[block.open.length - 1];
        const end = last ? last.line + last.extra.length + 1 : block.start + 1;
        if (at > block.start && at <= end) return true;
    }
    return false;
}
