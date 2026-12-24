// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Quick open (Ctrl+P): the notes a few letters stand for, the likeliest first.
// The desktop does the same (src/quickopen.cpp; cases in
// src/autotests/data/quickopen.json).

const plain = (text) => text.normalize('NFD').replace(/\p{M}/gu, '').toLowerCase().trim().replace(/\s+/g, ' ');
const isLetter = (ch) => ch !== undefined && /[\p{L}\p{N}]/u.test(ch);

/** How well a text has `q` in it: it is it (6), begins with it (5), a word of it does (4), it is in it somewhere (3), or not (0). */
function rank(text, q) {
    let at = text.indexOf(q);
    if (at < 0) return 0;
    if (at === 0) return text.length === q.length ? 6 : 5;
    for (; at >= 0; at = text.indexOf(q, at + 1)) if (!isLetter(text[at - 1])) return 4;
    return 3;
}

/** Whether the letters of `q` are in a text in this order (2: each at the start of a word), or not (0). */
function letters(text, q) {
    const inOrder = (starts) => {
        let i = 0;
        for (let k = 0; k < text.length && i < q.length; ++k) if (text[k] === q[i] && (!starts || !isLetter(text[k - 1]))) ++i;
        return i === q.length;
    };
    return inOrder(true) ? 2 : inOrder(false) ? 1 : 0;
}

/** How well a note fits what was typed; 0: not at all. */
export function score(query, title, folder = '') {
    const q = plain(query);
    if (!q) return 1;
    const name = plain(title);
    const where = plain(folder);
    const whole = rank(name, q);
    if (whole) return whole * 10;
    // Several words, in any order, in its name or its folder.
    const each = q.split(' ').map((w) => rank(name, w) || (where.includes(w) ? 2 : 0));
    if (each.every(Boolean)) return 10 + Math.min(...each);
    return q.length > 1 ? letters(name, q.replaceAll(' ', '')) * 3 : 0;
}

/**
 * The notes ({title, folder, key, elsewhere: in another notebook than the open one}) for what was typed, the best first. `recent` has the
 * keys of the notes opened last, the latest first (its first is the open one: it is last
 * before anything is typed, so that Enter goes back to the one before).
 */
export function find(notes, query, recent = []) {
    const at = new Map(recent.map((key, i) => [key, i]));
    if (!plain(query) && recent.length) at.set(recent[0], Infinity);
    const age = (n) => at.get(n.key) ?? recent.length;
    return notes.map((n) => ({ n, s: score(query, n.title, n.folder) })).filter((x) => x.s > 0)
        .sort((a, b) => b.s - a.s || age(a.n) - age(b.n) || Boolean(a.n.elsewhere) - Boolean(b.n.elsewhere) || a.n.title.localeCompare(b.n.title) || (a.n.folder < b.n.folder ? -1 : a.n.folder > b.n.folder ? 1 : 0))
        .map((x) => x.n);
}
