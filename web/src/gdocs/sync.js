// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Publishing a note as a Google Doc and syncing the two (docs/gdocs.md): text
// both ways (three-way merge on committed text), suggestions and comment
// threads both ways. `api` is the Docs API: {create(title), get(docId),
// batchUpdate(docId, requests, writeControl)} (./docsapi.js, or the fake).

import * as Review from '../review.js';
import { project, committed } from './project.js';
import { readDoc, suggestionsOf, docIndexOf } from './docmodel.js';
import { diff, theirsOnto, patch } from './diff.js';
import { mergeReviewData } from '../merge.js';

const MONO = { fontFamily: 'Roboto Mono', weight: 400 };
const PRESETS = { bullet: 'BULLET_DISC_CIRCLE_SQUARE', number: 'NUMBERED_DECIMAL_ALPHA_ROMAN', check: 'BULLET_CHECKBOX' };
const RESET_FIELDS = 'bold,italic,strikethrough,link,weightedFontFamily';
export const MISSING = 'The linked Google Doc was not found: it may have been deleted, or you no longer have access to it. Use Stop syncing to unlink this note (it keeps its text).';

/** A note id for a Google id: "g" and the id when it fits the marker id rules. */
function idFor(googleId, prefix, taken) {
    let id = 'g' + String(googleId).replace(/[^A-Za-z0-9_-]/g, '_');
    if (id.length > 64) id = id.slice(0, 64);
    while (taken(id)) id = Review.newId(prefix);
    return id;
}

/** Whether an error is about this request (not reaching Google at all). */
// A 403 only counts when it is about this request (not the author); any
// other 403 (the Docs API not enabled, no access) must stop the sync and show.
const requestError = (e) => e && (e.status === 400 || e.status === 404 || /Invalid requests|not found|not the author/i.test(e.message));

/** Creates the Doc for a note and links it; then syncs. Returns syncNote's result. */
export async function publish(text, title, api, opts = {}) {
    const { body, data } = Review.split(text);
    if (data.google?.docId) return syncNote(text, api, opts);
    const created = await api.create(title || 'Untitled');
    const doc = readDoc(await api.get(created.documentId));
    const linked = Review.join(body, { ...data, google: { base: doc.committed, docId: created.documentId, revision: doc.revisionId } });
    return syncNote(linked, api, { ...opts, publishing: true });
}

/** Removes the link (the Doc stays). */
export function unlink(text) {
    const { body, data } = Review.split(text);
    const d = { ...data };
    delete d.google;
    for (const k of ['comments', 'suggestions']) {
        if (!d[k]) continue;
        d[k] = Object.fromEntries(Object.entries(d[k]).map(([id, v]) => {
            const c = { ...v };
            delete c.google;
            delete c.gstatus;
            if (c.posts) c.posts = c.posts.map((p) => {
                const q = { ...p };
                delete q.google;
                return q;
            });
            return [id, c];
        }));
    }
    return Review.join(body, d);
}

/** The link of a note, or null. */
export function linkOf(text) {
    const g = Review.readData(text).data.google;
    return g && typeof g === 'object' && g.docId ? g : null;
}

export const docUrl = (docId) => `https://docs.google.com/document/d/${encodeURIComponent(docId)}/edit`;

/**
 * One sync of a linked note with its Doc. Returns {text, status: 'synced' |
 * 'pending', noteChanged, docChanged}. Throws on network/auth errors (the
 * note is then unchanged).
 */
