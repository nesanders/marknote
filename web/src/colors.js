// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Coloured and highlighted text (docs/colors.md): <span style="color:red">…</span>
// and <span style="background-color:yellow">…</span>, with the colours of a small
// palette only. A span is on one line, as the review markers are. The desktop does
// the same (src/colors.cpp; cases in src/autotests/data/colors.json).

import { lines as noteLines } from './review.js';

/**
 * [name, its text colour and its highlight as written in the note, others that are
 * shown as it]. What is written can be read in light and in dark in other apps too.
 */
export const COLORS = [
    ['gray', 'gray', 'lightgray', 'grey darkgray darkgrey lightgrey silver dimgray dimgrey slategray slategrey'],
    ['brown', 'sienna', 'tan', 'brown peru saddlebrown chocolate wheat'],
    ['orange', 'darkorange', 'orange', 'coral peachpuff'],
    ['yellow', 'goldenrod', 'yellow', 'gold khaki darkgoldenrod lightyellow'],
    ['green', 'seagreen', 'lightgreen', 'green darkgreen forestgreen mediumseagreen limegreen lime palegreen'],
    ['blue', 'royalblue', 'lightblue', 'blue navy darkblue mediumblue steelblue dodgerblue cornflowerblue skyblue lightskyblue deepskyblue'],
    ['purple', 'mediumpurple', 'plum', 'purple violet indigo orchid mediumorchid darkviolet rebeccapurple lavender'],
    ['pink', 'deeppink', 'pink', 'hotpink lightpink magenta fuchsia'],
    ['red', 'red', 'salmon', 'crimson darkred firebrick tomato lightcoral'],
];

const NAME = new Map(COLORS.flatMap(([name, text, back, also]) => [text, back, ...also.split(' ')].map((css) => [css, name])));

/** The colour of the palette a CSS colour is shown as, or null. */
export const nameOf = (css) => NAME.get(css.toLowerCase()) ?? null;
/** What is written in the note for a colour of the palette, as text or as highlight. */
export const cssOf = (name, highlight = false) => COLORS.find((c) => c[0] === name)?.[highlight ? 2 : 1] ?? '';

