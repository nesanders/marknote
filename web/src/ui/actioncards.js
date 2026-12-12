// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Action cards (docs/todo.md, "Actions"): a compact row that is a live view of
// a to-do item in another note. Plain DOM, so the rendered note and the editor
// share it. A card reads its row from the library's cached texts (see
// ../actionflow.js) and edits it there; it is drawn again only when what it
// shows has changed, whichever note that was in.

import * as Todo from '../todo.js';
import { resolveCard, destinationsOf, editFromCard, moveCard, removeCard } from '../actionflow.js';
import { openDuePicker } from './duepicker.js';
import { openDestinationPicker } from './destpicker.js';

const SVG = 'http://www.w3.org/2000/svg';
const OPEN_ICON = 'M14 4h6v6M20 4l-9 9M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5';

function openIcon() {
    const svg = document.createElementNS(SVG, 'svg');
    svg.setAttribute('viewBox', '0 0 24 24');
    svg.setAttribute('width', '15');
    svg.setAttribute('height', '15');
    svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor');
    svg.setAttribute('stroke-width', '1.8');
    svg.setAttribute('stroke-linecap', 'round');
    svg.setAttribute('stroke-linejoin', 'round');
    svg.setAttribute('aria-hidden', 'true');
    const path = document.createElementNS(SVG, 'path');
    path.setAttribute('d', OPEN_ICON);
    svg.appendChild(path);
    return svg;
}

/** What a card shows, as a string: it is drawn again only when this changes. */
function signature(r) {
    if (r.status !== 'ok') return `${r.status}|${r.title ?? ''}`;
    const row = r.row;
    return [r.item.id, r.place, row.text, row.due, row.checked, row.done].join('\u0001');
}

// One listener per library for all cards.
const hubs = new WeakMap();

class Hub {
    constructor(library) {
        this.library = library;
        this.cards = new Set();
        this.onTree = () => this.check();
    }
    add(card) {
        if (!this.cards.size) this.library.addEventListener('tree', this.onTree);
        this.cards.add(card);
    }
    remove(card) {
        this.cards.delete(card);
        if (!this.cards.size) this.library.removeEventListener('tree', this.onTree);
    }
    check() {
        for (const card of [...this.cards]) card.check();
    }
    /** The note being edited changed (the editor's text is newer than the library's). */
    pokeSelf(noteId) {
        for (const card of [...this.cards]) if (card.itemId === noteId) card.check();
    }
}

export function hubFor(library) {
    let hub = hubs.get(library);
    if (!hub) hubs.set(library, (hub = new Hub(library)));
    return hub;
}

/** How many cards are listening (for tests). */
export const cardCount = (library) => hubs.get(library)?.cards.size ?? 0;

class Card {
    constructor(host, { library, ctx, card, line, onResize }) {
        this.host = host;
        this.library = library;
        this.ctx = ctx;
        this.card = { ...card };
        this.line = line;
        this.onResize = onResize;
        this.sig = null;
        this.itemId = null;
        this.editing = false;
        this.dirty = false;
        this.renders = 0;
    }

    start() {
        hubFor(this.library).add(this);
        this.check();
    }

    destroy() {
        hubFor(this.library).remove(this);
        this.host.replaceChildren();
    }

    check() {
        const r = resolveCard(this.library, this.card, this.ctx);
        this.itemId = r.item?.id ?? null;
        const sig = signature(r);
        if (sig === this.sig) return;
        if (this.editing) {
            this.dirty = true; // after the text is committed
            return;
        }
        this.sig = sig;
        this.draw(r);
    }

    fail(e) {
        this.ctx.toast?.(e?.message ?? String(e), 'error');
        this.sig = null; // draw what the library has, undoing a change that did not happen
        this.check();
    }

