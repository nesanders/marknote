// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Reads a Google Docs document (documents.get with includeTabsContent,
// SUGGESTIONS_INLINE and COMMENTS_VIEW_MODE_INCLUDED) into what the sync
// needs: the body's text with each character's index and suggestion ids,
// paragraphs, comment threads with their ranges, and suggestion threads.

import { myers } from './diff.js';

const OBJECT = '\ufffc';

/** The Docs API's parameters for documents.get. */
export const GET_PARAMS = { includeTabsContent: 'true', suggestionsViewMode: 'SUGGESTIONS_INLINE', commentsViewMode: 'COMMENTS_VIEW_MODE_INCLUDED' };

/**
 * charOf(object id): the character of a picture the note has too (./pictures.js).
 * Everything else that is not text (other people's pictures, people, dates, …)
 * is left out of `committed`: a note cannot hold it, so it stays in the Doc.
 */
export function readDoc(json, charOf = () => undefined) {
    const tab = json.tabs?.[0]?.documentTab ?? json;
    const content = tab.body?.content ?? [];
    let text = '';
    const idx = [];
    const ins = [];
    const del = [];
    const paras = [];
    const hidden = new Set();
    const push = (ch, at, el) => {
        text += ch;
        idx.push(at);
        ins.push(el.suggestedInsertionIds?.length ? el.suggestedInsertionIds : null);
        del.push(el.suggestedDeletionIds?.length ? el.suggestedDeletionIds : null);
    };
    for (const se of content) {
        const p = se.paragraph;
        if (!p) continue; // section breaks, tables (not part of the note), tables of contents
        const start = text.length;
        for (const el of p.elements ?? []) {
            if (el.textRun) {
                const c = el.textRun.content ?? '';
                for (let k = 0; k < c.length; ++k) push(c[k], el.startIndex + k, el.textRun);
            } else {
                const inner = el.inlineObjectElement ?? el.person ?? el.richLink ?? el.dateElement ?? el.horizontalRule ?? el.pageBreak ?? el.footnoteReference ?? el.equation ?? el.autoText ?? el.columnBreak ?? el.dropdown ?? {};
                const ch = charOf(el.inlineObjectElement?.inlineObjectId);
                for (let at = el.startIndex; at < el.endIndex; ++at) {
                    if (ch === undefined && !inner.suggestedInsertionIds?.length) hidden.add(text.length);
                    push(ch ?? OBJECT, at, inner);
                }
            }
        }
        paras.push({ start, end: text.length, style: p.paragraphStyle ?? {}, bullet: p.bullet ?? null, startIndex: se.startIndex, endIndex: se.endIndex });
    }
    const committedText = [];
    const cAt = [];
    for (let i = 0; i < text.length; ++i) {
        if (ins[i] || hidden.has(i)) continue;
        committedText.push(text[i]);
        cAt.push(i);
    }
    const byIndex = new Map(idx.map((d, i) => [d, i]));
    const anchors = tab.commentAnchors ?? {};
    const comments = (json.comments ?? []).map((t) => {
        const ranges = [];
        for (const r of anchors[t.anchorId]?.ranges ?? []) {
            if (r.segmentId) continue;
            let a = byIndex.get(r.startIndex);
            let b = byIndex.get(r.endIndex - 1);
            if (a === undefined || b === undefined) continue;
            ranges.push({ start: a, end: b + 1 });
        }
        const post = (p) => ({ id: p.postId, author: p.author?.displayName ?? (p.author?.anonymous ? 'Anonymous' : ''), me: Boolean(p.author?.me), time: p.createTime ?? '', text: p.content ?? '', action: p.commentAction ?? '', deleted: Boolean(p.deleted) });
        return {
            id: t.commentId,
            status: t.status === 'RESOLVED' ? 'resolved' : 'open',
            quote: t.plainTextQuote ?? '',
            ranges,
            posts: [t.headPost, ...(t.replies ?? [])].filter(Boolean).map(post),
        };
    });
    const threads = new Map((json.suggestions ?? []).map((s) => [s.suggestionId, {
        status: s.status ?? 'OPEN',
        author: s.headPost?.author?.displayName ?? '',
        time: s.headPost?.createTime ?? '',
    }]));
    return { text, idx, ins, del, paras, hidden, committed: committedText.join(''), cAt, comments, threads, revisionId: json.revisionId ?? '', title: json.title ?? '', endIndex: content.length ? content[content.length - 1].endIndex : 1 };
}