const OPEN = /^<span[ \t]+style=(["'])([^"'<>]*)\1[ \t]*>/i;
const ANY_OPEN = /^<span(?:[ \t][^<>]*)?>/i;
const CLOSE = /^<\/span[ \t]*>/i;

/** The opening tag of a span with colours of the palette at i of s: {length, color, back} (as written; '': none), or null. */
export function tagAt(s, i) {
    const m = s[i] === '<' && OPEN.exec(s.slice(i, i + 200));
    if (!m) return null;
    const found = { length: m[0].length, color: '', back: '' };
    for (const part of m[2].split(';')) {
        if (!part.trim()) continue;
        const [, key, value] = /^[ \t]*(color|background-color|background)[ \t]*:[ \t]*([a-z]+)[ \t]*$/i.exec(part) ?? [];
        if (!key || !nameOf(value)) return null;
        found[key.toLowerCase() === 'color' ? 'color' : 'back'] = value.toLowerCase();
    }
    return found.color || found.back ? found : null;
}

const openTag = ({ color, back }) => `<span style="${[color && `color:${color}`, back && `background-color:${back}`].filter(Boolean).join(';')}">`;

/** End of the inline code starting at i (a run of backticks), or -1: not closed before end. */
function codeEnd(s, i, end) {
    let n = 0;
    while (i + n < end && s[i + n] === '`') ++n;
    for (let j = i + n; (j = s.indexOf('`'.repeat(n), j)) >= 0 && j < end;) {
        let m = 0;
        while (s[j + m] === '`') ++m;
        if (m === n) return j + n;
        j += m;
    }
    return -1;
}

/** The coloured spans of a line (offsets in it): [{start, from, to, end, color, back}], as they begin. */
function spansIn(s) {
    const out = [];
    const open = [];
    for (let i = 0; i < s.length;) {
        if (s[i] === '\\') i += 2;
        else if (s[i] === '`') {
            const e = codeEnd(s, i, s.length);
            if (e >= 0) i = e;
            else while (s[i] === '`') ++i;
        } else if (s[i] === '<') {
            const rest = s.slice(i, i + 200);
            const ours = tagAt(s, i);
            const length = ours?.length ?? ANY_OPEN.exec(rest)?.[0].length;
            const close = length ? 0 : (CLOSE.exec(rest)?.[0].length ?? 0);
            if (length) open.push(ours && { start: i, from: i + length, color: ours.color, back: ours.back });
            else if (close) {
                const span = open.pop();
                if (span) out.push({ ...span, to: i, end: i + close });
            }
            i += length || close || 1;
        } else ++i;
    }
    return out.sort((a, b) => a.start - b.start);
}

const HAS = /<span/i;
const SPAN = /^<\/?span/i;

/** All coloured spans of a text, as they begin: [{type: 'color', start, from, to, end, color, back}] (start and end with the tags). */
export function colorMarks(text) {
    if (!HAS.test(text)) return [];
    const out = [];
    for (const l of noteLines(text)) {
        if (l.code || !HAS.test(l.text)) continue;
        for (const m of spansIn(l.text)) out.push({ type: 'color', start: m.start + l.start, from: m.from + l.start, to: m.to + l.start, end: m.end + l.start, color: m.color, back: m.back });
    }
    return out;
}

/** The text without the tags of its colours. */
export function withoutColors(text) {
    let out = text;
    for (const [a, b] of colorMarks(text).flatMap((m) => [[m.start, m.from], [m.to, m.end]]).sort((x, y) => y[0] - x[0])) out = out.slice(0, a) + out.slice(b);
    return out;
}

/** The text without the coloured spans that have nothing in them (anymore). */
export function withoutEmpty(text) {
    for (;;) {
        const empty = colorMarks(text).filter((m) => m.from === m.to);
        if (!empty.length) return text;
        for (const m of empty.reverse()) text = text.slice(0, m.start) + text.slice(m.end);
    }
}

/**
 * [from, to) in parts that have no half of a coloured span in them, nor blanks at their
 * ends: for marks that go around a text ("**").
 */
export function parts(text, from, to) {
    const cuts = colorMarks(text).filter((m) => from > m.start || to < m.end)
        .flatMap((m) => [[m.start, m.from], [m.to, m.end]]).filter(([a, b]) => a < to && b > from).sort((x, y) => x[0] - y[0]);
    const out = [];
    let at = from;
    for (const [a, b] of [...cuts, [to, to]]) {
        const part = text.slice(at, a);
        if (part.trim()) out.push([at + part.length - part.trimStart().length, at + part.trimEnd().length]);
        at = Math.max(at, b);
    }
    return cuts.length ? out : [[from, to]];
}

// ---------------------------------------------------------------------------
// Colouring a part of a text

/** What a line begins with: quote, list, checkbox, heading, callout. */
const LEAD = /^(?:[ \t]*(?:>|(?:[-*+]|\d{1,9}[.)])(?=[ \t]|$)(?:[ \t]+\[[ xX]\](?=[ \t]|$))?|#{1,6}(?=[ \t]|$)|\[![A-Za-z]+\][+-]?))*[ \t]*/;
/** What a to-do ends with: its dates and id (docs/todo.md). */
const DATES = /(?:[ \t]+(?:(?:📅|✅)[ \t]*\d{4}-\d{2}-\d{2}|\^[A-Za-z0-9-]+))+$/u;
const RULE = /^[ \t]*([-*_=])[ \t]*(?:\1[ \t]*)*$/;
const DELIMITERS = /^[ \t]*\|?[ \t]*:?-+:?[ \t]*(?:\|[ \t]*:?-+:?[ \t]*)*\|?[ \t]*$/;

/**
 * Where text is that can be coloured: [[from, to, marks]], a line or a cell of a table
 * each. `marks`: those of "*_~" that are in the lines around it, in the same paragraph.
 */
function segments(text) {
    const out = [];
    const ls = noteLines(text);
    let comment = false; // in "<!--" … "-->"
    let math = false; // in "$$" … "$$"
    let rows = ''; // 'table', 'database' (not coloured: its cells are plain text) or ''
    for (let n = 0; n < ls.length; ++n) {
        const l = ls[n];
        if (l.code) {
            rows = '';
            continue;
        }
        const lead = LEAD.exec(l.text)[0].length;
        const t = l.text.slice(lead).trimEnd();
        if (comment || t.startsWith('<!--')) {
            comment = !t.includes('-->', comment ? 0 : 4);
            rows = /^<!--[ \t]*marknote-db[ \t]/.test(t) ? 'database' : '';
            continue;
        }
        const closed = t.endsWith('$$');
        if (math || (t.startsWith('$$') && ((closed && t.length > 3) || ls.some((x, k) => k > n && x.text.trimEnd().endsWith('$$'))))) {
            math = !(closed && (math || t.length > 3));
            continue;
        }
        if (!t.includes('|')) rows = '';
        else if (!rows && (t[0] === '|' || (ls[n + 1] && ls[n + 1].text.includes('|') && DELIMITERS.test(ls[n + 1].text.slice(Math.min(lead, LEAD.exec(ls[n + 1].text)[0].length)))))) rows = 'table';
        if (!t || RULE.test(t) || rows === 'database' || /^<\/?(?:details|summary)\b/i.test(t) || /^\[📎/u.test(t)) continue;
        const from = l.start + lead;
        if (rows) {
            if (DELIMITERS.test(t)) continue;
            for (let a = 0, i = 0; i <= t.length; ++i) {
                if (t[i] === '\\') ++i;
                else if (i === t.length || t[i] === '|') {
                    const cell = t.slice(a, i);
                    if (cell.trim()) out.push([from + a + cell.length - cell.trimStart().length, from + a + cell.trimEnd().length]);
                    a = i + 1;
                }
            }
            continue;
        }
        const closing = /#[ \t]*$/.test(l.text.slice(0, lead)) ? /[ \t]+#+$/.exec(t) : DATES.exec(t);
        const to = closing ? closing.index : t.length;
        if (to <= 0) continue;
        // The rest of the paragraph, where bold may go on.
        let around = '';
        for (let k = n - 1; k >= 0 && ls[k].text.trim(); --k) around += ls[k].text;
        for (let k = n + 1; k < ls.length && ls[k].text.trim(); ++k) around += ls[k].text;
        out.push([from, from + to, [...'*_~'].filter((c) => around.includes(c)).join('')]);
    }
    return out;
}

const isWord = (ch) => ch !== undefined && /[\p{L}\p{N}]/u.test(ch);
/** What is of a word, for the word at the caret. */
const isLetter = (ch) => /^[\p{L}\p{N}\p{M}'’]/u.test(ch);
const PUNCT = /[!-/:-@[-`{-~]/;
const WHOLE = [
    /^\$\$.+?\$\$/, // formulas
    /^\$(?=[^\s$])[^$\n]*?(?<=[^\s\\])\$(?![0-9])/,
    /^\[\^[^\]\s]+\]:?/, // footnotes
    /^<(?:https?|ftp|mailto|file):[^\s<>]+>/i,
    /^(?:https?|ftp|mailto|file):(?:(?!\+\+\}|--\}|==\}|\{(?:\+\+|--|==|#))[^\s<>*~`])+/i,
    /^&(?:[A-Za-z][A-Za-z0-9]*|#[0-9]+|#[xX][0-9A-Fa-f]+);/,
];
/** Of these, nothing can be seen. */
const HIDDEN = [/^<!--.*?-->/, /^<\/?[A-Za-z][^<>\n]*>/];
const REVIEW = { '{++': '++}', '{--': '--}', '{==': '==}' };

/** The "]" for the "[" at open, or -1. */
function bracketEnd(s, open, end) {
    let depth = 0;
    for (let k = open; k < end; ++k) {
        if (s[k] === '\\') ++k;
        else if (s[k] === '[') ++depth;
        else if (s[k] === ']' && --depth === 0) return k;
    }
    return -1;
}

const TARGET = /^\([ \t]*(?:<[^<>\n]*>|[^\s()]*(?:\([^\s()]*\)[^\s()]*)*)(?:[ \t]+(?:"(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)*'))?[ \t]*\)/;

/** The end of the emphasis whose mark of `n` characters is at i: where it closes, or -1. */
function emphasisEnd(s, i, n, begin, end) {
    const c = s[i];
    const from = i + n;
    if (from >= end || /\s/.test(s[from]) || (c === '_' && i > begin && isWord(s[i - 1]))) return -1;
    for (let j = from; j < end;) {
        if (s[j] === '\\') j += 2;
        else if (s[j] === '`') {
            const e = codeEnd(s, j, end);
            if (e >= 0) j = e;
            else while (s[j] === '`') ++j;
        } else if (s[j] === c) {
            let m = 0;
            while (j + m < end && s[j + m] === c) ++m;
            const closes = !/\s/.test(s[j - 1]) && !(c === '_' && isWord(s[j + m]));
            // ("**a *b***": the outer one closes last.)
            if (closes && j > from && (m === n || (c !== '~' && m === 3))) return j + (m === 3 && n < 3 ? m - n : 0);
            j += m;
        } else ++j;
    }
    return -1;
}

/**
 * What is in s from i to end: [{a, b, seen, color, back}] for a character (or a formula,
 * an address …), [{open: [a, b], close: [a, b], items, kind}] for what is around
 * others. The coloured spans are not in it: their colours are with the characters.
 */
function parse(s, i, end, now) {
    const begin = i;
    const items = [];
    /** `bar`: no span goes around it. */
    const leaf = (b, seen = true, bar = false) => {
        items.push({ a: i, b, seen, bar, color: now.color, back: now.back });
        i = b;
    };
    const group = (kind, from, to, b) => {
        items.push({ kind, open: [i, from], close: [to, b], items: parse(s, from, to, now) });
        i = b;
    };
    const spans = HAS.test(s.slice(i, end)) ? spansIn(s.slice(i, end)).map((m) => ({ ...m, start: m.start + begin, from: m.from + begin, to: m.to + begin, end: m.end + begin })) : [];
    while (i < end) {
        const c = s[i];
        const rest = s.slice(i, end);
        const span = c === '<' && spans.find((m) => m.start === i);
        if (span) {
            items.push(...parse(s, span.from, span.to, { ...now, color: span.color || now.color, back: span.back || now.back }));
            i = span.end;
            continue;
        }
        if (c === '\\' && i + 1 < end && PUNCT.test(s[i + 1])) {
            leaf(i + 2);
            continue;
        }
        if (c === '`') {
            const e = codeEnd(s, i, end);
            if (e >= 0) leaf(e);
            else do leaf(i + 1); while (s[i] === '`');
            continue;
        }
        if (REVIEW[rest.slice(0, 3)]) {
            const close = REVIEW[rest.slice(0, 3)];
            const to = s.indexOf(close, i + 3);
            if (to > i + 3 && to + 3 <= end) {
                group('review', i + 3, to, to + 3 + (/^\{#[A-Za-z0-9_-]{1,64}\}/.exec(s.slice(to + 3, end))?.[0].length ?? 0));
                continue;
            }
        }
        if (c === '[' || (c === '!' && s[i + 1] === '[')) {
            const open = c === '!' ? i + 1 : i;
            const close = bracketEnd(s, open, end);
            const target = close < 0 ? null : TARGET.exec(s.slice(close + 1, end));
            if (target) {
                if (c === '!') leaf(close + 1 + target[0].length, false);
                else group('link', i + 1, close, close + 1 + target[0].length);
                continue;
            }
        }
        const whole = /[$[<&hfm]/i.test(c) && !(/[hfm]/i.test(c) && i > begin && isWord(s[i - 1])) && WHOLE.map((re) => re.exec(rest)).find(Boolean);
        if (whole) {
            // (What ends the sentence is not of the address.)
            leaf(i + (/[hfm]/i.test(c) ? whole[0].replace(whole[0].includes('(') ? /[.,;:!?'"]+$/ : /[.,;:!?'")\]]+$/, '') : whole[0]).length);
            continue;
        }
        const hidden = c === '<' && HIDDEN.map((re) => re.exec(rest)).find(Boolean);
        if (hidden) {
            leaf(i + hidden[0].length, false, SPAN.test(hidden[0])); // (half of a span)
            continue;
        }
        if (c === '*' || c === '_' || c === '~') {
            let n = 0;
            while (i + n < end && s[i + n] === c) ++n;
            // ("***a***" is one in the other.)
            const by = c !== '~' && n === 3 ? 2 : n;
            const to = by <= 2 ? emphasisEnd(s, i, by, begin, end) : -1;
            if (to >= 0) group('emphasis', i + by, to, to + by);
            else if (now.marks?.includes(c) && !(/^(?:\s|$)/.test(s.slice(i + n, end)) && (i === begin || /\s/.test(s[i - 1])))) leaf(i + n, false, true); // (of bold text on several lines)
            else for (; n > 0; --n) leaf(i + 1);
            continue;
        }
        leaf(i + String.fromCodePoint(s.codePointAt(i)).length);
    }
    return items;
}

/** Between the lines of one paragraph: a line end, and the marks of the quote it is in. */
const SOFT = /^[ \t\\]*\r?\n[ \t>]*$/;
/**
 * Where text is (code, dividers … are none): [{from, to, start, end}], a line or a cell of a
 * table each; the paragraph it is in goes from start to end.
 */
export function places(text) {
    const out = segments(text).map(([from, to]) => ({ from, to, start: from, end: to }));
    for (let i = 1; i < out.length; ++i) {
        const [last, next] = [out[i - 1], out[i]];
        // (Not from a heading or a callout's title on.)
        const lead = text.slice(text.lastIndexOf('\n', last.from - 1) + 1, last.from);
        if (SOFT.test(text.slice(last.to, next.from)) && !/(?:#|\][+-]?)[ \t]*$/.test(lead)) next.start = last.start;
    }
    for (let i = out.length - 1; i > 0; --i) if (out[i - 1].start === out[i].start) out[i - 1].end = out[i].end;
    return out;
}

/**
 * The marks in a paragraph (from `from` to `to`), outer ones first: [{kind, from, a, b, to}], the text
 * in them goes from a to b. kind: "bold", "italic", "strike", "link", "review", "code", or "whole" for
 * what is one thing (a formula, an address, a tag …).
 */
export function inlineNodes(text, from, to) {
    const out = [];
    const walk = (items) => {
        for (const it of items) {
            if (it.items) {
                const mark = text.slice(...it.open);
                const kind = it.kind !== 'emphasis' ? it.kind : mark[0] === '~' ? 'strike' : mark.length === 2 ? 'bold' : 'italic';
                out.push({ kind, from: it.open[0], a: it.open[1], b: it.close[0], to: it.close[1] });
                walk(it.items);
            } else if (it.b - it.a > 1) {
                const ticks = /^`+(?=.)/.exec(text.slice(it.a, it.b))?.[0].length ?? 0;
                out.push({ kind: ticks ? 'code' : 'whole', from: it.a, a: it.a + ticks, b: it.b - ticks, to: it.b });
            }
        }
    };
    walk(parse(text, from, to, { color: '', back: '', marks: '' }));
    return out;
}

const leavesOf = (items) => items.flatMap((it) => (it.items ? leavesOf(it.items) : [it]));
const keyOf = (l) => `${l.color};${l.back}`;
const NONE = ';';
/** Whether one span can be around all of a group. */
const uniform = (group) => {
    const all = leavesOf(group.items);
    const key = all.find((l) => l.seen);
    return all.every((l) => !l.bar && (!l.seen || keyOf(l) === keyOf(key)));
};

/** The characters of [from, to), or of the word at a caret: of the segments they are in. */
function chosen(text, from, to) {
    const found = segments(text).filter(([a, b]) => (from === to ? a <= from && from <= b : a < to && b > from)).map(([a, b, marks]) => ({ a, b, items: parse(text, a, b, { color: '', back: '', marks }) }));
    for (const f of found) {
        f.leaves = leavesOf(f.items).filter((l) => l.seen);
        if (from !== to) f.chosen = f.leaves.filter((l) => l.a < to && l.b > from);
        else {
            const letter = (l) => l && isLetter(text[l.a] === '\\' ? '' : text.slice(l.a, l.b));
            let first = f.leaves.findIndex((l) => l.b > from);
            if (first < 0) first = f.leaves.length;
            let last = first;
            while (letter(f.leaves[first - 1])) --first;
            while (letter(f.leaves[last])) ++last;
            f.chosen = f.leaves.slice(first, last);
        }
    }
    return found;
}

/** The colours of the text from `from` to `to`, or of the word at the caret: {color, back}, names of the palette ('': none, null: not all the same). */
export function colorsOf(text, from, to) {
    const all = chosen(text, from, to).flatMap((f) => f.chosen);
    const one = (key) => {
        const names = new Set(all.map((l) => (l[key] ? nameOf(l[key]) : '')));
        return names.size > 1 ? null : names.size ? [...names][0] : '';
    };
    return { color: one('color'), back: one('back') };
}

/**
 * Colours the text from `from` to `to`, or the word at the caret. `how`: {color} and/or
 * {back}, a name of the palette, or '' for none. Each line has spans of its own, as many as
 * it takes to be in and around what else is in it as Markdown needs. Returns
 * {text, from, to, changes: [{from, to, insert}]}: from and to are where the same text (or
 * the caret) is then.
 */
export function paint(text, from, to, how) {
    const caret = from === to;
    const changes = [];
    let start = null; // of what was chosen, in the new text
    let stop = null;
    let shift = 0;
    for (const f of chosen(text, from, to)) {
        if (!f.chosen.length) continue;
        for (const l of f.chosen) {
            if (how.color !== undefined) l.color = how.color && cssOf(how.color);
            if (how.back !== undefined) l.back = how.back && cssOf(how.back, true);
        }
        balance(text, f.items, f.leaves);
        const at = new Map(); // where a character is in the new text of the segment
        let out = '';
        const plain = (a, b) => (out += text.slice(a, b));
        const write = (items, tagged) => {
            let open = NONE;
            const wrap = (key, l) => {
                if (key === open) return;
                if (open !== NONE) out += '</span>';
                if (key !== NONE) out += openTag(l);
                open = key;
            };
            for (const it of items) {
                if (!it.items) {
                    if (!tagged && (it.seen || it.bar)) wrap(it.bar ? NONE : keyOf(it), it);
                    at.set(it, [out.length, out.length + it.b - it.a]);
                    plain(it.a, it.b);
                    continue;
                }
                const inside = leavesOf(it.items).filter((l) => l.seen);
                const whole = tagged || (it.kind === 'emphasis' && uniform(it));
                if (!tagged && inside.length) wrap(whole ? keyOf(inside[0]) : NONE, inside[0]);
                plain(...it.open);
                write(it.items, whole);
                plain(...it.close);
            }
            wrap(NONE);
        };
        write(f.items, false);
        const first = at.get(f.chosen[0]);
        const last = at.get(f.chosen.at(-1));
        if (caret) {
            // (After the character it is after.)
            const before = f.leaves.findLast((l) => l.b <= from);
            start = stop = f.a + shift + (before ? at.get(before)[1] : at.get(f.leaves[0])[0]);
        } else {
            start ??= f.a + shift + first[0];
            stop = f.a + shift + last[1];
        }
        const old = text.slice(f.a, f.b);
        if (out === old) continue;
        let pre = 0;
        while (pre < out.length && pre < old.length && out[pre] === old[pre]) ++pre;
        let suf = 0;
        while (suf < out.length - pre && suf < old.length - pre && out[out.length - 1 - suf] === old[old.length - 1 - suf]) ++suf;
        changes.push({ from: f.a + pre, to: f.b - suf, insert: out.slice(pre, out.length - suf) });
        shift += out.length - old.length;
    }
    let out = text;
    for (const c of [...changes].reverse()) out = out.slice(0, c.from) + c.insert + out.slice(c.to);
    return { text: out, from: start ?? from, to: stop ?? to, changes };
}

/**
 * "x**<span>y</span> z**": a mark between a letter and a tag is not one for Markdown.
 * All that is between such marks gets the colour then.
 */
function balance(text, items, leaves) {
    for (const it of items) {
        if (!it.items) continue;
        balance(text, it.items, leaves);
        const inside = leavesOf(it.items).filter((l) => l.seen);
        if (it.kind !== 'emphasis' || !inside.length || inside.every((l) => keyOf(l) === keyOf(inside[0]))) continue;
        const first = leaves.indexOf(inside[0]);
        const [head, tail] = [inside[0], inside.at(-1)];
        const [before, after] = [leaves[first - 1], leaves[first + inside.length]];
        const bad = keyOf(head) !== NONE && before && keyOf(before) === NONE && isWord(text[it.open[0] - 1]) ? head
            : keyOf(tail) !== NONE && after && keyOf(after) === NONE && isWord(text[it.close[1]]) ? tail : null;
        if (bad) for (const l of inside) Object.assign(l, { color: bad.color, back: bad.back });
    }
}