    draw(r) {
        this.renders += 1;
        const host = this.host;
        host.classList.add('action-card'); // (the editor's host keeps its own class)
        host.classList.remove('checked');
        host.replaceChildren();
        host.dataset.state = r.status;
        if (r.status !== 'ok') {
            const msg = document.createElement('span');
            msg.className = 'action-missing';
            msg.textContent = r.status === 'locked' ? 'Locked note: unlock to edit' : r.status === 'loading' ? 'Loading…' : 'Action not found';
            host.appendChild(msg);
            if (r.status === 'no-note' || r.status === 'no-row') {
                const remove = this.button('action-remove', 'Remove', 'Remove this card (the list is not changed)');
                remove.addEventListener('click', () => removeCard(this.library, this.ctx, this.card, this.line()).catch((e) => this.fail(e)));
                host.appendChild(remove);
            }
            this.onResize?.();
            return;
        }
        const { row } = r;
        const today = Todo.localToday();
        if (row.checked) host.classList.add('checked');
        const box = document.createElement('input');
        box.type = 'checkbox';
        box.className = 'action-check';
        box.checked = row.checked;
        box.setAttribute('aria-label', row.checked ? 'Done' : 'Not done');
        box.addEventListener('click', (e) => {
            e.preventDefault();
            editFromCard(this.library, this.ctx, this.card, { type: 'toggle', checked: !row.checked }).catch((err) => this.fail(err));
        });
        host.appendChild(box);

        const text = document.createElement('span');
        text.className = 'action-text';
        text.textContent = row.text || 'Untitled';
        text.tabIndex = 0;
        text.title = 'Click to edit the text';
        text.addEventListener('click', () => this.editText(text, row.text));
        text.addEventListener('keydown', (e) => (e.key === 'Enter' || e.key === ' ') && (e.preventDefault(), this.editText(text, row.text)));
        host.appendChild(text);

        if (row.due) {
            const { label, state } = Todo.dueInfo(row.due, today);
            const chip = this.button('due-chip' + (state && !row.checked ? ' ' + state : ''), `📅 ${label}`, `Due ${row.due}`);
            chip.addEventListener('click', () => openDuePicker(chip, row.due, (date) => this.edit({ type: 'due', date })));
            host.appendChild(chip);
        } else if (!row.checked) {
            const add = this.button('due-add', '📅', 'Add due date');
            add.setAttribute('aria-label', 'Add due date');
            add.addEventListener('click', () => openDuePicker(add, null, (date) => this.edit({ type: 'due', date })));
            host.appendChild(add);
        }
        if (row.done) {
            const done = document.createElement('span');
            done.className = 'done-date';
            done.textContent = `✓ ${Todo.dueInfo(row.done, today).label}`;
            done.title = `Completed ${row.done}`;
            host.appendChild(done);
        }

        const dest = this.button('action-dest', '', `In ${r.place}: choose another list`);
        const label = document.createElement('span');
        label.textContent = r.place;
        dest.append(label, ' ▾');
        dest.addEventListener('click', () => this.pickDestination(dest));
        host.appendChild(dest);

        const open = this.button('action-open', '', 'Open the list');
        open.setAttribute('aria-label', 'Open the list');
        open.appendChild(openIcon());
        open.addEventListener('click', () => this.ctx.open?.(r.item));
        host.appendChild(open);
        this.onResize?.();
    }

    button(cls, text, title) {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = cls;
        b.textContent = text;
        if (title) b.title = title;
        b.addEventListener('mousedown', (e) => e.preventDefault()); // not the editor's caret
        return b;
    }

    edit(change) {
        editFromCard(this.library, this.ctx, this.card, change).catch((e) => this.fail(e));
    }

    editText(span, current) {
        if (this.editing) return;
        this.editing = true;
        const input = document.createElement('input');
        input.type = 'text';
        input.className = 'action-edit';
        input.value = current;
        input.setAttribute('aria-label', 'Action text');
        span.replaceWith(input);
        input.focus();
        input.select();
        let finished = false;
        const finish = (save) => {
            if (finished) return;
            finished = true;
            this.editing = false;
            const value = input.value.trim();
            if (save && value && value !== current) {
                this.dirty = false;
                this.edit({ type: 'text', text: value });
            } else if (this.dirty) {
                this.dirty = false;
                this.sig = null;
                this.check();
            } else {
                input.replaceWith(span);
            }
        };
        input.addEventListener('keydown', (e) => {
            if (e.key === 'Enter' && !e.isComposing) {
                e.preventDefault();
                finish(true);
            } else if (e.key === 'Escape') {
                e.preventDefault();
                e.stopPropagation();
                finish(false);
            }
        });
        input.addEventListener('blur', () => finish(true));
    }

    pickDestination(anchor) {
        const r = resolveCard(this.library, this.card, this.ctx);
        if (r.status !== 'ok') return;
        openDestinationPicker(anchor, {
            load: () => destinationsOf(this.library, this.ctx),
            isCurrent: (e) => (e.inbox ? r.inbox && r.loc.block === 0 : e.itemId === r.item.id && e.block === r.loc.block),
            onPick: async (entry) => {
                try {
                    const next = await moveCard(this.library, this.ctx, this.card, entry, this.line());
                    Object.assign(this.card, next);
                    this.check();
                } catch (e) {
                    this.fail(e);
                }
            },
        });
    }
}

/**
 * Draws a card into `host` and keeps it up to date. `line()` gives the card's
 * line in its note now; `onResize` is called after each drawing.
 * Returns {destroy, card}.
 */
export function mountCard(host, opts) {
    const c = new Card(host, opts);
    c.start();
    return c;
}

/**
 * The rendered note's cards: every `.action-card-host` under `root` (markdown.js
 * leaves one per card, with its line) gets its card. Returns the cleanup.
 */
export function mountActionCards(root, { library, ctx, cards }) {
    const mounted = [];
    for (const host of root.querySelectorAll('.action-card-host')) {
        const line = Number(host.dataset.actionLine);
        const card = cards.find((c) => c.start === line);
        if (!card) continue;
        host.addEventListener('dblclick', (e) => e.stopPropagation());
        mounted.push(mountCard(host, { library, ctx, card, line: () => line }));
    }
    return () => mounted.forEach((c) => c.destroy());
}