/**
 * The Doc without the blank lines only it has: a note has no blank paragraphs,
 * so they are left out of `committed` (and of what the sync compares) and stay
 * in the Doc. noteText is the note's committed text, base the last agreed one
 * (a blank paragraph that was in it, an empty list item say, is not left out:
 * the note removed it). A left out break after suggested text counts as part
 * of that suggestion (suggestionsOf).
 */
export function withoutBlankLines(doc, noteText, base) {
    // Line by line, so that a blank line is told from the break ending the text above it.
    const lines = (t) => t.match(/[^\n]*\n|[^\n]+$/g) ?? [];
    const mine = lines(doc.committed);
    const unmatched = (other) => new Set(myers(mine, lines(other)).flatMap((h) => Array.from({ length: h.to - h.from }, (_, i) => h.from + i)));
    const extra = unmatched(noteText);
    if (!extra.size) return doc;
    const isNew = unmatched(base);
    const hidden = new Set(doc.hidden);
    let k = 0;
    mine.forEach((l, i) => {
        if (!l.trim() && extra.has(i) && isNew.has(i)) for (let c = 0; c < l.length; ++c) hidden.add(doc.cAt[k + c]);
        k += l.length;
    });
    if (hidden.size === doc.hidden.size) return doc;
    const cAt = doc.cAt.filter((i) => !hidden.has(i));
    return { ...doc, cAt, committed: cAt.map((i) => doc.text[i]).join(''), hidden };
}

/**
 * The suggestions in a read document, by id: {id: {inserts: [{pos, text}],
 * deletes: [[from, to]]}} in committed coordinates (an insertion goes before
 * committed character pos). An insertion's `after` lists the suggestions with
 * text before it at that place (or just above a break).
 */
export function suggestionsOf(doc) {
    const out = new Map();
    const get = (id) => {
        if (!out.has(id)) out.set(id, { inserts: [], deletes: [] });
        return out.get(id);
    };
    let c = 0; // committed characters so far
    let open = null; // the insertion being read: {id, entry}
    let here = []; // suggestions with text since the last committed character (a break aside)
    for (let i = 0; i < doc.text.length; ++i) {
        if (doc.hidden?.has(i)) {
            if (open) get(open).inserts.at(-1).text += doc.text[i];
            continue;
        }
        if (doc.ins[i]) {
            const id = doc.ins[i][0];
            const s = get(id);
            const last = s.inserts[s.inserts.length - 1];
            if (open === id && last && last.pos === c) last.text += doc.text[i];
            else s.inserts.push({ pos: c, text: doc.text[i], after: here });
            if (!here.includes(id)) here = [...here, id];
            open = id;
            for (const other of doc.ins[i].slice(1)) get(other); // nested: known, not placed
            continue;
        }
        open = null;
        for (const id of doc.del[i] ?? []) {
            const s = get(id);
            const last = s.deletes[s.deletes.length - 1];
            if (last && last[1] === c) last[1] = c + 1;
            else s.deletes.push([c, c + 1]);
        }
        ++c;
        if (doc.text[i] !== '\n') here = []; // paragraphs suggested on both sides of a break follow each other
    }
    return out;
}

/** The document index where committed character k starts (k = length: the end). */
export function docIndexOf(doc, k) {
    if (k < doc.cAt.length) return doc.idx[doc.cAt[k]];
    return doc.endIndex - 1;
}
