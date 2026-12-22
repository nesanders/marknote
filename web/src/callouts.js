// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Callouts ("> [!NOTE]") and toggles ("> [!toggle]- Title"): quotes whose first
// line says what they are (docs/callouts.md). The desktop reads them the same
// way (src/calloutblock.cpp; cases in src/autotests/data/callouts.json).

/** The callout types in menu order: [kind, the word in the file, name]. */
export const TYPES = [
    ['note', 'NOTE', 'Note'],
    ['tip', 'TIP', 'Tip'],
    ['important', 'IMPORTANT', 'Important'],
    ['warning', 'WARNING', 'Warning'],
    ['caution', 'CAUTION', 'Caution'],
];
const ALSO = {
    tip: ['hint', 'success', 'check', 'done'],
    important: ['question', 'help', 'faq'],
    warning: ['attention'],
    caution: ['danger', 'error', 'bug', 'failure', 'fail', 'missing'],
};
const KINDS = new Map([['toggle', 'toggle'], ...TYPES.map(([kind]) => [kind, kind]), ...Object.entries(ALSO).flatMap(([kind, words]) => words.map((w) => [w, kind]))]);

/** 24×24 line icons, one per type (the desktop has the same: src/qml/Callout.js). */
export const ICONS = {
    note: 'M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18zM12 11v5M12 8h.01',
    tip: 'M9 18h6M10 21h4M8.5 15c-1.5-1.2-2.5-3-2.5-5a6 6 0 0 1 12 0c0 2-1 3.8-2.5 5z',
    important: 'M4 4h16v12h-8l-4 4v-4H4zM12 7v4M12 13.5h.01',
    warning: 'M12 4 2.8 20h18.4zM12 10v4.5M12 17.2h.01',
    caution: 'M8 3h8l5 5v8l-5 5H8l-5-5V8zM12 8v5M12 16h.01',
};

const MARKER = /^\[!([A-Za-z][\w|-]*)\]([+-]?)(?:([ \t]+)(.*?))?[ \t]*$/;

/** "Note" for "note": what a callout is called, and its title when it can be folded and has none. */
export const nameOf = (kind) => TYPES.find(([k]) => k === kind)?.[2] ?? 'Toggle';

/**
 * Reads the text of a quote's first line (without the quote mark):
 * {word, kind, fold: '' | '-' | '+', title, titleAt (where the title is in it), titled, foldable, folded (at first)}, or null.
 */
export function parseMarker(text) {
    const m = MARKER.exec(text);
    if (!m) return null;
    const [, word, fold, space = '', title = ''] = m;
    const kind = KINDS.get(word.toLowerCase().split('|')[0]) ?? 'note';
    const foldable = kind === 'toggle' || fold !== '';
    return { word, kind, fold, title, titleAt: word.length + 3 + fold.length + space.length, titled: foldable || title !== '', foldable, folded: fold === '-' };
}

/** A line's quote marks: {depth, at: where the text after them begins}. */
function quoteMarks(line) {
    let depth = 0;
    let at = 0;
    for (let m; (m = /^[ \t]*>[ \t]?/.exec(line.slice(at))); at += m[0].length) depth += 1;
    return { depth, at: at + (depth ? /^[ \t]*/.exec(line.slice(at))[0].length : 0) };
}

const FENCE = /^(`{3,}|~{3,})(.*)$/;

/**
 * The callouts and toggles in some Markdown, by line, without a parser (code is
 * left out): [{line, end (after its last line), depth (of quotes), at (where the
 * marker is in the line), ...parseMarker}], outer ones first.
 */
export function findCallouts(body) {
    if (!body.includes('[!')) return [];
    const lines = body.split('\n');
    const out = [];
    let fence = null;
    let before = 0; // the depth of the line before
    const marks = lines.map(quoteMarks);
    lines.forEach((line, n) => {
        const { depth, at } = marks[n];
        const text = depth ? line.slice(at) : line.trimStart();
        if (fence && depth < fence.depth) fence = null; // (the quote it is in has ended)
        const f = FENCE.exec(text);
        if (fence) {
            if (f && f[1][0] === fence.ch && f[1].length >= fence.len && !f[2].trim()) fence = null;
        } else if (f && !(f[1][0] === '`' && f[2].includes('`'))) {
            fence = { ch: f[1][0], len: f[1].length, depth };
        } else if (depth > before) {
            const marker = parseMarker(text);
            if (marker) {
                let end = n + 1;
                while (end < lines.length && marks[end].depth >= depth) end += 1;
                out.push({ line: n, end, depth, at, ...marker });
            }
        }
        before = depth;
    });
    return out;
}

/** The letters of a title, without its Markdown's signs: what it is remembered by. */
const plain = (title) => title.replace(/[^\p{L}\p{N}]+/gu, ' ').trim().toLowerCase();

/**
 * What each callout that can be folded is remembered by: its type, its title
 * and its number among those with the same ones, as a short number (the browser's
 * storage is no place for the text of a note).
 */
export function foldKeys(callouts) {
    const seen = new Map();
    return callouts.map((c) => {
        if (!c.foldable) return null;
        const name = `${c.kind}:${plain(c.title)}`;
        const n = (seen.get(name) ?? 0) + 1;
        seen.set(name, n);
        return hash(`${name}:${n}`);
    });
}

/** FNV-1a over UTF-16 code units, as 8 hex digits (the desktop has the same). */
export function hash(text) {
    let h = 0x811c9dc5;
    for (let i = 0; i < text.length; ++i) {
        h ^= text.charCodeAt(i);
        h = Math.imul(h, 0x01000193) >>> 0;
    }
    return h.toString(16).padStart(8, '0');
}

// ---- What is folded on this device --------------------------------------------

const STORE = 'marknote.folds';
const NOTES = 300; // remembered, the ones used last

function readStore() {
    try {
        const all = JSON.parse(localStorage.getItem(STORE) ?? '{}');
        return all && typeof all === 'object' && !Array.isArray(all) ? all : {};
    } catch {
        return {};
    }
}

const memory = new Map(); // note → {key: folded}, for the ones not to be stored

/** What was folded or opened in a note: {key: true (folded) | false}. */
export function foldsOf(noteId, secret = false) {
    return (secret ? memory.get(noteId) : readStore()[noteId]) ?? {};
}

/** Remembers what is folded in a note; `secret`: not on the disk (encrypted notes). */
export function rememberFolds(noteId, folds, secret = false) {
    if (secret) {
        memory.set(noteId, folds);
        return;
    }
    const all = readStore();
    if (JSON.stringify(all[noteId] ?? {}) === JSON.stringify(folds)) return;
    delete all[noteId]; // (the last one is the one used last)
    if (Object.keys(folds).length) all[noteId] = folds;
    const ids = Object.keys(all);
    for (const id of ids.slice(0, Math.max(0, ids.length - NOTES))) delete all[id];
    try {
        localStorage.setItem(STORE, JSON.stringify(all));
    } catch {
        // full or blocked: it is as the file says next time
    }
}

/** Only what differs from how the file starts them: [[callout, key, folded], …] → {key: folded}. */
export function foldsToRemember(states) {
    return Object.fromEntries(states.filter(([c, key, folded]) => key && folded !== c.folded).map(([, key, folded]) => [key, folded]));
}
