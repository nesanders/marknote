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

/** A suggestion marker (insert/delete) starting at i of s, or null. */
function suggestionAt(s, i) {
    const k = KINDS[s.slice(i, i + 3)];
    if (!k || k[0] === 'comment') return null;
    const close = s.indexOf(k[1], i + 3);
    if (close < 0 || close === i + 3) return null;
    return finish(s, { type: k[0], start: i, from: i + 3, to: close }, close + 3);
}

/** A comment anchor starting at i of s (it may hold whole suggestion markers), or null. */
function commentAt(s, i) {
    if (s.slice(i, i + 3) !== '{==') return null;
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
        const sm = suggestionAt(s, k);
        if (sm) {
            children.push(sm);
            k = sm.end;
            continue;
        }
        ++k;
    }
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
            const m = commentAt(s, i) ?? suggestionAt(s, i);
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

/** The text with markers taken out: insertions and anchors keep their text, deletions too (the text as it reads with both). */
export function plain(s) {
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
    for (let i = ls.length - 1; i >= 0; --i) {
        if (ls[i].code) continue;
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

/** {body, data}: the text without its review data line (trailing blank lines before it dropped too). */
export function split(text) {
    const { data, line } = readData(text);
    if (line < 0) return { body: text, data };
    const raw = text.split('\n');
    const after = raw.slice(line + 1);
    if (after.every((l) => !l.replace(/\r$/, '').trim())) {
        const before = raw.slice(0, line);
        while (before.length && !before[before.length - 1].replace(/\r$/, '')) before.pop();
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

/** The text with its review data set (or removed, when there is none left). Suggestions without markers are dropped. */
export function join(body, data) {
    const marks = parseMarks(body);
    const d = { ...data };
    if (d.suggestions) {
        const used = new Set(marks.filter((m) => m.type !== 'comment' && m.id).map((m) => m.id));
        d.suggestions = Object.fromEntries(Object.entries(d.suggestions).filter(([id]) => used.has(id)));
    }
    for (const k of ['comments', 'suggestions']) if (k in d && isEmpty(d[k])) delete d[k];
    if (isEmpty(d)) return body;
    const eol = body.includes('\r\n') ? '\r\n' : '\n';
    const b = body.replace(/(\r?\n)+$/, '');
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
    return body.slice(0, from) + (old ? `{--${old}--}${tag}` : '') + (insert ? `{++${insert}++}${tag}` : '') + body.slice(to);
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
        if (m.type === 'delete') s.deleted += (s.deleted ? ' … ' : '') + m.text;
        else s.inserted += (s.inserted ? ' … ' : '') + m.text;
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
