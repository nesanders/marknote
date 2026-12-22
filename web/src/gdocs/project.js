// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The Google Doc a note becomes (docs/gdocs.md): its text, one Doc paragraph
// per Markdown block, with where each character came from in the note, so
// edits made in the Doc can be made in the Markdown and the other way round.

import { lines as noteLines, parseMarks } from '../review.js';

const DATA_RE = /^<!-- marknote-review \{.*\} -->$/;
const COMMENT_LINE = /^\s*<!--.*-->\s*$/;
const FENCE = /^ {0,3}(`{3,}|~{3,})(.*)$/;
const HEADING = /^( {0,3})(#{1,6})([ \t]+|$)/;
const LIST = /^([ \t]*)([-*+]|\d{1,9}[.)])([ \t]+|$)(\[[ xX]\][ \t]+)?/;
const QUOTE = /^ {0,3}> ?/;
const HR = /^ {0,3}([-*_])([ \t]*\1){2,}[ \t]*$/;
const TABLE = /^ {0,3}\|/;
const PUNCT = /[!-/:-@[-`{-~]/;
export const LINE_BREAK = '\u000b';

const indentWidth = (s) => [...s].reduce((n, c) => n + (c === '\t' ? 4 : 1), 0);

/**
 * Projects a note body. `pictures`: a Map from the destination of an image to
 * the character it is in the text ('': nothing); any other image is its alt
 * text. Returns {text, md0, md1, sugg, paras, spans, anchors, wrappers, images}:
 * - text: the Doc's text (suggested insertions included), ending with "\n";
 * - md0[i], md1[i]: the note range character i stands for (an insertion
 *   before i goes at md0[i]; deleting i deletes [md0, md1));
 * - sugg[i]: null, or {type: 'insert'|'delete', id} for suggested text;
 * - paras: [{start, end, kind, level, list, quote, prefix, code, suggested}] (end after its "\n");
 * - spans: [{start, end, bold|italic|strike|code|link}];
 * - anchors: [{id, start, end}] comment anchors;
 * - wrappers: [{start, end, md: [[a, b], …]}]: syntax (emphasis, markers)
 *   to delete when all of its text [start, end) is deleted;
 * - images: [{src, alt, row}], as written (row: in one of a table).
 */
export function project(body, pictures = null) {
    const out = { text: '', md0: [], md1: [], sugg: [], paras: [], spans: [], anchors: [], wrappers: [], images: [], pictures };
    const marks = new Map(parseMarks(body).filter((m) => !m.parent).map((m) => [m.start, m]));
    const blocks = blocksOf(body);
    const emit = (ch, a, b, sugg = null) => {
        out.text += ch;
        out.md0.push(a);
        out.md1.push(b);
        out.sugg.push(sugg);
    };
    for (let bi = 0; bi < blocks.length; ++bi) {
        const b = blocks[bi];
        const start = out.text.length;
        b.lines.forEach((l, li) => {
            if (li > 0) {
                const prev = b.lines[li - 1];
                emit(LINE_BREAK, prev.end, l.start);
            }
            if (b.kind === 'code') {
                for (let i = l.start; i < l.end; ++i) emit(body[i], i, i + 1);
            } else {
                inline(body, l.start, l.end, {}, out, marks, emit, b.kind === 'raw');
            }
        });
        const last = b.lines[b.lines.length - 1];
        const next = blocks[bi + 1];
        // Deleting the break merges with the next block: only when nothing hidden lies between.
        let md1 = last.end;
        if (next) {
            const gap = body.slice(last.end, next.lines[0].start);
            const prefix = next.lines[0].prefix ?? '';
            if (gap.replace(/\r?\n/g, '') === prefix) md1 = next.lines[0].start;
        }
        emit('\n', last.end, md1);
        out.paras.push({ start, end: out.text.length, kind: b.kind, level: b.level ?? 0, list: b.list ?? null, prefix: b.newPrefix ?? '', code: b.kind === 'code' || b.kind === 'raw' });
    }
    markSuggestedParagraphs(out);
    if (!blocks.length) {
        const end = body.replace(/\s+$/, '').length;
        emit('\n', end, end);
        out.paras.push({ start: 0, end: 1, kind: 'normal', level: 0, list: null, prefix: '', code: false });
    }
    return out;
}

/**
 * A paragraph that is suggested insertions as a whole is a suggested paragraph
 * (para.suggested): the break before it belongs to the first of them. List items
 * only in a list, as the Doc gives a new paragraph the kind of the one above.
 */
function markSuggestedParagraphs(out) {
    let above = out.paras[0]; // the last paragraph that is not suggested
    for (let pi = 1; pi < out.paras.length; ++pi) {
        const para = out.paras[pi];
        const over = above;
        above = para;
        if (para.kind !== 'normal' && !(para.kind === 'list' && over.kind === 'list')) continue;
        const first = out.sugg[para.start];
        if (para.end - para.start < 2 || first?.type !== 'insert') continue;
        let whole = true;
        for (let i = para.start; i < para.end - 1 && whole; ++i) whole = out.sugg[i]?.type === 'insert';
        if (!whole) continue;
        para.suggested = true;
        above = over;
        out.sugg[para.start - 1] = { type: 'insert', id: first.id };
    }
}

/** The blocks of a body: [{kind, level, list, newPrefix, lines: [{start, end, prefix}]}] (content ranges). */
function blocksOf(body) {
    const ls = noteLines(body);
    const blocks = [];
    let cur = null; // the open paragraph/list item/quote, which later lines may continue
    let fence = null;
    const close = () => {
        cur = null;
    };
    for (let i = 0; i < ls.length; ++i) {
        const l = ls[i];
        const t = l.text;
        const f = FENCE.exec(t);
        if (fence) {
            if (f && f[1][0] === fence.ch && f[1].length >= fence.len && !f[2].trim()) {
                fence = null;
                continue;
            }
            blocks.push({ kind: 'code', lines: [{ start: l.start, end: l.end, prefix: '' }] });
            continue;
        }
        if (f && !(f[1][0] === '`' && f[2].includes('`'))) {
            fence = { ch: f[1][0], len: f[1].length };
            close();
            continue;
        }
        if (!t.trim()) {
            close();
            continue;
        }
        if (DATA_RE.test(t) || COMMENT_LINE.test(t) || HR.test(t)) {
            close();
            continue;
        }
        if (TABLE.test(t)) {
            close();
            blocks.push({ kind: 'raw', lines: [{ start: l.start, end: l.end, prefix: '' }] });
            continue;
        }
        let m = HEADING.exec(t);
        if (m) {
            close();
            let end = l.end;
            const closing = / +#+ *$/.exec(t);
            if (closing && closing.index >= m[0].length) end = l.start + closing.index;
            blocks.push({ kind: 'heading', level: m[2].length, newPrefix: '\n', lines: [{ start: l.start + m[0].length, end, prefix: m[0] }] });
            continue;
        }
        m = LIST.exec(t);
        if (m && (m[3] || m[0].length === t.length)) {
            close();
            const level = Math.floor(indentWidth(m[1]) / 2);
            const list = m[4] ? 'check' : /\d/.test(m[2]) ? 'number' : 'bullet';
            const newPrefix = m[1] + m[2] + ' ' + (m[4] ? '[ ] ' : '');
            cur = { kind: 'list', level, list, newPrefix, contIndent: m[1].length + m[2].length + 1, lines: [{ start: l.start + m[0].length, end: l.end, prefix: m[0] }] };
            blocks.push(cur);
            continue;
        }
        m = QUOTE.exec(t);
        if (m) {
            if (cur?.kind === 'quote') {
                cur.lines.push({ start: l.start + m[0].length, end: l.end, prefix: m[0] });
            } else {
                close();
                cur = { kind: 'quote', newPrefix: '>\n> ', lines: [{ start: l.start + m[0].length, end: l.end, prefix: m[0] }] };
                blocks.push(cur);
            }
            continue;
        }
        const lead = /^[ \t]*/.exec(t)[0];
        if (cur && (cur.kind === 'normal' || cur.kind === 'list')) {
            cur.lines.push({ start: l.start + lead.length, end: l.end, prefix: lead });
            continue;
        }
        close();
        cur = { kind: 'normal', newPrefix: '\n', lines: [{ start: l.start + lead.length, end: l.end, prefix: lead }] };
        blocks.push(cur);
    }
    return blocks;
}

/** Projects Markdown inline content body[i, end) (raw: only review markers are syntax, and pictures that are sent). */
function inline(s, i, end, style, out, marks, emit, raw, sugg = null) {
    const spanFrom = (start, st) => {
        const keys = Object.keys(st);
        if (keys.length && out.text.length > start) out.spans.push({ start, end: out.text.length, ...st });
    };
    while (i < end) {
        const m = marks.get(i);
        if (m && m.end <= end) {
            const start = out.text.length;
            if (m.type === 'comment') {
                inline(s, m.from, m.to, style, out, marks, emit, raw, sugg);
                if (m.id) out.anchors.push({ id: m.id, start, end: out.text.length });
            } else {
                inline(s, m.from, m.to, style, out, marks, emit, raw, { type: m.type, id: m.id ?? m.ref });
            }
            out.wrappers.push({ start, end: out.text.length, md: [[m.start, m.from], [m.to, m.end]] });
            i = m.end;
            continue;
        }
        const c = s[i];
        if (raw) {
            const img = c === '!' && s[i + 1] === '[' && s[i - 1] !== '\\' ? linkAt(s, i + 1, end) : null;
            const code = c === '`' ? /^(`+)(?!`).*?[^`]\1(?!`)/.exec(s.slice(i, end))?.[0].length : 0;
            const to = i + (code || 1);
            if (img) {
                out.images.push({ src: img.url, alt: s.slice(i + 2, img.close), row: true });
                const ch = out.pictures?.get(img.url);
                if (ch !== undefined) {
                    if (ch) emit(ch, i, img.end, sugg);
                    i = img.end;
                    continue;
                }
            }
            for (; i < to; ++i) emit(s[i], i, i + 1, sugg);
            continue;
        }
        if (c === '\\' && i + 1 < end && PUNCT.test(s[i + 1])) {
            emit(s[i + 1], i, i + 2, sugg);
            i += 2;
            continue;
        }
        if (c === '`') {
            let n = 0;
            while (s[i + n] === '`') ++n;
            const tick = '`'.repeat(n);
            let j = s.indexOf(tick, i + n);
            while (j >= 0 && s[j + n] === '`') j = s.indexOf(tick, j + n + 1);
            if (j >= 0 && j + n <= end && j > i + n) {
                const start = out.text.length;
                let a = i + n;
                let b = j;
                if (s[a] === ' ' && s[b - 1] === ' ' && b - a > 2) {
                    ++a;
                    --b;
                }
                for (let k = a; k < b; ++k) emit(s[k], k, k + 1, sugg);
                spanFrom(start, { ...style, code: true });
                out.wrappers.push({ start, end: out.text.length, md: [[i, a], [b, j + n]] });
                i = j + n;
                continue;
            }
            for (let k = 0; k < n; ++k) emit('`', i + k, i + k + 1, sugg);
            i += n;
            continue;
        }
        if ((c === '!' && s[i + 1] === '[') || c === '[') {
            const open = c === '!' ? i + 1 : i;
            const link = linkAt(s, open, end);
            if (link) {
                const { close, url } = link;
                const start = out.text.length;
                if (c === '!') {
                    out.images.push({ src: url, alt: s.slice(open + 1, close), row: false });
                    const ch = out.pictures?.get(url);
                    if (ch !== undefined) {
                        if (ch) emit(ch, i, link.end, sugg);
                        i = link.end;
                        continue;
                    }
                }
                inline(s, open + 1, close, c === '!' ? style : { ...style, link: url }, out, marks, emit, raw, sugg);
                if (c !== '!') spanFrom(start, { link: url });
                out.wrappers.push({ start, end: out.text.length, md: [[i, open + 1], [close, link.end]] });
                i = link.end;
                continue;
            }
        }
        if (c === '<') {
            const auto = /^<(https?:\/\/[^\s<>]+|mailto:[^\s<>]+)>/.exec(s.slice(i, end));
            if (auto) {
                const start = out.text.length;
                for (let k = 0; k < auto[1].length; ++k) emit(auto[1][k], i + 1 + k, i + 2 + k, sugg);
                spanFrom(start, { link: auto[1] });
                out.wrappers.push({ start, end: out.text.length, md: [[i, i + 1], [i + auto[0].length - 1, i + auto[0].length]] });
                i += auto[0].length;
                continue;
            }
        }
        const delim = c === '*' || c === '_' || c === '~' ? emphasis(s, i, end) : null;
        if (delim) {
            const start = out.text.length;
            const st = { ...style, ...delim.style };
            inline(s, delim.from, delim.to, st, out, marks, emit, raw, sugg);
            spanFrom(start, delim.style);
            out.wrappers.push({ start, end: out.text.length, md: [[i, delim.from], [delim.to, delim.end]] });
            i = delim.end;
            continue;
        }
        emit(c, i, i + 1, sugg);
        ++i;
    }
}

/** The link or image whose "[" is at open: {close (its "]"), url, end}, or null. */
function linkAt(s, open, end) {
    const close = matching(s, open, end);
    if (close < 0 || s[close + 1] !== '(') return null;
    const angle = /^\s*<([^<>\n]*)>/.exec(s.slice(close + 2, end));
    const from = close + 2 + (angle?.[0].length ?? 0);
    let paren = s.indexOf(')', from);
    if (paren < 0 || paren >= end) return null;
    // Brackets in the address, in pairs: "a_(b).png".
    let depth = 0;
    for (let k = from; k < end && !/\s/.test(s[k]); ++k) {
        if (s[k] === '(') ++depth;
        else if (s[k] === ')' && --depth < 0) {
            paren = k;
            break;
        }
    }
    return { close, end: paren + 1, url: angle ? angle[1] : s.slice(close + 2, paren).trim().split(/\s+/)[0] };
}

/** The "]" closing the "[" at open (nesting counted), or -1. */
function matching(s, open, end) {
    let depth = 0;
    for (let k = open; k < end; ++k) {
        if (s[k] === '\\') {
            ++k;
            continue;
        }
        if (s[k] === '[') ++depth;
        else if (s[k] === ']' && --depth === 0) return k;
    }
    return -1;
}

const word = (ch) => ch !== undefined && /[\p{L}\p{N}]/u.test(ch);

/** Emphasis opening at i: {from, to, end, style}, or null. */
function emphasis(s, i, end) {
    const c = s[i];
    const two = s[i + 1] === c;
    if (c === '~' && !two) return null;
    if (c === '_' && word(s[i - 1])) return null;
    const d = two ? c + c : c;
    const from = i + d.length;
    if (from >= end || /\s/.test(s[from]) || (two && s[from] === c && c !== '~')) {
        if (!two || s[from] !== c) return null;
    }
    let j = from + 1;
    for (;;) {
        j = s.indexOf(d, j);
        if (j < 0 || j + d.length > end) return null;
        const okClose = !/\s/.test(s[j - 1]) && (two || s[j + 1] !== c) && !(c === '_' && word(s[j + d.length]));
        if (okClose && j > from) break;
        j += 1;
    }
    const style = c === '~' ? { strike: true } : two ? { bold: true } : { italic: true };
    return { from, to: j, end: j + d.length, style };
}

/**
 * The committed view (suggested insertions left out): {text, at} where
 * at[k] is the projection index of committed character k.
 */
export function committed(p) {
    let text = '';
    const at = [];
    for (let i = 0; i < p.text.length; ++i) {
        if (p.sugg[i]?.type === 'insert') continue;
        text += p.text[i];
        at.push(i);
    }
    return { text, at };
}
