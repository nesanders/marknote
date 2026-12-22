// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Actions and the Inbox (docs/todo.md, "Actions") between the pure rules
// (./actions.js) and the library: finding what a card points to, the
// destination list, capturing, editing a row from its card, and moving it.
// No UI here: a `ctx` stands for the note that holds the card(s):
//   {noteId, text(), apply(fullText), toast?(message, kind?)}
// text() is that note's current text (the editor's, when it is being edited,
// which may be newer than the library's) and apply() puts a new text into it.

import * as Actions from './actions.js';
import { isConflictCopy } from './library.js';

/** The text of a note as the caller sees it. */
function textOf(library, ctx, itemId) {
    return ctx && itemId === ctx.noteId ? ctx.text() : library.text(itemId);
}

/** Writes a note's new text: through the caller when it is the note being edited, else a normal save. */
async function commit(library, ctx, itemId, text) {
    const r = itemId === ctx?.noteId ? await ctx.apply(text) : await library.saveNote(itemId, text);
    if (r?.conflictCopy) ctx?.toast?.(`This note was also changed on another device. Your version stays here; the other device’s version was saved as “${r.conflictCopy.title}”.`, 'warning');
    return r;
}

/**
 * What a card points to, read live from the library's in-memory texts:
 * {status: 'ok'|'no-note'|'no-row'|'locked'|'loading', item, text, index, loc, row, title, place}.
 * Costs a map lookup for the note, one for the text and one for the row;
 * the note is parsed only when its text is a different string than last time.
 */
export function resolveCard(library, card, ctx = null) {
    const item = library.noteByFrontId(card.to);
    if (!item) return { status: 'no-note', item: null };
    if (library.isLockedNote(item.id)) return { status: 'locked', item, title: item.title };
    const text = textOf(library, ctx, item.id);
    if (text === undefined) return { status: library.locked ? 'locked' : 'loading', item, title: item.title };
    // A note edited here is indexed under its own key, so the library's copy keeps its index.
    const key = ctx && item.id === ctx.noteId ? `ctx:${item.id}` : item.id;
    const index = Actions.indexFor(key, text);
    const loc = Actions.findRow(index, card.id);
    if (!loc) return { status: 'no-row', item, text, title: item.title };
    const inbox = library.inboxItem()?.id === item.id;
    return { status: 'ok', item, text, index, loc, row: loc.item, title: item.title, inbox, place: Actions.locationLabel(item.title, index, loc, inbox) };
}

/**
 * The destination list for the dropdown (docs/todo.md): every to-do block of
 * the notebook, "Inbox" first. Built when asked for, from the cached texts,
 * and kept until the library's tree changes. With `ctx`, the note being
 * edited counts with its current text.
 */
export function destinationsOf(library, ctx = null) {
    const build = () => {
        const inbox = library.inboxItem();
        const notes = [];
        for (const item of library.items.values()) {
            if (item.isFolder || isConflictCopy(item)) continue;
            const text = textOf(library, ctx, item.id);
            notes.push({ id: item.id, title: item.title, path: library.pathOf(item.id), text, own: ctx?.noteId === item.id && text !== library.text(item.id) });
        }
        return Actions.destinations(notes, inbox?.id ?? null, (n) => Actions.indexFor(n.own ? `ctx:${n.id}` : n.id, n.text));
    };
    // The cached list is for the library's own texts; the note being edited may differ.
    if (ctx && textOf(library, ctx, ctx.noteId) !== library.text(ctx.noteId)) return build();
    const c = library.cache();
    c.destinations ??= build();
    return c.destinations;
}

/**
 * Captures an action: the row goes to the bottom of the open list of `dest`
 * (an entry of destinationsOf), the target note is saved. Returns the card
 * {id, to} to write into the source note, which the caller does after this
 * has succeeded (so a failure leaves no card without a row).
 */
