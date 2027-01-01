// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Bold, italic, struck through and code, on and off (the desktop has the same:
// src/styles.cpp; cases in src/autotests/data/styles.json). The marks go around what
// is selected line by line, as Markdown has none over several blocks. Text that has
// them already loses them, also a part of it: the rest keeps its own.

import { inlineNodes, parts, places } from './colors.js';

export const MARKS = { bold: '**', italic: '*', strike: '~~', code: '`' };
const PUNCT = /[\p{P}\p{S}]/u;
const WORD = /[\p{L}\p{N}]/u;

const trimmed = (text, [a, b]) => {
    while (a < b && /\s/.test(text[a])) ++a;
    while (b > a && /\s/.test(text[b - 1])) --b;
    return [a, b];
};

/** [from, to) in parts that Markdown can have marks around: none has half of a link or of other marks in it. `own`: the style's, which go. */
function pieces(text, nodes, own, from, to) {
    let list = [[from, to]];
    for (const n of nodes) {
        list = list.flatMap(([a, b]) => {
            if (b <= n.from || a >= n.to || (a <= n.from && b >= n.to)) return [[a, b]];
            // (Around the marks of a text that is in it from one end to the other, but in those of a suggestion or comment.)
            if (n.kind === 'whole' || n.kind === 'code' || (n.kind !== 'review' && a <= n.a && b >= n.b)) return [[Math.min(a, n.from), Math.max(b, n.to)]];
            if (a >= n.a && b <= n.b) return [[a, b]];
            return [[a, Math.min(b, n.from)], [Math.max(a, n.a), Math.min(b, n.b)], [Math.max(a, n.to), b]];
        });
    }
    return list.filter(([a, b]) => a < b).map(([x, y]) => {
        let [a, b] = trimmed(text, [x, y]);
        // (Marks between a letter and a sign are none for Markdown.)
        const plain = (at) => PUNCT.test(text[at]) && ![...nodes, ...own].some((n) => n.from <= at && at < n.to && (at < n.a || at >= n.b || n.kind === 'whole'));
        while (a < b && a > 0 && WORD.test(text[a - 1]) && plain(a)) ++a;
        while (b > a && b < text.length && WORD.test(text[b]) && plain(b - 1)) --b;
        return trimmed(text, [a, b]);
    }).filter(([a, b]) => a < b);
}

