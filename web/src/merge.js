// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Merging two edits of a note made from the same version (docs/sync.md), and
// the line diff the version history shows.

import { myers } from './gdocs/diff.js';
import * as Review from './review.js';
import { isListAppend } from './actions.js';

/** The lines of a text, each with its line break. */
export function splitLines(text) {
    return (text ?? '').match(/[^\n]*\n|[^\n]+$/g) ?? [];
}

/** Hunks turning line array a into b: {from, to, lines} in a's line indices. */
function lineHunks(a, b) {
    return myers(a, b).map((h) => ({ from: h.from, to: h.to, lines: b.slice(h.bFrom, h.bTo) }));
}

/** A line that is a thing of its own: a list item (or a line of its notes), a row of a table. */
const isRow = (line) => /^\s*(?:[-*+]|\d{1,9}[.)])(?:\s|$)|^\s+\S|^\s*\|.*\|\s*$/.test(line);
const isNotes = (line) => /^\s+\S/.test(line ?? '') && !/^\s*(?:[-*+]|\d{1,9}[.)])\s/.test(line);

/**
 * A group of hunks next to each other, put together: possible when they are
 * about different items of a list or rows of a table (docs/sync.md): an item
 * edited here and another added, edited or removed right beside it there. Null
 * when both sides changed the same line, or lines of a running text.
 */
function rowByRow(base, B, group, lo, hi) {
    const out = [];
    let at = lo;
    let last = null;
    for (const h of group) {
        if (!B.slice(h.from, h.to).every(isRow) || !h.lines.every(isRow)) return null;
        if (h.from < at) return null; // the same line
        const adds = h.from === h.to;
        if (adds && isNotes(B[h.from])) return null; // between an item and its notes
        if (last && last.side !== h.side && adds && last.from === h.from && last.to === h.to) {
            // Both added something at the same place: only in a to-do list (docs/todo.md), ours first.
            if (![last, h].every((g) => isListAppend(base, h.from, g.lines))) return null;
        }
        out.push(...B.slice(at, h.from), ...h.lines);
        at = h.to;
        last = h;
    }
    out.push(...B.slice(at, hi));
    return out.map((l, i) => (i < out.length - 1 && !l.endsWith('\n') ? l + '\n' : l));
}

/**
 * Line-based three-way merge. Returns the merged text, or null when both
 * sides changed the same lines differently (or lines next to each other,
 * except for items of a list and rows of a table: rowByRow).
 */
export function merge3(base, ours, theirs) {
    if (ours === theirs || theirs === base) return ours;
    if (ours === base) return theirs;
    const B = splitLines(base);
    const all = [
        ...lineHunks(B, splitLines(ours)).map((h) => ({ ...h, side: 0 })),
        ...lineHunks(B, splitLines(theirs)).map((h) => ({ ...h, side: 1 })),
    ].sort((x, y) => x.from - y.from || x.to - y.to || x.side - y.side);
    const out = [];
    let at = 0;
    const region = (group, side, lo, hi) => {
        const r = [];
        let p = lo;
        for (const h of group.filter((g) => g.side === side)) {
            r.push(...B.slice(p, h.from), ...h.lines);
            p = h.to;
        }
        return r.concat(B.slice(p, hi));
    };
    for (let i = 0; i < all.length;) {
        const group = [all[i]];
        let lo = all[i].from;
        let hi = all[i].to;
        // Hunks that overlap or touch go together (as in git: adjacent edits conflict).
        for (++i; i < all.length && all[i].from <= hi; ++i) {
            group.push(all[i]);
            hi = Math.max(hi, all[i].to);
        }
        out.push(...B.slice(at, lo));
        const sides = new Set(group.map((g) => g.side));
        if (sides.size === 1) {
            out.push(...region(group, group[0].side, lo, hi));
        } else {
            const o = region(group, 0, lo, hi);
            const t = region(group, 1, lo, hi);
            if (o.join('') === t.join('')) {
                out.push(...o);
            } else {
                const rows = rowByRow(base, B, group, lo, hi);
                if (!rows) return null;
                out.push(...rows);
            }
        }
        at = hi;
    }
    out.push(...B.slice(at));
    return out.join('');
}