export async function syncNote(text, api, opts = {}) {
    const now = opts.now ?? Review.now;
    let { body, data } = Review.split(text);
    const link = data.google;
    if (!link?.docId) return { text, status: 'unlinked', noteChanged: false, docChanged: false };
    const docId = link.docId;
    let docChanged = false;
    const fetch = async () => {
        try {
            return readDoc(await api.get(docId));
        } catch (e) {
            if (e?.status === 404) throw Object.assign(new Error(MISSING), { status: 404 });
            throw e;
        }
    };
    let doc = await fetch();

    // 1. The outbox.
    const outbox = link.outbox ?? [];
    if (outbox.length) {
        for (const e of outbox) {
            const ids = Array.isArray(e.google) ? e.google : [e.google];
            for (const gid of ids) {
                const req = e.type === 'accept' ? { acceptSuggestion: { suggestionId: gid } }
                    : e.type === 'reject' ? { rejectSuggestion: { suggestionId: gid } }
                        : e.type === 'deleteComment' ? { deleteComment: { commentId: gid } } : null;
                if (!req) continue;
                try {
                    await api.batchUpdate(docId, [req]);
                    docChanged = true;
                } catch (err) {
                    // Deleting someone else's thread: any 403 (however Google words it)
                    // falls back to resolving; a 403 from the resolve then fails the sync.
                    if (!requestError(err) && !(e.type === 'deleteComment' && err.status === 403)) throw err;
                    if (e.type === 'deleteComment') {
                        // Only the author may delete a thread: resolve it instead.
                        try {
                            await api.batchUpdate(docId, [{ addCommentReply: { commentId: gid, post: { commentAction: 'RESOLVE' } } }]);
                            docChanged = true;
                        } catch (err2) {
                            if (!requestError(err2)) throw err2;
                        }
                    }
                }
            }
        }
        data = { ...data, google: { ...data.google, outbox: [] } };
        doc = await fetch();
    }

    // 2. Linked suggestions resolved in the Doc.
    let inDoc = suggestionsOf(doc);
    for (const [id, s] of Object.entries(data.suggestions ?? {})) {
        const gids = s.google ?? [];
        if (!gids.length || gids.some((g) => inDoc.has(g))) continue;
        const accepted = gids.some((g) => doc.threads.get(g)?.status === 'ACCEPTED');
        const t = Review.apply(Review.join(body, data), { type: accepted ? 'accept' : 'reject', id, quiet: true });
        if (t !== null) ({ body, data } = Review.split(t));
    }

    // 3. Text: merge on committed text.
    const base = data.google.base ?? doc.committed;
    let p = project(body);
    let pc = committed(p);
    const theirs = theirsOnto(base, pc.text, doc.committed);
    if (theirs.length) {
        body = noteEdits(body, p, pc, theirs);
        p = project(body);
        pc = committed(p);
    }
    // Never the Doc's last newline: Google refuses to delete it (both texts end with one).
    const ours = diff(doc.committed.slice(0, -1), pc.text.slice(0, -1));
    let pushed = false;
    if (ours.length) {
        await api.batchUpdate(docId, textRequests(doc, ours), { targetRevisionId: doc.revisionId });
        docChanged = true;
        pushed = true;
        doc = await fetch();
    }
    const touched = opts.publishing ? null : touchedParas(p, pc, ours);
    if (ours.length || opts.publishing) {
        const reqs = styleRequests(doc, p, pc, touched);
        if (reqs.length) {
            await api.batchUpdate(docId, reqs);
            docChanged = true;
            doc = await fetch();
        }
    }
    if (doc.committed !== pc.text) {
        // Someone typed in the Doc meanwhile: the next sync finishes.
        return finish('pending');
    }

    // 4. Suggestions.
    inDoc = suggestionsOf(doc);
    // A linked suggestion changed on one side since the last sync (typing on in
    // a suggested insertion, say): the other side's copy is replaced.
    p = project(body);
    let replaced = false;
    for (const [id, entry] of Object.entries(data.suggestions ?? {})) {
        const gids = entry.google ?? [];
        if (!gids.length || !gids.every((g) => inDoc.has(g))) continue;
        const mine = noteSig(p, id);
        if (mine === null) continue;
        const theirs = docSig(inDoc, gids);
        if (mine === theirs) {
            if (entry.sig !== mine) data = { ...data, suggestions: { ...data.suggestions, [id]: { ...entry, sig: mine } } };
            continue;
        }
        if (entry.sig !== undefined && theirs !== entry.sig) {
            // Changed in the Doc: drop the note's copy; it comes back below, as the Doc has it.
            const t = Review.apply(Review.join(body, data), { type: 'reject', id, quiet: true });
            if (t !== null) {
                ({ body, data } = Review.split(t));
                p = project(body);
            }
            continue;
        }
        // Changed in the note: withdraw the Doc's copy; the note's is sent below.
        for (const gid of gids) {
            try {
                await api.batchUpdate(docId, [{ rejectSuggestion: { suggestionId: gid } }]);
            } catch (err) {
                if (!requestError(err)) throw err;
            }
        }
        const rest = { ...entry, google: [] };
        delete rest.sig;
        data = { ...data, suggestions: { ...data.suggestions, [id]: rest } };
        replaced = true;
    }
    if (replaced) {
        docChanged = true;
        doc = await fetch();
        inDoc = suggestionsOf(doc);
    }
    const linkedG = new Set(Object.values(data.suggestions ?? {}).flatMap((s) => s.google ?? []));
    const taken = (id) => Boolean(data.suggestions?.[id] || data.comments?.[id]) || Review.parseMarks(body).some((m) => m.id === id);
    for (const [gid, s] of inDoc) {
        if (linkedG.has(gid)) continue;
        const thread = doc.threads.get(gid) ?? {};
        if (thread.status && thread.status !== 'OPEN') continue;
        const id = idFor(gid, 's', taken);
        const nb = pullSuggestion(body, s, id);
        if (nb === null) continue;
        body = nb;
        data = { ...data, suggestions: { ...data.suggestions, [id]: { author: thread.author || 'Google Docs', google: [gid], time: thread.time || now() } } };
    }
    p = project(body);
    pc = committed(p);
    for (const id of new Set(p.sugg.filter((s) => s && !s.id.startsWith('@')).map((s) => s.id))) {
        const entry = data.suggestions?.[id];
        if (entry?.google?.length) continue;
        const reqs = suggestionRequests(doc, p, pc, id);
        if (!reqs.length) continue;
        const r = await api.batchUpdate(docId, reqs, { writeMode: 'SUGGEST' });
        docChanged = true;
        const gids = (r.suggestionResponses ?? []).flatMap((x) => x.createdSuggestionIds ?? []);
        data = { ...data, suggestions: { ...data.suggestions, [id]: { ...(entry ?? { author: '', time: now() }), google: gids } } };
        doc = await fetch();
    }

    // What each linked suggestion is now, on both sides (to tell later which side changed it).
    p = project(body);
    inDoc = suggestionsOf(doc);
    for (const [id, entry] of Object.entries(data.suggestions ?? {})) {
        const gids = entry.google ?? [];
        if (!gids.length || !gids.every((g) => inDoc.has(g))) continue;
        const mine = noteSig(p, id);
        if (mine !== null && mine === docSig(inDoc, gids) && entry.sig !== mine) {
            data = { ...data, suggestions: { ...data.suggestions, [id]: { ...entry, sig: mine } } };
        }
    }

    // 5. Comment threads.
    const docThreads = new Map(doc.comments.map((c) => [c.id, c]));
    const comments = { ...data.comments };
    const linkedC = new Set();
    for (const [id, t] of Object.entries(comments)) {
        if (!t.google) continue;
        linkedC.add(t.google);
        const g = docThreads.get(t.google);
        if (!g) {
            // Deleted in the Doc.
            const nt = Review.apply(Review.join(body, { ...data, comments }), { type: 'deleteComment', id, quiet: true });
            if (nt !== null) {
                const s = Review.split(nt);
                body = s.body;
                delete comments[id];
            }
            continue;
        }
        let thread = { ...t, posts: [...(t.posts ?? [])] };
        const known = new Set(thread.posts.map((x) => x.google).filter(Boolean));
        for (const gp of g.posts) {
            if (known.has(gp.id) || gp.deleted || (!gp.text && gp.action)) continue;
            thread.posts.push({ author: gp.author, google: gp.id, text: gp.text, time: gp.time });
        }
        for (let i = 0; i < thread.posts.length; ++i) {
            const post = thread.posts[i];
            if (post.google || i === 0) continue;
            const r = await api.batchUpdate(docId, [{ addCommentReply: { commentId: t.google, post: { content: post.text } } }]);
            docChanged = true;
            thread.posts[i] = { ...post, google: r.replies?.[0]?.addCommentReply?.post?.postId ?? '' };
        }
        const gstatus = thread.gstatus ?? g.status;
        if (thread.status !== gstatus) {
            await api.batchUpdate(docId, [{ addCommentReply: { commentId: t.google, post: { commentAction: thread.status === 'resolved' ? 'RESOLVE' : 'REOPEN' } } }]);
            docChanged = true;
            thread = { ...thread, gstatus: thread.status };
        } else if (g.status !== gstatus) {
            thread = { ...thread, status: g.status, gstatus: g.status };
        } else {
            thread = { ...thread, gstatus };
        }
        // The Doc's order; posts it does not list yet (just sent) last.
        const order = new Map(g.posts.map((x, i) => [x.id, i]));
        const rank = (x) => order.get(x.google) ?? Infinity;
        thread.posts = thread.posts.map((x, i) => [x, i]).sort((a, b) => rank(a[0]) - rank(b[0]) || a[1] - b[1]).map(([x]) => x);
        comments[id] = thread;
    }
    // New in the Doc.
    for (const g of doc.comments) {
        if (linkedC.has(g.id)) continue;
        const id = idFor(g.id, 'c', (x) => Boolean(comments[x] || data.suggestions?.[x]) || Review.parseMarks(body).some((m) => m.id === x));
        body = pullAnchor(body, doc, g, id);
        comments[id] = {
            google: g.id,
            gstatus: g.status,
            posts: g.posts.filter((x) => !x.deleted && (x.text || !x.action)).map((x) => ({ author: x.author, google: x.id, text: x.text, time: x.time })),
            quote: g.quote,
            status: g.status,
        };
    }
    // New in the note.
    p = project(body);
    pc = committed(p);
    for (const [id, t] of Object.entries(comments)) {
        if (t.google || !t.posts?.length) continue;
        const range = anchorRange(doc, p, pc, id);
        if (!range) continue;
        const r = await api.batchUpdate(docId, [{ insertComment: { content: t.posts[0].text, range } }]);
        docChanged = true;
        const ct = r.replies?.[0]?.insertComment?.commentThread ?? {};
        const posts = [{ ...t.posts[0], google: ct.headPost?.postId ?? '' }];
        for (const post of t.posts.slice(1)) {
            const rr = await api.batchUpdate(docId, [{ addCommentReply: { commentId: ct.commentId, post: { content: post.text } } }]);
            posts.push({ ...post, google: rr.replies?.[0]?.addCommentReply?.post?.postId ?? '' });
        }
        if (t.status === 'resolved') await api.batchUpdate(docId, [{ addCommentReply: { commentId: ct.commentId, post: { commentAction: 'RESOLVE' } } }]);
        comments[id] = { ...t, google: ct.commentId, gstatus: t.status, posts };
    }
    data = { ...data, comments };
    if (docChanged) doc = await fetch();
    return finish('synced');

    function finish(status) {
        const g = { ...data.google, revision: doc.revisionId, synced: now() };
        // Synced: the Doc and the note agree, so that is the base. Pending: our edits went
        // to the Doc but it differs from the note (someone typed there meanwhile): the base
        // is what we sent, so the next sync takes only the other edits and does not read our
        // own pushed text as theirs (which doubled it).
        if (status === 'synced') g.base = doc.committed;
        else if (pushed) g.base = pc.text;
        const out = Review.join(body, { ...data, google: g });
        return { text: out, status, noteChanged: stripSynced(out) !== stripSynced(text), docChanged };
    }
}

