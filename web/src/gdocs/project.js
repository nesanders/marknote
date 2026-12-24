// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The Google Doc a note becomes (docs/gdocs.md): its text, one Doc paragraph
// per Markdown block, with where each character came from in the note, so
// edits made in the Doc can be made in the Markdown and the other way round.

import { editMarks, lines as noteLines } from '../review.js';
import { parseMarker } from '../callouts.js';
import { tildesAt } from '../tildes.js';
import { splitAlt } from '../images.js';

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
 * - paras: [{start, end, kind, level, list, prefix (of a new paragraph after it), cont (of a further line of it,
 *   when not as its kind says), inCallout, code, suggested}] (end after its "\n");
 * - spans: [{start, end, bold|italic|strike|code|link}];
 * - anchors: [{id, start, end}] comment anchors;
 * - wrappers: [{start, end, md: [[a, b], …]}]: syntax (emphasis, markers)
 *   to delete when all of its text [start, end) is deleted;
 * - images: [{src, alt, row}], as written (row: in one of a table).
 */
export function project(body, pictures = null) {
    const out = { text: '', md0: [], md1: [], sugg: [], paras: [], spans: [], anchors: [], wrappers: [], images: [], pictures };
    const marks = new Map(editMarks(body).map((m) => [m.start, m]));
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
            // (In a callout, blank lines have the marks of its quote.)
            const lines = gap.split(/\r?\n/);
            if (gap.replace(/\r?\n/g, '') === prefix || (next.inCallout && lines.length > 1 && lines.at(-1) === prefix && !/[^\s>]/.test(lines.slice(0, -1).join('')))) md1 = next.lines[0].start;
        }
        emit('\n', last.end, md1);
        out.paras.push({ start, end: out.text.length, kind: b.kind, level: b.level ?? 0, list: b.list ?? null, prefix: b.newPrefix ?? '', cont: b.cont ?? null, inCallout: Boolean(b.inCallout), code: b.kind === 'code' || b.kind === 'raw' });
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

/** The blocks of a body: [{kind, level, list, newPrefix, cont, inCallout, lines: [{start, end, prefix}]}] (content ranges). */
function blocksOf(body) {
    const blocks = [];
    blocksIn(noteLines(body).map((l) => ({ start: l.start, end: l.end, text: l.text, lead: '' })), '', blocks);
    return blocks;
}

/**
 * Adds the blocks of some lines. `outer`: what the lines begin with, in the
 * content of a callout or toggle (docs/callouts.md); each line's `lead` is what
 * is left of its text.
 */
function blocksIn(ls, outer, blocks) {
    let cur = null; // the open paragraph/list item/quote, which later lines may continue
    let fence = null;
    const close = () => {
        cur = null;
    };
    // A new paragraph's lines; and what its further lines begin with, in a callout.
    const paragraph = `${outer.trimEnd()}\n${outer}`;
    const add = (block, l, m, end = l.end) => {
        block.lines = [{ start: l.start + m.length, end, prefix: l.lead + m }];
        if (outer) Object.assign(block, { inCallout: true, cont: block.cont ?? outer });
        blocks.push(block);
        return block;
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
            add({ kind: 'heading', level: m[2].length, newPrefix: paragraph }, l, m[0], end);
            continue;
        }
        m = LIST.exec(t);
        if (m && (m[3] || m[0].length === t.length)) {
            close();
            const level = Math.floor(indentWidth(m[1]) / 2);
            const list = m[4] ? 'check' : /\d/.test(m[2]) ? 'number' : 'bullet';
            const mark = m[1] + m[2] + ' ' + (m[4] ? '[ ] ' : '');
            cur = add({ kind: 'list', level, list, newPrefix: outer + mark, cont: outer + ' '.repeat(mark.length) }, l, m[0]);
            continue;
        }
        m = QUOTE.exec(t);
        if (m) {
            if (cur?.kind === 'quote' && !cur.plain) {
                cur.lines.push({ start: l.start + m[0].length, end: l.end, prefix: l.lead + m[0] });
                continue;
            }
            close();
            const marked = /^[ \t]*/.exec(t.slice(m[0].length))[0].length + m[0].length;
            const marker = parseMarker(t.slice(marked));
            if (!marker) {
                cur = add({ kind: 'quote', newPrefix: `${outer}>\n${outer}> `, ...(outer ? { cont: `${outer}> ` } : {}) }, l, m[0]);
                continue;
            }
            // The marker line is not in the Doc: its title is, as a paragraph or a heading.
            const inner = `${outer}> `;
            if (marker.title) {
                const heading = /^(#{1,6})[ \t]+/.exec(marker.title);
                const from = marked + marker.titleAt + (heading?.[0].length ?? 0);
                blocks.push({ kind: heading ? 'heading' : 'quote', level: heading?.[1].length ?? 0, newPrefix: `${outer}>\n${inner}`, cont: inner, inCallout: true, lines: [{ start: l.start + from, end: l.start + t.trimEnd().length, prefix: l.lead + t.slice(0, from) }] });
            }
            const content = [];
            for (let q; i + 1 < ls.length && (q = QUOTE.exec(ls[i + 1].text)); ++i) {
                const n = ls[i + 1];
                content.push({ start: n.start + q[0].length, end: n.end, text: n.text.slice(q[0].length), lead: n.lead + q[0] });
            }
            blocksIn(content, inner, blocks);
            continue;
        }
        const lead = /^[ \t]*/.exec(t)[0];
        if (cur && (cur.plain || cur.kind === 'list')) {
            cur.lines.push({ start: l.start + lead.length, end: l.end, prefix: l.lead + lead });
            continue;
        }
        close();
        // (In a callout: indented, as a quote.)
        cur = add({ kind: outer ? 'quote' : 'normal', plain: true, newPrefix: paragraph }, l, lead);
    }
}