/** The word at a position ("don't" is one), or null. */
function wordAt(text, pos) {
    const letter = (ch) => ch !== undefined && /[\p{L}\p{N}\p{M}'’]/u.test(ch);
    let [a, b] = [pos, pos];
    while (letter(text[a - 1])) --a;
    while (letter(text[b])) ++b;
    return a < b ? [a, b] : null;
}

/** What is chosen, line by line: [{a, b, own, others}], with the marks of the style and the others that are in its paragraph. */
function chosenIn(text, ranges, style) {
    const all = places(text);
    const nodesOf = new Map();
    return ranges.flatMap(([from, to]) => all.filter((p) => p.from < to && p.to > from).flatMap((p) => {
        if (!nodesOf.has(p.start)) nodesOf.set(p.start, inlineNodes(text, p.start, p.end));
        const nodes = nodesOf.get(p.start);
        const own = nodes.filter((n) => n.kind === style);
        const others = nodes.filter((n) => n.kind !== style);
        let [a, b] = [Math.max(p.from, from), Math.min(p.to, to)];
        // (Marks at the ends of what is selected are not text.)
        for (let again = true; again;) {
            again = false;
            for (const n of own) {
                if (a >= n.from && a < n.a) [a, again] = [n.a, true];
                if (b > n.b && b <= n.to) [b, again] = [n.b, true];
            }
        }
        return a >= b ? [] : parts(text, a, b).map((x) => trimmed(text, x)).filter(([x, y]) => x < y).map(([x, y]) => ({ a: x, b: y, own, others }));
    }));
}

/** Whether all the text that is chosen is in marks of the style: its letters, or its signs where there are none. */
function allHave(text, spots) {
    const count = { letters: [0, 0], signs: [0, 0] }; // [all, in marks]
    for (const { a, b, own, others } of spots) {
        const nodes = [...own, ...others].filter((n) => n.from < b && n.to > a);
        for (let p = a; p < b; ++p) {
            if (/\s/.test(text[p]) || nodes.some((n) => (n.from <= p && p < n.a) || (n.b <= p && p < n.to))) continue;
            const one = count[WORD.test(text[p]) ? 'letters' : 'signs'];
            one[0] += 1;
            if (own.some((n) => n.a <= p && p < n.b)) one[1] += 1;
        }
    }
    const [all, styled] = count.letters[0] ? count.letters : count.signs;
    return all > 0 && styled === all;
}
/** The marks of a style that a caret is in or beside. */
const around = (text, pos, style) => places(text).filter((p) => p.from <= pos && pos <= p.to)
    .flatMap((p) => inlineNodes(text, p.start, p.end)).filter((n) => n.kind === style && n.from <= pos && pos <= n.to).at(-1) ?? null;

/** Whether all that is selected, or the text at the caret, has a style. */
export function hasStyle(text, from, to, style) {
    if (from === to) return Boolean(around(text, from, style));
    return allHave(text, chosenIn(text, [[from, to]], style));
}

/**
 * Puts a style ("bold", "italic", "strike", "code") on the text from `from` to `to`, or takes it
 * off where all of it has it: {changes: [{from, to, insert}], from, to}, where the same text is
 * then; null where no text is (code, a divider …). For a caret: the word it is at, or `fill`, to
 * be typed over; at the end of a text with the style, it only goes behind the marks.
 */
export function toggleStyle(text, from, to, style, fill = '') {
    const mark = MARKS[style];
    const caret = from === to;
    let chosen = [[from, to]];
    if (caret) {
        // (Where a letter typed here would be text.)
        const spot = places(`${text.slice(0, from)}x${text.slice(from)}`).find((p) => p.from <= from && from < p.to);
        if (!spot || (spot.to - spot.from > 1 && !places(text).some((p) => p.from < spot.to && p.to >= spot.from))) return null;
        const n = around(text, from, style);
        if (n && from === n.b && from > n.a) return { changes: [], from: n.to, to: n.to };
        const word = n ? [n.a, n.b] : wordAt(text, from);
        if (!word) return { changes: [{ from, to: from, insert: mark + fill + mark }], from: from + mark.length, to: from + mark.length + fill.length };
        chosen = [word];
    }
    const spots = chosenIn(text, chosen, style);
    if (!spots.length) return null;
    const changes = [];
    const gone = new Set();
    const drop = (n) => {
        if (gone.has(n.from)) return;
        gone.add(n.from);
        changes.push({ from: n.from, to: n.a, insert: '' }, { from: n.b, to: n.to, insert: '' });
    };
    let [start, stop] = [Math.min(...spots.map((s) => s.a)), Math.max(...spots.map((s) => s.b))];
    const made = [];
    const put = (a, b, m) => {
        changes.push({ from: a, to: a, insert: m, open: true }, { from: b, to: b, insert: m });
        made.push(a, b);
    };
    const off = allHave(text, spots);
    for (const { a, b, own, others } of spots) {
        if (off) {
            for (const n of own.filter((x) => x.a < b && x.b > a)) {
                if (gone.has(n.from)) continue;
                drop(n);
                if (style === 'code') continue; // (all of it)
                // The rest of it keeps the style.
                let at = n.a;
                for (const s of [...spots.filter((x) => x.a < n.b && x.b > n.a), { a: n.b, b: n.b }]) {
                    for (const [x, y] of pieces(text, others, own, at, Math.max(at, s.a))) put(x, y, mark);
                    at = s.b;
                }
            }
            continue;
        }
        // One that is there in part is made longer.
        const near = own.filter((n) => n.from <= b && n.to >= a);
        if (near.length && near.every((n) => gone.has(n.from))) continue;
        near.forEach(drop);
        const [x, y] = [Math.min(a, ...near.map((n) => n.from)), Math.max(b, ...near.map((n) => n.to))];
        if (style !== 'code') for (const [p, q] of pieces(text, others, own, x, y)) put(p, q, mark);
        else put(x, y, '`'.repeat(1 + Math.max(0, ...(text.slice(x, y).match(/`+/g) ?? []).map((t) => t.length))));
    }
    // (At one place: what closes, what opens, what goes.)
    const rank = (c) => (c.insert ? (c.open ? 1 : 0) : 2);
    changes.sort((p, q) => p.from - q.from || rank(p) - rank(q));
    /** Where a position is then; before or after what is put in there. */
    const map = (pos, after) => {
        let out = pos;
        for (const c of changes) {
            if (c.from > pos || (c.from === pos && c.to === pos && !after)) break;
            out += c.insert.length - Math.max(0, Math.min(c.to, pos) - c.from);
        }
        return out;
    };
    let done = 0;
    const clean = changes.map(({ from: f, to: t, insert }) => {
        const c = { from: Math.max(f, done), to: Math.max(t, done), insert };
        done = c.to;
        return c;
    });
    if (caret) {
        const at = !off && from === chosen[0][1] ? map(from, true) : map(from, from === chosen[0][0]);
        return { changes: clean, from: at, to: at };
    }
    if (!off && made.length) [start, stop] = [Math.max(start, Math.min(...made)), Math.min(stop, Math.max(...made))];
    return { changes: clean, from: map(start, true), to: map(stop, false) };
}