/**
 * A sync result for a note that changed while the sync ran: `input` is the text
 * the sync started from, `result` what it made of it and `current` the note now.
 * Returns the result's changes (the Doc's edits, the new link state) on top of
 * the current text, so nothing typed meanwhile is lost and the result is never
 * thrown away: its base would then be stale and the next sync would read our
 * own pushed edits as the Doc's, doubling them.
 */
export function rebaseResult(input, result, current) {
    if (current === input) return result;
    const [i, r, c] = [input, result, current].map((x) => Review.split(x));
    const body = i.body === r.body ? c.body : patch(c.body, theirsOnto(i.body, c.body, r.body));
    return Review.join(body, mergeReviewData(i.data, c.data, r.data));
}

/**
 * A suggestion's content, comparable between the note and the Doc: its
 * inserted texts (line breaks as spaces) and how many characters it deletes.
 */
function sigOf(inserts, deleted) {
    return JSON.stringify([inserts.map((t) => t.replace(/[\n\u000b]/g, ' ').replace(/\uFFFC/g, '')), deleted]);
}

/** The note's side of sigOf for suggestion id (null when the note has no markers for it). */
function noteSig(p, id) {
    const inserts = [];
    let deleted = 0;
    let found = false;
    let prev = null;
    for (let i = 0; i < p.text.length; ++i) {
        const s = p.sugg[i];
        if (!s || s.id !== id) {
            prev = null;
            continue;
        }
        found = true;
        if (s.type === 'insert') {
            if (prev === 'insert') inserts[inserts.length - 1] += p.text[i];
            else inserts.push(p.text[i]);
        } else {
            ++deleted;
        }
        prev = s.type;
    }
    return found ? sigOf(inserts, deleted) : null;
}