/** Projects Markdown inline content body[i, end) (raw: only review markers and colors are syntax, and pictures that are sent). */
function inline(s, i, end, style, out, marks, emit, raw, sugg = null) {
    const spanFrom = (start, st) => {
        const keys = Object.keys(st);
        if (keys.length && out.text.length > start) out.spans.push({ start, end: out.text.length, ...st });
    };
    while (i < end) {
        const m = marks.get(i);
        if (m && m.end <= end) {
            const start = out.text.length;
            if (m.type === 'color') { // (the Doc does not have its colors)
                inline(s, m.from, m.to, style, out, marks, emit, raw, sugg);
            } else if (m.type === 'comment') {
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
                out.images.push({ src: img.url, alt: s.slice(i + 2, img.close), title: img.title, row: true });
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
                    out.images.push({ src: url, alt: s.slice(open + 1, close), title: link.title, row: false });
                    const ch = out.pictures?.get(url);
                    if (ch !== undefined) {
                        if (ch) emit(ch, i, link.end, sugg);
                        i = link.end;
                        continue;
                    }
                }
                // ("description|300": its width is not of the description, docs/images.md.)
                const textEnd = c === '!' ? open + 1 + splitAlt(s.slice(open + 1, close)).alt.length : close;
                inline(s, open + 1, textEnd, c === '!' ? style : { ...style, link: url }, out, marks, emit, raw, sugg);
                if (c !== '!') spanFrom(start, { link: url });
                out.wrappers.push({ start, end: out.text.length, md: [[i, open + 1], [textEnd, link.end]] });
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

/** The link or image whose "[" is at open: {close (its "]"), url, title (as written), end}, or null. */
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
    // A title may have brackets of its own.
    const url = angle ? angle[1] : s.slice(close + 2, paren).trim().split(/\s+/)[0];
    const after = angle ? from : s.indexOf(url, close + 2) + url.length;
    const title = /^[ \t]+("(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)*')[ \t]*\)/.exec(s.slice(after, end));
    return { close, end: title ? after + title[0].length : paren + 1, url, title: title?.[1] ?? '' };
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
    if (c === '~') return struck(s, i, end);
    const two = s[i + 1] === c;
    if (c === '_' && word(s[i - 1])) return null;
    const d = two ? c + c : c;
    const from = i + d.length;
    if (from >= end || /\s/.test(s[from]) || (two && s[from] === c)) {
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
    return { from, to: j, end: j + d.length, style: two ? { bold: true } : { italic: true } };
}

/** The same for "~struck~" and "~~struck~~". */
function struck(s, i, end) {
    const open = tildesAt(s, i);
    if (!open?.open) return null;
    const from = i + open.length;
    for (let j = from; (j = s.indexOf('~', j)) >= 0 && j + open.length <= end; ++j) {
        const close = tildesAt(s, j);
        if (close?.close && close.length === open.length) return { from, to: j, end: j + close.length, style: { strike: true } };
    }
    return null;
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