const isObj = (v) => v !== null && typeof v === 'object' && !Array.isArray(v);
const eq = (a, b) => JSON.stringify(a) === JSON.stringify(b);

function mergeArray(b, o, t) {
    const key = (x) => JSON.stringify(x);
    const inB = new Set((Array.isArray(b) ? b : []).map(key));
    const inO = new Set(o.map(key));
    const inT = new Set(t.map(key));
    // Ours (minus what theirs removed), then what theirs added.
    return [...o.filter((x) => inT.has(key(x)) || !inB.has(key(x))), ...t.filter((x) => !inO.has(key(x)) && !inB.has(key(x)))];
}

function mergeValue(b, o, t, preferTheirs) {
    if (eq(o, t) || eq(t, b)) return o;
    if (eq(o, b)) return t;
    if (Array.isArray(o) && Array.isArray(t)) return mergeArray(b, o, t);
    if (isObj(o) && isObj(t)) {
        const base = isObj(b) ? b : {};
        const out = {};
        for (const k of new Set([...Object.keys(o), ...Object.keys(t)])) {
            if (!(k in t)) {
                if (!(k in base && eq(base[k], o[k]))) out[k] = o[k]; // theirs removed it, unless we changed it
            } else if (!(k in o)) {
                if (!(k in base && eq(base[k], t[k]))) out[k] = t[k];
            } else {
                out[k] = mergeValue(base[k], o[k], t[k], preferTheirs);
            }
        }
        return out;
    }
    return preferTheirs ? t : o;
}

/**
 * Three-way merge of review data (docs/review.md): changes from both sides
 * are kept (threads, posts, suggestions, the Google Docs outbox); where both
 * changed the same value, the side that synced with its Google Doc last wins.
 */
export function mergeReviewData(base, ours, theirs) {
    const synced = (d) => String(d?.google?.synced ?? '');
    return mergeValue(base ?? {}, ours ?? {}, theirs ?? {}, synced(theirs) > synced(ours));
}

/**
 * Merges two versions of a note made from `base`: the merged text, or null
 * when they overlap. The review data line is merged by its content.
 */
export function mergeNote(base, ours, theirs) {
    const plain = merge3(base, ours, theirs);
    if (plain !== null) return plain;
    const [b, o, t] = [base, ours, theirs].map((x) => Review.split(x));
    if (eq(o.data, t.data) && eq(b.data, o.data)) return null; // the data line is not what clashes
    const body = merge3(b.body, o.body, t.body);
    if (body === null) return null;
    return Review.join(body, mergeReviewData(b.data, o.data, t.data));
}

/**
 * A line diff of a → b for showing: [{type: 'same'|'add'|'del', text}], with
 * runs of unchanged lines longer than 2 × context folded into {type: 'skip', count}.
 */
export function lineDiff(a, b, context = 3) {
    const A = splitLines(a);
    const Bl = splitLines(b);
    const rows = [];
    let at = 0;
    for (const h of lineHunks(A, Bl)) {
        for (const l of A.slice(at, h.from)) rows.push({ type: 'same', text: l });
        for (const l of A.slice(h.from, h.to)) rows.push({ type: 'del', text: l });
        for (const l of h.lines) rows.push({ type: 'add', text: l });
        at = h.to;
    }
    for (const l of A.slice(at)) rows.push({ type: 'same', text: l });
    if (context === Infinity) return rows;
    const out = [];
    for (let i = 0; i < rows.length;) {
        if (rows[i].type !== 'same') {
            out.push(rows[i++]);
            continue;
        }
        let j = i;
        while (j < rows.length && rows[j].type === 'same') ++j;
        const head = i === 0 ? 0 : context;
        const tail = j === rows.length ? 0 : context;
        if (j - i > head + tail + 1) {
            out.push(...rows.slice(i, i + head), { type: 'skip', count: j - i - head - tail }, ...rows.slice(j - tail, j));
        } else {
            out.push(...rows.slice(i, j));
        }
        i = j;
    }
    return out;
}