/** The Doc's side of sigOf for these suggestion ids. */
function docSig(inDoc, gids) {
    const ins = [];
    let deleted = 0;
    for (const g of gids) {
        const s = inDoc.get(g);
        ins.push(...s.inserts);
        for (const [a, b] of s.deletes) deleted += b - a;
    }
    return sigOf(ins.sort((a, b) => a.pos - b.pos).map((x) => x.text), deleted);
}

/** The note text without the parts every sync rewrites (for "did anything change"). */
function stripSynced(text) {
    const { body, data } = Review.split(text);
    if (!data.google) return text;
    const g = { ...data.google };
    delete g.synced;
    delete g.revision;
    return Review.join(body, { ...data, google: g });
}

// ---------------------------------------------------------------------------
// Doc → note

const ESCAPE = /[\\`*_[\]<{~]/g;

/** Markdown for text typed into the Doc, in a paragraph of this kind. */
function toMarkdown(text, para) {
    const code = para?.code;
    let out = '';
    for (const ch of text) {
        if (ch === '\n') out += '\n' + (para?.prefix ?? '\n');
        else if (ch === '\u000b') out += '\n' + (para?.kind === 'list' ? ' '.repeat(para.prefix.length) : para?.kind === 'quote' ? '> ' : '');
        else if (ch === '￼') continue;
        else out += code ? ch : ch.replace(ESCAPE, '\\$&');
    }
    return out;
}

const paraAt = (p, i) => p.paras.find((x) => i >= x.start && i < x.end) ?? p.paras[p.paras.length - 1];

/** Applies hunks (committed coordinates of the projection) to the Markdown body. */
export function noteEdits(body, p, pc, hunks) {
    const deleted = new Set();
    const edits = []; // {start, end, text}
    for (const h of hunks) {
        for (let k = h.from; k < h.to; ++k) deleted.add(pc.at[k]);
    }
    // Syntax around fully deleted text goes too.
    const ranges = [];
    for (const i of deleted) if (p.md1[i] > p.md0[i]) ranges.push([p.md0[i], p.md1[i]]);
    for (const w of p.wrappers) {
        let any = false;
        let all = true;
        for (let i = w.start; i < w.end; ++i) {
            if (p.sugg[i]?.type === 'insert') continue;
            any = true;
            if (!deleted.has(i)) all = false;
        }
        if (any && all) ranges.push(...w.md);
    }
    ranges.sort((a, b) => a[0] - b[0]);
    const merged = [];
    for (const r of ranges) {
        const last = merged[merged.length - 1];
        if (last && r[0] <= last[1]) last[1] = Math.max(last[1], r[1]);
        else merged.push([...r]);
    }
    for (const [a, b] of merged) edits.push({ start: a, end: b, text: '' });
    for (const h of hunks) {
        if (!h.text) continue;
        const i = h.from < pc.at.length ? pc.at[h.from] : p.text.length - 1;
        const pos = p.md0[i];
        const md = toMarkdown(h.text, paraAt(p, i));
        const del = edits.find((e) => e.start === pos && !e.text && e.end > e.start);
        if (del) del.text = md;
        else edits.push({ start: pos, end: pos, text: md });
    }
    edits.sort((a, b) => b.start - a.start || b.end - a.end);
    let out = body;
    for (const e of edits) out = out.slice(0, e.start) + e.text + out.slice(e.end);
    return out;
}

/** Committed range [from, to) → note ranges, one per run of consecutive Markdown characters (no syntax between). */
function noteRuns(p, pc, from, to) {
    const runs = [];
    for (let k = from; k < to; ++k) {
        const i = pc.at[k];
        if (p.text[i] === '\n' || p.text[i] === '\u000b') {
            continue;
        }
        const last = runs[runs.length - 1];
        if (last && last[1] === p.md0[i] && last.para === paraAt(p, i)) last[1] = p.md1[i];
        else runs.push(Object.assign([p.md0[i], p.md1[i]], { para: paraAt(p, i) }));
    }
    return runs;
}

/** Adds a suggestion of the Doc as markers in the note; null if it cannot be placed. */
function pullSuggestion(body, s, id) {
    let out = body;
    // Deletions first (later ones first), then insertions, re-projecting in between.
    const items = [...s.deletes.map((d) => ({ del: d })), ...s.inserts.map((x) => ({ ins: x }))]
        .sort((a, b) => (b.del?.[0] ?? b.ins.pos) - (a.del?.[0] ?? a.ins.pos));
    let placed = false;
    for (const it of items) {
        const p = project(out);
        const pc = committed(p);
        if (it.del) {
            for (const [a, b] of noteRuns(p, pc, it.del[0], it.del[1]).reverse()) {
                const r = Review.wrapSuggestion(out, a, b, '', id);
                if (r !== null) {
                    out = r;
                    placed = true;
                }
            }
        } else {
            const k = it.ins.pos;
            const i = k < pc.at.length ? pc.at[k] : p.text.length - 1;
            const text = it.ins.text.replace(/[\n\u000b]/g, ' ').replace(/￼/g, '');
            if (!text) continue;
            const md = text.replace(ESCAPE, '\\$&').replace(/\+\+\}/g, '++\\}');
            const r = Review.wrapSuggestion(out, p.md0[i], p.md0[i], md, id);
            if (r !== null) {
                out = r;
                placed = true;
            }
        }
    }
    return placed ? out : null;
}

/** Wraps a Doc thread's text in anchors with this id (as far as it can be placed). */
function pullAnchor(body, doc, g, id) {
    const cIndex = new Map(doc.cAt.map((i, k) => [i, k]));
    let out = body;
    const ranges = [];
    for (const r of g.ranges) {
        const ks = [];
        for (let i = r.start; i < r.end; ++i) if (cIndex.has(i)) ks.push(cIndex.get(i));
        if (ks.length) ranges.push([ks[0], ks[ks.length - 1] + 1]);
    }
    for (const [from, to] of ranges.reverse()) {
        const p = project(out);
        const pc = committed(p);
        // One anchor per line of the note (anchors are single-line).
        const runs = noteRuns(p, pc, from, to);
        const byLine = [];
        for (const r of runs) {
            const last = byLine[byLine.length - 1];
            if (last && !out.slice(last[1], r[0]).includes('\n')) last[1] = r[1];
            else byLine.push([r[0], r[1]]);
        }
        for (const [a, b] of byLine.reverse()) {
            const w = Review.wrapAnchor(out, a, b, id);
            if (w) out = w.body;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Note → Doc

/** The Doc ranges [start, end) of committed characters [from, to), split where the Doc has other text between. */
function docRanges(doc, from, to) {
    const out = [];
    for (let k = from; k < to; ++k) {
        const d = doc.idx[doc.cAt[k]];
        const last = out[out.length - 1];
        if (last && last[1] === d) last[1] = d + 1;
        else out.push([d, d + 1]);
    }
    return out;
}

/** batchUpdate requests making the Doc's committed text follow hunks (Doc committed coordinates). */
function textRequests(doc, hunks) {
    const reqs = [];
    for (const h of [...hunks].sort((a, b) => b.from - a.from)) {
        for (const [a, b] of docRanges(doc, h.from, h.to).reverse()) reqs.push({ deleteContentRange: { range: { startIndex: a, endIndex: b } } });
        if (h.text) reqs.push({ insertText: { location: { index: docIndexOf(doc, h.from) }, text: h.text } });
    }
    return reqs;
}

/** Paragraphs (indices into p.paras) that hunks (applied to the Doc's text, giving pc.text) touched. */
function touchedParas(p, pc, hunks) {
    const out = new Set();
    let shift = 0;
    for (const h of hunks) {
        const a = h.from + shift;
        const b = a + h.text.length;
        for (let k = Math.max(0, a - 1); k <= Math.min(pc.at.length - 1, b); ++k) {
            const i = pc.at[k];
            const pi = p.paras.findIndex((x) => i >= x.start && i < x.end);
            if (pi >= 0) out.add(pi);
        }
        shift += h.text.length - (h.to - h.from);
    }
    return out;
}

/** Styles for paragraphs (all when `only` is null), now that the Doc's committed text equals pc.text. */
function styleRequests(doc, p, pc, only) {
    if (doc.committed !== pc.text) return [];
    const cOf = new Map(pc.at.map((i, k) => [i, k]));
    const want = (pi) => only === null || only.has(pi);
    // Lists are restyled a whole run at a time (numbering continues).
    const listRun = (pi) => {
        let a = pi;
        let b = pi;
        while (a > 0 && p.paras[a - 1].kind === 'list' && p.paras[a - 1].list === p.paras[pi].list) --a;
        while (b < p.paras.length - 1 && p.paras[b + 1].kind === 'list' && p.paras[b + 1].list === p.paras[pi].list) ++b;
        return [a, b];
    };
    const selected = new Set();
    p.paras.forEach((para, pi) => {
        if (!want(pi)) return;
        selected.add(pi);
        if (para.kind === 'list') {
            const [a, b] = listRun(pi);
            for (let k = a; k <= b; ++k) selected.add(k);
        }
    });
    const range = (para) => {
        const ks = [];
        for (let i = para.start; i < para.end; ++i) if (cOf.has(i)) ks.push(cOf.get(i));
        if (!ks.length) return null;
        const start = docIndexOf(doc, ks[0]);
        const nl = docIndexOf(doc, ks[ks.length - 1]);
        return { start, nl, ks };
    };
    const reqs = [];
    const order = [...selected].sort((a, b) => b - a);
    const done = new Set();
    for (const pi of order) {
        if (done.has(pi)) continue;
        const para = p.paras[pi];
        const r = range(para);
        if (!r) continue;
        // Text styles: reset, then the spans.
        if (r.nl > r.start) reqs.push({ updateTextStyle: { range: { startIndex: r.start, endIndex: r.nl }, textStyle: {}, fields: RESET_FIELDS } });
        if (para.code && r.nl > r.start) reqs.push({ updateTextStyle: { range: { startIndex: r.start, endIndex: r.nl }, textStyle: { weightedFontFamily: MONO }, fields: 'weightedFontFamily' } });
        for (const s of p.spans) {
            if (s.start < para.start || s.end > para.end) continue;
            const ks = [];
            for (let i = s.start; i < s.end; ++i) if (cOf.has(i)) ks.push(cOf.get(i));
            if (!ks.length) continue;
            const style = {};
            const fields = [];
            if (s.bold) (style.bold = true, fields.push('bold'));
            if (s.italic) (style.italic = true, fields.push('italic'));
            if (s.strike) (style.strikethrough = true, fields.push('strikethrough'));
            if (s.code) (style.weightedFontFamily = MONO, fields.push('weightedFontFamily'));
            if (s.link) (style.link = { url: s.link }, fields.push('link'));
            if (!fields.length) continue;
            for (const [a, b] of docRanges(doc, ks[0], ks[ks.length - 1] + 1)) reqs.push({ updateTextStyle: { range: { startIndex: a, endIndex: b }, textStyle: style, fields: fields.join(',') } });
        }
        reqs.push({
            updateParagraphStyle: {
                range: { startIndex: r.start, endIndex: r.nl + 1 },
                paragraphStyle: { namedStyleType: para.kind === 'heading' ? `HEADING_${para.level}` : 'NORMAL_TEXT', ...(para.kind === 'quote' ? { indentStart: { magnitude: 36, unit: 'PT' } } : {}) },
                fields: 'namedStyleType,indentStart',
            },
        });
        const docPara = doc.paras.find((x) => r.nl >= x.startIndex && r.nl < x.endIndex);
        if (para.kind !== 'list') {
            if (docPara?.bullet) reqs.push({ deleteParagraphBullets: { range: { startIndex: r.start, endIndex: r.nl + 1 } } });
            done.add(pi);
            continue;
        }
        // A whole list run (this paragraph is its last one, going backwards): bullets, nesting by leading tabs.
        const [a] = listRun(pi);
        const first = range(p.paras[a]);
        if (!first) continue;
        reqs.push({ deleteParagraphBullets: { range: { startIndex: first.start, endIndex: r.nl + 1 } } });
        let tabs = 0;
        for (let k = pi; k >= a; --k) {
            const kp = p.paras[k];
            const kr = range(kp);
            if (k !== pi) {
                // Its own text styles and paragraph style (the run is done here).
                if (kr.nl > kr.start) reqs.push({ updateTextStyle: { range: { startIndex: kr.start, endIndex: kr.nl }, textStyle: {}, fields: RESET_FIELDS } });
                for (const s of p.spans) {
                    if (s.start < kp.start || s.end > kp.end) continue;
                    const ks = [];
                    for (let i = s.start; i < s.end; ++i) if (cOf.has(i)) ks.push(cOf.get(i));
                    if (!ks.length) continue;
                    const style = {};
                    const fields = [];
                    if (s.bold) (style.bold = true, fields.push('bold'));
                    if (s.italic) (style.italic = true, fields.push('italic'));
                    if (s.strike) (style.strikethrough = true, fields.push('strikethrough'));
                    if (s.code) (style.weightedFontFamily = MONO, fields.push('weightedFontFamily'));
                    if (s.link) (style.link = { url: s.link }, fields.push('link'));
                    if (fields.length) for (const [x, y] of docRanges(doc, ks[0], ks[ks.length - 1] + 1)) reqs.push({ updateTextStyle: { range: { startIndex: x, endIndex: y }, textStyle: style, fields: fields.join(',') } });
                }
                reqs.push({ updateParagraphStyle: { range: { startIndex: kr.start, endIndex: kr.nl + 1 }, paragraphStyle: { namedStyleType: 'NORMAL_TEXT' }, fields: 'namedStyleType,indentStart' } });
            }
            if (kp.level > 0) {
                reqs.push({ insertText: { location: { index: kr.start }, text: '\t'.repeat(kp.level) } });
                tabs += kp.level;
            }
            done.add(k);
        }
        reqs.push({ createParagraphBullets: { range: { startIndex: first.start, endIndex: r.nl + 1 + tabs }, bulletPreset: PRESETS[para.list] ?? PRESETS.bullet } });
    }
    return reqs;
}

/** Requests (in suggest mode) making a note suggestion in the Doc. */
function suggestionRequests(doc, p, pc, id) {
    const reqs = [];
    // Committed position k of each inline index: the number of committed characters before it.
    const before = [];
    let c = 0;
    for (let i = 0; i < p.text.length; ++i) {
        before.push(c);
        if (p.sugg[i]?.type !== 'insert') ++c;
    }
    const items = [];
    let i = 0;
    while (i < p.text.length) {
        const s = p.sugg[i];
        if (!s || s.id !== id) {
            ++i;
            continue;
        }
        let j = i;
        while (j < p.text.length && p.sugg[j]?.id === id && p.sugg[j].type === s.type) ++j;
        if (s.type === 'insert') items.push({ at: before[i], text: p.text.slice(i, j) });
        else items.push({ at: before[i], del: [before[i], before[j - 1] + 1] });
        i = j;
    }
    for (const it of items.sort((a, b) => b.at - a.at)) {
        if (it.del) for (const [a, b] of docRanges(doc, it.del[0], it.del[1]).reverse()) reqs.push({ deleteContentRange: { range: { startIndex: a, endIndex: b } } });
        else reqs.push({ insertText: { location: { index: docIndexOf(doc, it.at) }, text: it.text } });
    }
    return reqs;
}

/** The Doc range of a note thread's anchor (first to last anchored committed character), or null. */
function anchorRange(doc, p, pc, id) {
    const cOf = new Map(pc.at.map((i, k) => [i, k]));
    const ks = [];
    for (const a of p.anchors) {
        if (a.id !== id) continue;
        for (let i = a.start; i < a.end; ++i) if (cOf.has(i)) ks.push(cOf.get(i));
    }
    if (!ks.length) return null;
    ks.sort((a, b) => a - b);
    return { startIndex: docIndexOf(doc, ks[0]), endIndex: docIndexOf(doc, ks[ks.length - 1]) + 1 };
}