export async function capture(library, ctx, { text, due = null, dest }) {
    text = (text ?? '').replace(/\s+/g, ' ').trim();
    if (!text) throw new Error('Write what to do.');
    if (library.locked) throw new Error('Unlock the notebook first.');
    let itemId = dest.itemId;
    if (dest.inbox && !itemId) itemId = (await library.createInbox()).id;
    if (!library.items.has(itemId)) throw new Error('That list is gone.');
    let current = textOf(library, ctx, itemId);
    if (current === undefined) throw new Error('That note is locked or not loaded yet.');
    let block = dest.block;
    if (dest.inbox) {
        block = 0;
        if (!Actions.buildIndex(current).blocks.length) current = Actions.withTodoBlock(current);
    }
    const noted = Actions.withNoteId(current);
    const put = Actions.appendRow(noted.text, block, { text, due });
    if (!put) throw new Error('That list is gone.');
    await commit(library, ctx, itemId, put.text);
    return { id: put.id, to: noted.id };
}

/** An edit made on a card ({type: 'toggle', checked} | {type: 'due', date} | {type: 'text', text}) applied to its row. */
export async function editFromCard(library, ctx, card, edit) {
    const r = resolveCard(library, card, ctx);
    if (r.status !== 'ok') return false;
    const out = Actions.editRow(r.text, card.id, edit);
    if (out === null) return false;
    await commit(library, ctx, r.item.id, out);
    return true;
}

/**
 * Moves a card's row to another to-do block (an entry of destinationsOf),
 * with its notes and sub-items, keeping it done if it was. The new place is
 * written first, then the card's `to`, then the old place is cleaned up, so a
 * failure in between leaves the row twice rather than lost. Returns the new
 * {id, to} of the card (the id changes only if the target note already had it).
 * `cardLine` is the card's line in its own note (to find it again).
 */
export async function moveCard(library, ctx, card, dest, cardLine = -1) {
    const from = resolveCard(library, card, ctx);
    if (from.status !== 'ok') throw new Error('That action is not in its list any more.');
    let destId = dest.itemId;
    if (dest.inbox && !destId) destId = (await library.createInbox()).id;
    if (!library.items.has(destId)) throw new Error('That list is gone.');
    // Working copies of the notes involved, written once each.
    const work = new Map();
    const get = (id) => (work.has(id) ? work.get(id) : textOf(library, ctx, id));
    const taken = Actions.takeRow(get(from.item.id), card.id);
    if (!taken) throw new Error('That action is not in its list any more.');
    work.set(from.item.id, taken.text);
    let destText = get(destId);
    if (destText === undefined) throw new Error('That note is locked or not loaded yet.');
    let block = dest.block;
    if (dest.inbox) {
        block = 0;
        if (!Actions.buildIndex(destText).blocks.length) destText = Actions.withTodoBlock(destText);
    }
    const noted = Actions.withNoteId(destText);
    const put = Actions.putRow(noted.text, block, taken.row);
    if (!put) throw new Error('That list is gone.');
    work.set(destId, put.text);
    const next = { id: put.id, to: noted.id };
    // The card, in the note that holds it.
    const holder = ctx.noteId;
    const holderText = Actions.replaceCard(get(holder) ?? ctx.text(), card, next, cardLine);
    if (holderText !== null) work.set(holder, holderText);
    // New place first, then the card's note, then the old place.
    const order = [destId, holder, from.item.id].filter((id, i, all) => work.has(id) && all.indexOf(id) === i);
    for (const id of order) {
        // Typed on while the ones before were saved: the same change, made in the text as it is now.
        let text = work.get(id);
        if (id !== destId && get(id) !== undefined) {
            text = textOf(library, ctx, id);
            if (id === from.item.id) text = Actions.takeRow(text, card.id)?.text ?? text;
            if (id === holder) text = Actions.replaceCard(text, card, next, cardLine) ?? text;
        }
        await commit(library, ctx, id, text);
    }
    return next;
}

/** Removes a card's line from the note that holds it (the row, if any, stays in its list). */
export async function removeCard(library, ctx, card, cardLine = -1) {
    const out = Actions.removeCard(ctx.text(), card, cardLine);
    if (out !== null) await ctx.apply(out);
    return out !== null;
}
