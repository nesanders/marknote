// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Comments and suggested edits (see docs/review.md): CriticMarkup markers in
// the text ({++ins++}, {--del--}, {==anchor==}, each optionally followed by
// {#id}) and one "<!-- marknote-review {json} -->" line at the end of the note
// holding the threads. Everything works on whole notes as plain text, by
// UTF-16 offset; the desktop app has a port of the same rules, checked against
// the same fixtures (src/autotests/data/review.json).

import { stringify } from './database.js';
import { colorMarks, tagAt, withoutColors, withoutEmpty } from './colors.js';

const DATA_RE = /^<!-- marknote-review (\{.*\}) -->\r?$/;
const ID_RE = /^\{#([A-Za-z0-9_-]{1,64})\}/;
const KINDS = { '{++': ['insert', '++}'], '{--': ['delete', '--}'], '{==': ['comment', '==}'] };

// ---------------------------------------------------------------------------
// Lines and markers

/** The lines of a text: [{start, end, text, code}] (end excludes "\r\n"; code: inside a fence). */
export function lines(text) {
    const out = [];
    let fence = null;
    let at = 0;
    for (const raw of text.split('\n')) {
        const line = raw.endsWith('\r') ? raw.slice(0, -1) : raw;
        const f = /^ {0,3}(`{3,}|~{3,})(.*)$/.exec(line);
        let code = false;
        if (fence) {
            code = true;
            if (f && f[1][0] === fence.ch && f[1].length >= fence.len && !f[2].trim()) fence = null;
        } else if (f && !(f[1][0] === '`' && f[2].includes('`'))) {
            fence = { ch: f[1][0], len: f[1].length };
            code = true;
        }
        out.push({ start: at, end: at + line.length, text: line, code });
        at += raw.length + 1;
    }
    return out;
}

/** End of the inline code span starting at i (a run of backticks), or -1 if it is not closed on the line. */
function codeSpanEnd(s, i) {
    let n = 0;
    while (s[i + n] === '`') ++n;
    let j = i + n;
    for (;;) {
        j = s.indexOf('`'.repeat(n), j);
        if (j < 0) return -1;
        let m = 0;
        while (s[j + m] === '`') ++m;
        if (m === n) return j + n;
        j += m;
    }
}

function runLength(s, i) {
    let n = 0;
    while (s[i + n] === '`') ++n;
    return n;
}

// `open`: from where on in the line s a '{++', '{--' or '{==' is known not to be closed any more:
// then no further one is. (Else each of many looks through the rest of the line: a text of them stopped the page.)

/** A suggestion marker (insert/delete) starting at i of s, or null. */
function suggestionAt(s, i, open) {
    const start = s.slice(i, i + 3);
    const k = KINDS[start];
    if (!k || k[0] === 'comment' || i >= open[start]) return null;
    const close = s.indexOf(k[1], i + 3);
    if (close < 0) open[start] = i;
    if (close < 0 || close === i + 3) return null;
    return finish(s, { type: k[0], start: i, from: i + 3, to: close }, close + 3);
}

/** A comment anchor starting at i of s (it may hold whole suggestion markers), or null. */
function commentAt(s, i, open) {
    if (i >= open['{=='] || s.slice(i, i + 3) !== '{==') return null;
    const children = [];
    let k = i + 3;
    while (k < s.length) {
        if (s.startsWith('==}', k)) {
            if (k === i + 3) return null;
            const m = finish(s, { type: 'comment', start: i, from: i + 3, to: k }, k + 3);
            m.children = children;
            return m;
        }
        if (s[k] === '`') {
            const e = codeSpanEnd(s, k);
            k = e < 0 ? k + runLength(s, k) : e;
            continue;
        }
        const sm = suggestionAt(s, k, open);
        if (sm) {
            children.push(sm);
            k = sm.end;
            continue;
        }
        ++k;
    }
    open['{=='] = i;
    return null;
}

function finish(s, m, after) {
    const id = ID_RE.exec(s.slice(after));
    m.id = id ? id[1] : null;
    m.end = id ? after + id[0].length : after;
    m.text = s.slice(m.from, m.to);
    return m;
}

function shift(m, by) {
    const out = { ...m, start: m.start + by, from: m.from + by, to: m.to + by, end: m.end + by, ref: m.id ?? `@${m.start + by}` };
    if (m.children) out.children = m.children.map((c) => ({ ...shift(c, by), parent: out.ref, parentStart: out.start }));
    return out;
}

/** Markers and code spans of one line, offsets relative to the line. */
function scanLine(s) {
    const marks = [];
    const code = [];
    const open = { '{++': Infinity, '{--': Infinity, '{==': Infinity };
    let i = 0;
    while (i < s.length) {
        if (s[i] === '`') {
            const e = codeSpanEnd(s, i);
            if (e < 0) i += runLength(s, i);
            else {
                code.push([i, e]);
                i = e;
            }
            continue;
        }
        if (s[i] === '{') {
            const m = commentAt(s, i, open) ?? suggestionAt(s, i, open);
            if (m) {
                marks.push(m);
                i = m.end;
                continue;
            }
        }
        ++i;
    }
    return { marks, code };
}

/**
 * All markers of a text, in order: [{type, id, ref, start, end, from, to, text,
 * children?, parent?}]. start/end span the whole marker with its {#id},
 * from/to its text; ref is the id, or "@" and the start for a marker without
 * one. Comment anchors list the suggestion markers inside them as children
 * (which are also in the list, after their anchor, with parent set).
 */
export function parseMarks(text) {
    const out = [];
    for (const l of lines(text)) {
        if (l.code || !l.text.includes('{')) continue;
        for (const m of scanLine(l.text).marks) {
            const g = shift(m, l.start);
            out.push(g);
            if (g.children) out.push(...g.children);
        }
    }
    return out;
}

/**
 * What is hidden in a text being edited, as in parseMarks: its markers, and the tags of
 * its colours ({type: 'color', …}, docs/colors.md), which edits keep whole as well.
 */
export function editMarks(text) {
    const colors = colorMarks(text);
    return colors.length ? [...parseMarks(text), ...colors].sort((a, b) => a.start - b.start || b.end - a.end) : parseMarks(text);
}

/** [from, to) for the clipboard: without the syntax of markers and colours that are only partly in it. */
export function copyText(text, from, to) {
    const cuts = editMarks(text).filter((m) => m.start < from || m.end > to)
        .flatMap((m) => [[m.start, m.from], [m.to, m.end]]).filter(([a, b]) => a < to && b > from).sort((x, y) => y[0] - x[0]);
    let out = text.slice(from, to);
    for (const [a, b] of cuts) out = out.slice(0, Math.max(0, a - from)) + out.slice(Math.min(b, to) - from);
    return out;
}

/** The text with markers and colours taken out: insertions and anchors keep their text, deletions too (the text as it reads with both). */
export function plain(s) {
    s = withoutColors(s);
    let out = '';
    let at = 0;
    for (const m of scanLine(s).marks) {
        out += s.slice(at, m.start) + (m.children ? plain(m.text) : m.text);
        at = m.end;
    }
    return out + s.slice(at);
}

// ---------------------------------------------------------------------------
// The review data line

/** {data, line}: the review data of a text and its line index ({} and -1 without one). */
export function readData(text) {
    const ls = lines(text);
    const last = ls.findLastIndex((l) => l.text.trim());
    for (let i = ls.length - 1; i >= 0; --i) {
        if (ls[i].code && i !== last) continue; // (the last line is the data line also below a code fence that is not closed)
        const m = DATA_RE.exec(ls[i].text);
        if (!m) continue;
        try {
            const data = JSON.parse(m[1]);
            if (data && typeof data === 'object' && !Array.isArray(data)) return { data, line: i };
        } catch {
            // not JSON: ordinary text
        }
    }
    return { data: {}, line: -1 };
}

/**
 * {body, data}: the text without its review data line and the blank lines before it. With `typing`, for
 * edits of the text, only the one blank line that is always there: others are new paragraphs, still empty.
 */
export function split(text, typing = false) {
    const { data, line } = readData(text);
    if (line < 0) return { body: text, data };
    const raw = text.split('\n');
    const after = raw.slice(line + 1);
    if (after.every((l) => !l.replace(/\r$/, '').trim())) {
        const before = raw.slice(0, line);
        while (before.length && !before[before.length - 1].replace(/\r$/, '')) {
            before.pop();
            if (typing) break;
        }
        const eol = text.includes('\r\n') ? '\r\n' : '\n';
        const body = before.map((l) => l.replace(/\r$/, '')).join(eol);
        return { body: body ? body + eol : '', data };
    }
    raw.splice(line, 1);
    return { body: raw.join('\n'), data };
}

function isEmpty(o) {
    return !o || Object.keys(o).length === 0;
}

/** The text with its review data set (or removed, when there is none left). Suggestions without markers are dropped. `typing`: see split. */
export function join(body, data, typing = false) {
    const marks = parseMarks(body);
    const d = { ...data };
    if (d.suggestions) {
        const used = new Set(marks.filter((m) => m.type !== 'comment' && m.id).map((m) => m.id));
        d.suggestions = Object.fromEntries(Object.entries(d.suggestions).filter(([id]) => used.has(id)));
    }
    for (const k of ['comments', 'suggestions']) if (k in d && isEmpty(d[k])) delete d[k];
    if (isEmpty(d)) return body;
    const eol = body.includes('\r\n') ? '\r\n' : '\n';
    const b = body.replace(typing ? /\r?\n$/ : /(\r?\n)+$/, '');
    return (b ? b + eol + eol : '') + `<!-- marknote-review ${stringify(d)} -->` + eol;
}

// ---------------------------------------------------------------------------
// Operations

function lineAt(ls, pos) {
    return ls.find((l) => pos >= l.start && pos <= l.end);
}

function idTaken(id, marks, data) {
    return marks.some((m) => m.id === id) || Boolean(data.comments?.[id]) || Boolean(data.suggestions?.[id]);
}

const overlaps = (a0, a1, b0, b1) => a0 < b1 && a1 > b0;
const VALID_ID = /^[A-Za-z0-9_-]{1,64}$/;

/** The range checks shared by comment and suggest: one line, outside code; returns {line, code} or null. */
function rangeLine(body, from, to) {
    if (!(from >= 0 && to >= from && to <= body.length)) return null;
    const ls = lines(body);
    const l = lineAt(ls, from);
    if (!l || l.code || to > l.end) return null;
    if (DATA_RE.test(l.text)) return null;
    const { code } = scanLine(l.text);
    for (const [s, e] of code) {
        const cs = l.start + s;
        const ce = l.start + e;
        const inside = (p) => p > cs && p < ce;
        if (inside(from) || inside(to)) return null;
    }
    return l;
}

/**
 * Wraps a range in a comment anchor with this id (which may already have
 * other anchors: a thread over several lines). The comment operation's range
 * rules apply. Returns {body, inner} (the anchored text), or null.
 */
export function wrapAnchor(body, from, to, id) {
    if (!(to > from) || !VALID_ID.test(id ?? '')) return null;
    if (!rangeLine(body, from, to)) return null;
    const marks = parseMarks(body);
    for (let changed = true; changed;) {
        changed = false;
        for (const m of marks) {
            if (!overlaps(from, to, m.start, m.end)) continue;
            if (m.type === 'comment' || m.parent) return null;
            if (m.start < from || m.end > to) {
                from = Math.min(from, m.start);
                to = Math.max(to, m.end);
                changed = true;
            }
        }
        // (A coloured span is in the anchor, or the anchor in its text.)
        for (const m of colorMarks(body)) {
            if (!overlaps(from, to, m.start, m.end) || (from <= m.start && to >= m.end) || (from >= m.from && to <= m.to)) continue;
            from = Math.min(from, m.start);
            to = Math.max(to, m.end);
            changed = true;
        }
    }
    const inner = body.slice(from, to);
    return { body: body.slice(0, from) + '{==' + inner + '==}{#' + id + '}' + body.slice(to), inner };
}

function comment(body, data, op) {
    if (!op.text || !VALID_ID.test(op.id ?? '')) return null;
    if (idTaken(op.id, parseMarks(body), data)) return null;
    const w = wrapAnchor(body, op.from, op.to, op.id);
    if (!w) return null;
    const comments = { ...data.comments };
    comments[op.id] = { posts: [post(op)], quote: plain(w.inner), status: 'open' };
    return { body: w.body, data: { ...data, comments } };
}

function post(op) {
    return { author: op.author ?? '', text: op.text, time: op.time ?? '' };
}

function thread(data, id, fn) {
    const t = data.comments?.[id];
    if (!t) return null;
    const next = fn({ ...t, posts: [...(t.posts ?? [])] });
    return next ? { ...data, comments: { ...data.comments, [id]: next } } : null;
}

/** Appends to a linked note's outbox (docs/gdocs.md); other notes are left alone. */
function queue(data, entry, quiet) {
    if (quiet || !data.google || typeof data.google !== 'object') return data;
    return { ...data, google: { ...data.google, outbox: [...(data.google.outbox ?? []), entry] } };
}

function deleteComment(body, data, ref, quiet) {
    const marks = parseMarks(body).filter((m) => m.type === 'comment' && m.ref === ref);
    if (!marks.length && !data.comments?.[ref]) return null;
    let out = body;
    for (const m of [...marks].reverse()) out = out.slice(0, m.start) + m.text + out.slice(m.end);
    const comments = { ...data.comments };
    const linked = comments[ref]?.google;
    delete comments[ref];
    const d = { ...data, comments };
    return { body: out, data: linked ? queue(d, { google: linked, type: 'deleteComment' }, quiet) : d };
}

/**
 * Marks a range as a suggested deletion and/or `insert` as a suggested
 * insertion there, with this id (which may already have other markers). The
 * suggest operation's range rules apply. Returns the new body, or null.
 */
export function wrapSuggestion(body, from, to, insert, id) {
    insert = insert ?? '';
    if (!VALID_ID.test(id ?? '')) return null;
    if (from === to && !insert) return null;
    if (/[\r\n]/.test(insert) || insert.includes('++}')) return null;
    if (!rangeLine(body, from, to)) return null;
    const old = body.slice(from, to);
    if (old.includes('--}')) return null;
    for (const m of parseMarks(body)) {
        const hits = from === to ? m.start < from && from < m.end : overlaps(from, to, m.start, m.end);
        if (!hits) continue;
        if (m.type === 'comment' && from >= m.from && to <= m.to) continue; // inside the anchor's text (children are checked on their own)
        return null;
    }
    const tag = `{#${id}}`;
    // Not the tags of a coloured span that is only partly deleted.
    const cuts = [];
    for (const m of colorMarks(body)) {
        if (from <= m.start && to >= m.end && from < to) continue;
        for (const [a, b] of [[m.start, m.from], [m.to, m.end]]) if (overlaps(from, to, a, b) || (from === to && a < from && from < b)) cuts.push([a, b]);
    }
    let out = body.slice(0, from);
    let at = from;
    for (const [a, b] of cuts.sort((x, y) => x[0] - y[0])) {
        if (a > at) out += `{--${body.slice(at, a)}--}${tag}`;
        out += body.slice(Math.max(a, from), b);
        at = Math.max(b, at);
    }
    if (at < to) out += `{--${body.slice(at, to)}--}${tag}`;
    return out + (insert ? `{++${insert}++}${tag}` : '') + body.slice(Math.max(at, to));
}

function suggest(body, data, op) {
    if (!VALID_ID.test(op.id ?? '') || idTaken(op.id, parseMarks(body), data)) return null;
    const out = wrapSuggestion(body, op.from, op.to, op.insert, op.id);
    if (out === null) return null;
    const suggestions = { ...data.suggestions, [op.id]: { author: op.author ?? '', time: op.time ?? '' } };
    return { body: out, data: { ...data, suggestions } };
}

/** Accepts or rejects suggestion markers (all of them, or those with one ref). */
function resolve(body, data, accept, ref = null, quiet = false) {
    const marks = parseMarks(body);
    const targets = marks.filter((m) => m.type !== 'comment' && (ref === null || m.ref === ref));
    if (!targets.length) return ref === null ? { body, data } : null;
    const keep = (m) => (m.type === 'insert') === accept;
    const edits = [];
    const byParent = new Map();
    for (const m of targets) {
        if (m.parent) {
            if (!byParent.has(m.parentStart)) byParent.set(m.parentStart, []);
            byParent.get(m.parentStart).push(m);
        } else edits.push({ start: m.start, end: m.end, text: keep(m) ? m.text : '' });
    }
    for (const [pref, kids] of byParent) {
        const p = marks.find((m) => m.type === 'comment' && m.start === pref);
        let inner = body.slice(p.from, p.to);
        for (const k of [...kids].reverse()) inner = inner.slice(0, k.start - p.from) + (keep(k) ? k.text : '') + inner.slice(k.end - p.from);
        if (inner === '') edits.push({ start: p.start, end: p.end, text: '' });
        else for (const k of kids) edits.push({ start: k.start, end: k.end, text: keep(k) ? k.text : '' });
    }
    edits.sort((a, b) => b.start - a.start);
    let out = body;
    for (const e of edits) out = out.slice(0, e.start) + e.text + out.slice(e.end);
    out = withoutEmpty(out);
    const suggestions = { ...data.suggestions };
    let d = data;
    const sent = new Set();
    for (const m of targets) {
        const g = m.id && suggestions[m.id]?.google;
        if (g && !sent.has(m.id)) {
            sent.add(m.id);
            d = queue(d, { google: g, type: accept ? 'accept' : 'reject' }, quiet);
        }
        if (m.id) delete suggestions[m.id];
    }
    return { body: out, data: { ...d, suggestions } };
}

/**
 * Applies one operation (docs/review.md) to a whole note; returns the new
 * text, or null when the operation does not fit.
 */
export function apply(text, op) {
    const { body, data } = split(text);
    let r = null;
    switch (op.type) {
    case 'comment': r = comment(body, data, op); break;
    case 'reply':
        if (!op.text) return null;
        r = thread(data, op.id, (t) => ({ ...t, posts: [...t.posts, post(op)] }));
        r = r && { body, data: r };
        break;
    case 'resolve':
    case 'reopen': {
        const d = thread(data, op.id, (t) => ({ ...t, status: op.type === 'resolve' ? 'resolved' : 'open' }));
        r = d && { body, data: d };
        break;
    }
    case 'deleteComment': r = deleteComment(body, data, op.id, op.quiet); break;
    case 'suggest': r = suggest(body, data, op); break;
    case 'accept': r = resolve(body, data, true, op.id, op.quiet); break;
    case 'reject': r = resolve(body, data, false, op.id, op.quiet); break;
    case 'acceptAll': r = resolve(body, data, true, null, op.quiet); break;
    case 'rejectAll': r = resolve(body, data, false, null, op.quiet); break;
    default: return null;
    }
    if (!r) return null;
    return join(r.body, r.data);
}

// ---------------------------------------------------------------------------
// For the apps

/** A new id: a letter ("c" comment, "s" suggestion) and 8 random characters. */
export function newId(prefix) {
    const abc = 'abcdefghijklmnopqrstuvwxyz0123456789';
    let s = prefix;
    for (let i = 0; i < 8; ++i) s += abc[Math.floor(Math.random() * abc.length)];
    return s;
}

/** The current time as written in posts: YYYY-MM-DDTHH:MM:SSZ. */
export function now(date = new Date()) {
    return date.toISOString().replace(/\.\d{3}Z$/, 'Z');
}

/**
 * Everything a review panel shows, in the note's order:
 * {comments: [{ref, id, status, posts, quote, anchored, start}],
 *  suggestions: [{ref, id, author, time, deleted, inserted, start, parent}]}.
 * Threads whose text is gone come last, with anchored false.
 */
export function overview(text) {
    const { body, data } = split(text);
    const marks = parseMarks(body);
    const comments = [];
    const seen = new Map();
    for (const m of marks) {
        if (m.type !== 'comment') continue;
        if (seen.has(m.ref)) {
            seen.get(m.ref).quote += ' … ' + plain(m.text);
            continue;
        }
        const t = (m.id && data.comments?.[m.id]) || {};
        const c = { ref: m.ref, id: m.id, status: t.status ?? 'open', posts: t.posts ?? [], quote: plain(m.text), anchored: true, start: m.start };
        seen.set(m.ref, c);
        comments.push(c);
    }
    for (const [id, t] of Object.entries(data.comments ?? {})) {
        if (!seen.has(id)) comments.push({ ref: id, id, status: t.status ?? 'open', posts: t.posts ?? [], quote: t.quote ?? '', anchored: false, start: Infinity });
    }
    const suggestions = [];
    const sseen = new Map();
    for (const m of marks) {
        if (m.type === 'comment') continue;
        let s = sseen.get(m.ref);
        if (!s) {
            const info = (m.id && data.suggestions?.[m.id]) || {};
            s = { ref: m.ref, id: m.id, author: info.author ?? '', time: info.time ?? '', deleted: '', inserted: '', start: m.start, parent: m.parent ?? null };
            sseen.set(m.ref, s);
            suggestions.push(s);
        }
        const shown = withoutColors(m.text);
        if (m.type === 'delete') s.deleted += (s.deleted ? ' … ' : '') + shown;
        else s.inserted += (s.inserted ? ' … ' : '') + shown;
    }
    return { comments, suggestions };
}

const TOKEN_RE = /\{\+\+|\+\+\}|\{--|--\}|\{==|==\}/g;
const TAGS = { insert: ['ins', 'rv-ins'], delete: ['del', 'rv-del'], comment: ['mark', 'rv-anchor'] };
const OPENERS = { '{++': 'insert', '{--': 'delete', '{==': 'comment' };
const CLOSERS = { '++}': 'insert', '--}': 'delete', '==}': 'comment' };
const BLOCK_TAG = /^<\/?(p|li|h[1-6]|td|th|div|ul|ol|blockquote|table|tr|br)\b/i;
const escAttr = (s) => s.replace(/&/g, '&amp;').replace(/"/g, '&quot;');

/**
 * Turns markers left in rendered HTML into elements: <ins class="rv-ins">,
 * <del class="rv-del">, <mark class="rv-anchor"> (plus "rv-resolved" for a
 * resolved thread), with data-rv="<id>" when the marker has one. Text inside
 * <code> and <pre> is left alone, and so are markers that do not pair up.
 */
export function renderHtml(html, data = {}) {
    if (!/\{\+\+|\{--|\{==/.test(html)) return html;
    const parts = []; // strings, or {open|close: kind, text}
    const stack = [];
    let code = 0;
    const re = /<[^>]*>|[^<]+/g;
    let m;
    while ((m = re.exec(html))) {
        const seg = m[0];
        if (seg[0] === '<') {
            if (BLOCK_TAG.test(seg)) stack.length = 0; // markers never span blocks
            if (/^<(code|pre)\b/i.test(seg)) ++code;
            else if (/^<\/(code|pre)>/i.test(seg)) code = Math.max(0, code - 1);
            parts.push(seg);
            continue;
        }
        if (code) {
            parts.push(seg);
            continue;
        }
        let at = 0;
        TOKEN_RE.lastIndex = 0;
        let t;
        while ((t = TOKEN_RE.exec(seg))) {
            const tok = t[0];
            if (seg.slice(at, t.index).includes('\n')) stack.length = 0; // nor lines
            if (t.index > at) parts.push(seg.slice(at, t.index));
            at = t.index + tok.length;
            if (OPENERS[tok]) {
                const p = { open: OPENERS[tok], text: tok };
                parts.push(p);
                stack.push(p);
                continue;
            }
            const kind = CLOSERS[tok];
            const top = stack[stack.length - 1];
            if (!top || top.open !== kind) {
                parts.push(tok);
                continue;
            }
            stack.pop();
            const id = ID_RE.exec(seg.slice(at));
            if (id) {
                top.id = id[1];
                at += id[0].length;
                TOKEN_RE.lastIndex = at;
            }
            top.closed = true;
            parts.push({ close: kind });
        }
        if (at < seg.length) parts.push(seg.slice(at));
    }
    const resolved = (id) => data.comments?.[id]?.status === 'resolved';
    return parts.map((p) => {
        if (typeof p === 'string') return p;
        if (p.open) {
            if (!p.closed) return p.text;
            const [tag, cls] = TAGS[p.open];
            const extra = p.open === 'comment' && p.id && resolved(p.id) ? ' rv-resolved' : '';
            return `<${tag} class="${cls}${extra}"${p.id ? ` data-rv="${escAttr(p.id)}"` : ''}>`;
        }
        return `</${TAGS[p.close][0]}>`;
    }).join('');
}

// ---------------------------------------------------------------------------
// Suggesting mode (docs/review.md): an edit made while suggesting becomes
// suggestion markers instead of changing the text.

const CURSOR = '';

/**
 * Makes the edit "replace text[from, to) with insert" as a suggestion by
 * `author`. Deleted text is wrapped in a deletion marker (text already
 * suggested for deletion, and marker syntax, are left alone); deleting the
 * author's own suggested insertion really deletes it. Inserted text goes into
 * the author's insertion marker at that point, or a new one. Line breaks and
 * code are edited directly (they cannot be suggestions). Adjacent markers of
 * the author's of the same kind merge.
 * opts: {author, time, id (for a new marker), dir: 'backward'|'forward'}.
 * Returns {text, cursor} (cursor: where the caret goes), or null for no change.
 */
export function suggestEdit(text, from, to, insert, opts) {
    const { body, data } = split(text, true);
    if (from > to) [from, to] = [to, from];
    to = Math.min(to, body.length);
    from = Math.min(from, to);
    const author = opts.author ?? '';
    const id = opts.id;
    if (!VALID_ID.test(id ?? '')) return null;
    if (insert && insert.includes('\n')) {
        // Line by line: line breaks are typed directly, never inside a marker.
        const parts = insert.replace(/\r/g, '').split('\n');
        let t = text;
        let cur = from;
        // A replaced selection: the break after it.
        const dir = opts.dir === 'forward' || (!parts[0] && from !== to) ? 'forward' : opts.dir;
        const r0 = suggestEdit(text, from, to, parts[0], { ...opts, dir });
        if (r0) ({ text: t, cursor: cur } = r0);
        for (let i = 1; i < parts.length; ++i) {
            const s = split(t, true);
            const br = lineBreakAt(s.body, cur);
            t = join(br.text.slice(0, br.at) + '\n' + br.text.slice(br.at), s.data, true);
            cur = br.at + 1;
            if (parts[i]) {
                const ri = suggestEdit(t, cur, cur, parts[i], opts);
                if (ri) ({ text: t, cursor: cur } = ri);
            }
        }
        return { text: t, cursor: cur };
    }
    const marks = parseMarks(body);
    const colors = colorMarks(body);
    /** The coloured span whose tags p is in. */
    const tagged = (p) => colors.find((m) => (p >= m.start && p < m.from) || (p >= m.to && p < m.end));
    const own = (m) => m.type !== 'comment' && m.id && (data.suggestions?.[m.id]?.author ?? '') === author;
    const ls = lines(body);
    const lineOf = (p) => ls.find((l) => p >= l.start && p <= l.end);
    const inCode = (p) => {
        const l = lineOf(p);
        if (!l) return false;
        if (l.code) return true;
        // (All of the code goes: then the marks go around it.)
        for (const [a, b] of scanLine(l.text).code) if (p > l.start + a && p < l.start + b) return from > l.start + a || to < l.start + b;
        return false;
    };
    const suggestionAtPos = (p) => marks.find((m) => m.type !== 'comment' && p >= m.start && p < m.end);
    // What to do with each deleted character.
    const kind = (p) => {
        const ch = body[p];
        if (ch === '\n' || ch === '\r') return 'keep';
        const m = suggestionAtPos(p);
        if (tagged(p)) return 'keep';
        if (m) {
            if (p < m.from || p >= m.to) return 'keep'; // syntax
            if (m.type === 'insert' && own(m)) return 'drop';
            return 'keep';
        }
        const c = marks.find((x) => x.type === 'comment' && p >= x.start && p < x.end);
        if (c && (p < c.from || p >= c.to)) return 'keep';
        if (inCode(p)) return 'drop';
        return 'wrap';
    };
    // One character deleted next to a marker or text already suggested for
    // deletion: skip over it to the next character that can be deleted.
    if (!insert && to - from === 1) {
        for (let guard = 0; guard < 200 && kind(from) === 'keep' && body[from] !== '\n' && body[from] !== '\r'; ++guard) {
            const sugg = suggestionAtPos(from);
            const m = (sugg?.type === 'insert' && own(sugg) ? tagged(from) : null) ?? sugg ?? tagged(from) ?? marks.find((x) => x.type === 'comment' && from >= x.start && from < x.end);
            if (!m) break;
            const around = m.type === 'comment' || m.type === 'color'; // what is in it can be deleted
            if (opts.dir === 'forward') {
                // past the end of the marker (or of the comment syntax we are in)
                const stop = around ? (from < m.from ? m.from : m.end) : m.end;
                if (stop >= body.length || body[stop] === '\n') return null;
                from = stop;
            } else {
                const stop = around ? (from >= m.to ? m.to : m.start) : m.start;
                if (stop <= 0 || body[stop - 1] === '\n') return null;
                from = stop - 1;
            }
            to = from + 1;
        }
    }
    const edits = []; // {start, end, text}
    let p = from;
    while (p < to) {
        const k = kind(p);
        let q = p + 1;
        while (q < to && kind(q) === k && body[q] !== '\n') ++q;
        if (k === 'drop') {
            // All of an insertion's text: the marker goes too.
            const m = suggestionAtPos(p);
            if (m && m.type === 'insert' && p === m.from && q === m.to) edits.push({ start: m.start, end: m.end, text: '' });
            else edits.push({ start: p, end: q, text: '' });
        }
        else if (k === 'wrap') edits.push({ start: p, end: q, text: `{--${body.slice(p, q)}--}{#${id}}`, wrap: true });
        p = q;
    }
    // Where the insertion goes: after the deleted text (a replacement), else at from.
    let at = edits.some((e) => e.wrap) || from === to ? (from === to ? from : to) : from;
    let insertEdit = null;
    if (insert) {
        const tag = colors.find((x) => (at > x.start && at < x.from) || (at > x.to && at < x.end));
        if (tag) at = at < tag.from ? tag.from : tag.end;
        const m = marks.find((x) => x.type !== 'comment' && at > x.start && at < x.end) ?? marks.find((x) => x.type === 'insert' && own(x) && at === x.end);
        let mode = 'new';
        if (m && m.type === 'insert' && own(m) && at >= m.from && at <= m.to) mode = 'inside';
        else if (m && m.type === 'insert' && own(m) && at === m.end) {
            mode = 'inside';
            at = m.to;
        } else if (m) at = m.end; // inside someone's marker or syntax: after it
        // Replacing all of an insertion's text: the marker stays, for the new text.
        const all = mode === 'inside' && edits.find((e) => !e.text && e.start === m.start && e.end === m.end);
        if (all) {
            all.start = m.from;
            all.end = m.to;
            at = m.from;
        }
        if (inCode(at)) mode = 'direct';
        const parts = insert.replace(/\r/g, '').split('\n').map((s) => s.replace(/\+\+\}/g, '++\\}'));
        const wrapPart = (s, first) => (!s ? '' : mode === 'direct' || (mode === 'inside' && first) ? s : `{++${s}++}{#${id}}`);
        let t = '';
        parts.forEach((s, i) => {
            if (i > 0) t += '\n';
            t += wrapPart(s, i === 0);
            if (i === parts.length - 1) {
                // The caret: after the last typed character, inside its marker.
                const w = wrapPart(s, i === 0);
                if (w.endsWith(`++}{#${id}}`)) t = t.slice(0, t.length - `++}{#${id}}`.length) + CURSOR + `++}{#${id}}`;
                else t += CURSOR;
            }
        });
        insertEdit = { start: at, end: at, text: t };
    }
    if (!edits.length && !insertEdit) return null;
    if (!insertEdit) {
        // Caret: before the deleted text going backwards, after it going forwards.
        const pos = opts.dir === 'forward' ? to : from;
        const e = edits.find((x) => x.start <= pos && pos <= x.end && (x.start < pos || x.end > pos || x.start === pos));
        if (e && opts.dir === 'forward' && pos >= e.end) e.text += CURSOR;
        else if (e && (pos <= e.start || e.text === '')) e.text = opts.dir === 'forward' && e.text === '' && pos === e.end ? CURSOR : CURSOR + e.text;
        else if (e) e.text = opts.dir === 'forward' ? e.text + CURSOR : CURSOR + e.text;
        else edits.push({ start: pos, end: pos, text: CURSOR });
    } else {
        edits.push(insertEdit);
    }
    // Apply, later first: a deletion before what is inserted where it starts.
    edits.sort((a, b) => b.start - a.start || b.end - a.end);
    let out = body;
    for (const e of edits) out = out.slice(0, e.start) + e.text + out.slice(e.end);
    if (colors.length) out = tidied(out);
    let d = data;
    if (out.includes(`{#${id}}`) && !d.suggestions?.[id]) d = { ...d, suggestions: { ...d.suggestions, [id]: { author, time: opts.time ?? now() } } };
    out = mergeOwn(out, d, author, id);
    const cursor = out.indexOf(CURSOR);
    out = out.replace(CURSOR, '');
    const result = join(out, d, true);
    return { text: result, cursor: cursor < 0 ? from : cursor };
}

/** Without the coloured spans, and the insertions around them, that have nothing in them now (but the caret, which stays). */
function tidied(text) {
    for (;;) {
        const out = text.replace(new RegExp(`<span[^<>]*>(${CURSOR}?)</span[ \\t]*>`, 'gi'), (all, caret) => (tagAt(all, 0) ? caret : all))
            .replace(new RegExp(`\\{\\+\\+(${CURSOR}?)\\+\\+\\}(?:\\{#[A-Za-z0-9_-]{1,64}\\})?`, 'g'), '$1');
        if (out === text) return out;
        text = out;
    }
}

/**
 * Where a line break typed at pos goes so that no marker spans it (markers are
 * one line): a marker it falls inside is closed before it and reopened after
 * it with the same id; at the edge of a marker's text or in its syntax, the
 * break moves outside the marker. Returns {text, at}.
 */
export function lineBreakAt(body, pos) {
    const { text, at } = splitAt(body, pos);
    return { text, at };
}

/** lineBreakAt, with how much is reopened after the break. */
function splitAt(body, pos) {
    let t = body;
    let opened = 0;
    pos = Math.max(0, Math.min(pos, t.length));
    for (let guard = 0; guard < 20; ++guard) {
        // The innermost marker around pos (a suggestion inside an anchor first).
        let m = null;
        for (const x of editMarks(t)) {
            if (x.start < pos && pos < x.end && (!m || x.end - x.start < m.end - m.start)) m = x;
        }
        if (!m) break;
        if (pos <= m.from) pos = m.start;
        else if (pos >= m.to) pos = m.end;
        else {
            const close = t.slice(m.to, m.end);
            t = t.slice(0, pos) + close + t.slice(m.start, m.from) + t.slice(pos);
            pos += close.length;
            opened += m.from - m.start;
        }
    }
    return { text: t, at: pos, opened };
}

/** Merges adjacent markers of the same kind by the same author (the later one into the earlier). */
function mergeOwn(body, data, author, newId) {
    // A suggestion already sent to a Google Doc can grow (the sync sends it again,
    // docs/gdocs.md), but two that are both in the Doc stay apart.
    const ownId = (m) => m.id && (data.suggestions?.[m.id]?.author ?? '') === author;
    const linked = (m) => Boolean(data.suggestions?.[m.id]?.google?.length);
    for (let guard = 0; guard < 1000; ++guard) {
        const ms = parseMarks(body.replace(CURSOR, '')).length ? scanWithCursor(body) : [];
        let done = true;
        for (let i = 0; i + 1 < ms.length; ++i) {
            const a = ms[i];
            const b = ms[i + 1];
            if (a.type === 'comment' || a.type !== b.type || a.end !== b.start || !ownId(a) || !ownId(b) || a.parent !== b.parent || (linked(a) && linked(b))) continue;
            // The linked one, else the one that was there first.
            const keep = linked(a) ? a.id : linked(b) ? b.id : a.id === newId ? b.id : a.id;
            const [open, close] = a.type === 'insert' ? ['{++', '++}'] : ['{--', '--}'];
            body = body.slice(0, a.start) + open + body.slice(a.from, a.to) + body.slice(b.from, b.to) + close + `{#${keep}}` + body.slice(b.end);
            done = false;
            break;
        }
        if (done) break;
    }
    return body;
}

/** parseMarks, treating the caret placeholder as ordinary text. */
function scanWithCursor(body) {
    return parseMarks(body).filter((m) => m.type !== 'comment');
}

/**
 * Editing mode, with marker syntax hidden: the edit "replace [from, to) with
 * insert" made to the text people see (docs/review.md, "Editing around
 * markers"). Marker syntax is never cut in part. A marker whose text is all
 * deleted goes as a whole; a deletion that only touches syntax deletes the
 * next character people see in `dir` instead ('backward' or 'forward').
 * Typing next to a marker's text goes into it; typing in its syntax goes before
 * or after the marker. Line breaks never split a marker (lineBreakAt).
 * Returns {text, cursor}, or null when the edit is outside the note's body.
 */
export function directEdit(text, from, to, insert, dir = 'backward') {
    const { body, data } = split(text, true);
    if (from > to) [from, to] = [to, from];
    if (to > body.length) return null;
    const marks = editMarks(body);
    const syntaxOf = (p) => marks.find((m) => (p >= m.start && p < m.from) || (p >= m.to && p < m.end)) ?? null;
    if (insert && from < to) {
        // Only syntax selected: nothing people see is replaced.
        let seen = false;
        for (let p = from; p < to && !seen; ++p) seen = !syntaxOf(p);
        if (!seen) from = to = dir === 'forward' ? to : from;
    }
    if (insert.includes('\n')) {
        const parts = insert.replace(/\r/g, '').split('\n');
        // ("  \n" is a line break only when the blanks are the last of their line: after what is closed there.)
        const blanks = parts.map((p, i) => (i < parts.length - 1 ? / *$/.exec(p)[0] : ''));
        const typed = parts.map((p, i) => p.slice(0, p.length - blanks[i].length));
        let r = directEdit(text, from, to, typed[0], dir);
        for (let i = 1; i < parts.length; ++i) {
            const s = split(r.text, true);
            // A break inside markers' text reopens them on the next line: go on in there.
            const br = splitAt(s.body, r.cursor);
            const t = join(br.text.slice(0, br.at) + blanks[i - 1] + '\n' + br.text.slice(br.at), s.data, true);
            const next = br.at + blanks[i - 1].length + 1 + br.opened;
            r = typed[i] ? directEdit(t, next, next, typed[i], dir) : { text: t, cursor: next };
            if (!r) return null;
        }
        return r;
    }
    if (from === to) {
        // Typing: out of any syntax (the innermost marker decides).
        let pos = from;
        for (let guard = 0; guard < 10; ++guard) {
            const m = marks.filter((x) => (pos > x.start && pos < x.from) || (pos > x.to && pos < x.end))
                .sort((a, b) => (a.end - a.start) - (b.end - b.start))[0];
            if (!m) break;
            pos = pos < m.from ? m.from : m.end;
        }
        return { text: join(body.slice(0, pos) + insert + body.slice(pos), data, true), cursor: pos + insert.length };
    }
    const del = new Set();
    for (let p = from; p < to; ++p) if (!syntaxOf(p)) del.add(p);
    if (!del.size) {
        // Only syntax: the next character people see.
        let p = dir === 'forward' ? to : from - 1;
        while (p >= 0 && p < body.length && syntaxOf(p)) p += dir === 'forward' ? 1 : -1;
        if (p < 0 || p >= body.length) return { text, cursor: dir === 'forward' ? to : from };
        del.add(p);
    }
    // Markers left with no text go as a whole (inner ones first: their syntax is an anchor's text).
    for (const m of [...marks].sort((a, b) => (a.end - a.start) - (b.end - b.start))) {
        let empty = true;
        for (let p = m.from; p < m.to && empty; ++p) if (!del.has(p)) empty = false;
        if (!empty) continue;
        // (What is typed over all of a coloured text has its colour.)
        if (insert && m.type === 'color' && from >= m.start && to <= m.end) continue;
        for (let p = m.start; p < m.end; ++p) del.add(p);
    }
    // The insertion goes where the first deleted character was.
    const first = Math.min(...del);
    let out = '';
    let cursor = 0;
    for (let p = 0; p <= body.length; ++p) {
        if (p === first) {
            out += insert;
            cursor = out.length;
        }
        if (p < body.length && !del.has(p)) out += body[p];
    }
    return { text: join(out, data, true), cursor };
}
