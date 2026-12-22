// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// An in-memory Google Docs API (documents.create/get/batchUpdate with the
// comment and suggestion requests), for tests and the demo. It follows the
// API's documented behaviour; real Docs may differ in details (styles of
// merged paragraphs, how suggestions are grouped).

let uid = 0;

class FakeDocument {
    constructor(id, title) {
        this.id = id;
        this.title = title;
        this.chars = [this.char('\n', {})];
        this.chars[0].para = { named: 'NORMAL_TEXT', bullet: null, indentStart: null };
        this.revision = 1;
        this.comments = []; // {commentId, anchor: [char uids], status, quote, posts}
        this.suggestions = new Map(); // id → {status, author, time}
        this.lists = {};
        this.objects = {}; // pictures: id → {uri, width, height}
    }

    char(ch, style, ins = null) {
        return { ch, uid: ++uid, style: { ...style }, ins, del: null };
    }

    paraOf(i) {
        let k = i;
        while (this.chars[k].ch !== '\n') ++k;
        return this.chars[k];
    }
}

const clone = (v) => JSON.parse(JSON.stringify(v));

export class FakeDocs {
    constructor() {
        this.docs = new Map();
        this.user = 'Me'; // whose requests these are
        this.me = 'Me'; // the signed-in user (posts by them have author.me)
        this.calls = [];
        this.clock = Date.UTC(2026, 10, 30, 12, 0, 0);
        this.failNext = null; // an Error to throw on the next call
        this.images = new Map(); // address → {src, width, height}: the pictures Docs can fetch
    }

    now() {
        this.clock += 1000;
        return new Date(this.clock).toISOString().replace(/\.\d{3}Z$/, 'Z');
    }

    take(doc) {
        if (this.failNext) {
            const e = this.failNext;
            this.failNext = null;
            throw e;
        }
        const d = this.docs.get(doc);
        if (!d) throw Object.assign(new Error('Google Docs: Requested entity was not found.'), { status: 404 });
        return d;
    }

    async create(title) {
        const id = 'doc' + (this.docs.size + 1) + 'x' + (++uid);
        this.docs.set(id, new FakeDocument(id, title));
        this.calls.push({ create: title });
        return { documentId: id, title };
    }

    async get(docId) {
        const d = this.take(docId);
        this.calls.push({ get: docId });
        return this.toJson(d);
    }

    toJson(d) {
        const content = [{ startIndex: 0, endIndex: 1, sectionBreak: {} }];
        let start = 0;
        for (let i = 0; i < d.chars.length; ++i) {
            if (d.chars[i].ch !== '\n') continue;
            const elements = [];
            let run = null;
            for (let k = start; k <= i; ++k) {
                const c = d.chars[k];
                if (c.object) {
                    const inlineObjectElement = { inlineObjectId: c.object, textStyle: clone(c.style) };
                    if (c.ins) inlineObjectElement.suggestedInsertionIds = [...c.ins];
                    if (c.del) inlineObjectElement.suggestedDeletionIds = [...c.del];
                    elements.push({ startIndex: k + 1, endIndex: k + 2, inlineObjectElement });
                    run = null;
                    continue;
                }
                const key = JSON.stringify([c.style, c.ins, c.del]);
                if (run && run.key === key) {
                    run.el.textRun.content += c.ch;
                    run.el.endIndex = k + 2;
                } else {
                    const textRun = { content: c.ch, textStyle: clone(c.style) };
                    if (c.ins) textRun.suggestedInsertionIds = [...c.ins];
                    if (c.del) textRun.suggestedDeletionIds = [...c.del];
                    run = { key, el: { startIndex: k + 1, endIndex: k + 2, textRun } };
                    elements.push(run.el);
                }
            }
            const p = d.chars[i].para;
            const paragraph = { elements, paragraphStyle: { namedStyleType: p.named, ...(p.indentStart ? { indentStart: p.indentStart } : {}) } };
            if (p.bullet) paragraph.bullet = clone(p.bullet);
            if (p.positioned?.length) paragraph.positionedObjectIds = [...p.positioned];
            content.push({ startIndex: start + 1, endIndex: i + 2, paragraph });
            start = i + 1;
        }
        const pos = new Map(d.chars.map((c, i) => [c.uid, i]));
        const commentAnchors = {};
        const comments = d.comments.map((t) => {
            const at = t.anchor.map((u) => pos.get(u)).filter((x) => x !== undefined).sort((a, b) => a - b);
            const ranges = [];
            for (const i of at) {
                const last = ranges[ranges.length - 1];
                if (last && last.endIndex === i + 1) last.endIndex = i + 2;
                else ranges.push({ startIndex: i + 1, endIndex: i + 2 });
            }
            commentAnchors['a' + t.commentId] = { anchorId: 'a' + t.commentId, ranges };
            const post = (p) => ({ postId: p.postId, content: p.content, createTime: p.createTime, author: { displayName: p.author, me: p.author === this.me }, ...(p.commentAction ? { commentAction: p.commentAction } : {}) });
            return { commentId: t.commentId, anchorId: 'a' + t.commentId, status: t.status, plainTextQuote: t.quote, headPost: post(t.posts[0]), replies: t.posts.slice(1).map(post) };
        });
        const suggestions = [...d.suggestions].map(([id, s]) => ({ suggestionId: id, status: s.status, headPost: { postId: 'p' + id, createTime: s.time, author: { displayName: s.author, me: s.author === this.me } }, replies: [] }));
        const pt = (magnitude) => ({ magnitude, unit: 'PT' });
        const inline = new Set(d.chars.map((c) => c.object).filter(Boolean));
        const objects = (here, name) => Object.fromEntries(Object.entries(d.objects).filter(([id]) => here(id)).map(([objectId, o]) => [objectId, {
            objectId, [name]: { embeddedObject: { imageProperties: { contentUri: o.uri, sourceUri: o.uri }, size: { width: pt(o.width), height: pt(o.height) } } },
        }]));
        return {
            documentId: d.id,
            title: d.title,
            revisionId: 'r' + d.revision,
            tabs: [{ tabProperties: { tabId: 't.0' }, documentTab: { body: { content }, commentAnchors, lists: clone(d.lists), inlineObjects: objects((id) => inline.has(id), 'inlineObjectProperties'), positionedObjects: objects((id) => !inline.has(id), 'positionedObjectProperties') } }],
            comments,
            suggestions,
        };
    }

    async batchUpdate(docId, requests, writeControl = {}) {
        const d = this.take(docId);
        this.calls.push({ batchUpdate: docId, requests: clone(requests), writeControl: clone(writeControl) });
        const suggest = writeControl.writeMode === 'SUGGEST';
        // Validate everything first: a failing request leaves the document as it was.
        const snapshot = { chars: d.chars.map((c) => ({ ...c, style: { ...c.style }, ins: c.ins && [...c.ins], del: c.del && [...c.del], para: c.para && clone(c.para) })), objects: clone(d.objects), comments: clone(d.comments), suggestions: new Map(d.suggestions), lists: clone(d.lists) };
        const replies = [];
        const suggestionResponses = [];
        try {
            for (const r of requests) {
                const made = { createdSuggestionIds: [], updatedSummarySuggestionIds: [] };
                replies.push(this.apply(d, r, suggest, made));
                suggestionResponses.push(made);
            }
        } catch (e) {
            Object.assign(d, snapshot);
            throw e;
        }
        d.revision += 1;
        return { documentId: d.id, replies, suggestionResponses, writeControl: { requiredRevisionId: 'r' + d.revision } };
    }

    apply(d, r, suggest, made) {
        const bad = (m) => Object.assign(new Error('Google Docs: Invalid requests: ' + m), { status: 400 });
        const at = (index) => index - 1;
        const range = (rg) => {
            const a = at(rg.startIndex);
            const b = at(rg.endIndex);
            if (!(a >= 0 && b > a && b <= d.chars.length)) throw bad(`bad range ${rg.startIndex}-${rg.endIndex}`);
            return [a, b];
        };
        // Google makes one suggestion of touching ones by the same person: [a, b) joins the one before or after it.
        const suggestionFor = (a, b) => {
            for (const c of [d.chars[a - 1], d.chars[b]]) {
                const id = [...(c?.ins ?? []), ...(c?.del ?? [])].find((x) => d.suggestions.get(x)?.status === 'OPEN' && d.suggestions.get(x).author === this.user);
                if (id) {
                    made.updatedSummarySuggestionIds.push(id);
                    return id;
                }
            }
            const id = 'suggest.' + (++uid);
            d.suggestions.set(id, { status: 'OPEN', author: this.user, time: this.now() });
            made.createdSuggestionIds.push(id);
            return id;
        };
        if (r.insertText) {
            const i = at(r.insertText.location?.index ?? 0);
            if (!(i >= 0 && i < d.chars.length)) throw bad(`insert index ${r.insertText.location?.index} out of bounds`);
            const prev = d.chars[i - 1]?.ch !== '\n' ? d.chars[i - 1] : d.chars[i];
            const style = prev && prev.ch !== '\n' ? prev.style : {};
            const sid = suggest ? suggestionFor(i, i) : null;
            const para = d.paraOf(i).para;
            const add = [...r.insertText.text].map((ch) => {
                const c = d.char(ch, style, sid ? [sid] : null);
                if (ch === '\n') c.para = clone(para);
                return c;
            });
            d.chars.splice(i, 0, ...add);
            return {};
        }
        if (r.insertInlineImage) {
            const i = at(r.insertInlineImage.location?.index ?? 0);
            if (!(i >= 0 && i < d.chars.length)) throw bad(`insert index ${r.insertInlineImage.location?.index} out of bounds`);
            const image = this.images.get(r.insertInlineImage.uri);
            if (!image) throw bad('There was a problem retrieving the image. The provided image should be publicly accessible.');
            const objectId = 'kix.i' + (++uid);
            const { width, height } = r.insertInlineImage.objectSize ?? {};
            d.objects[objectId] = { uri: r.insertInlineImage.uri, width: width?.magnitude ?? image.width, height: height?.magnitude ?? image.height };
            const sid = suggest ? suggestionFor(i, i) : null;
            const c = d.char('\ufffc', {}, sid ? [sid] : null);
            c.object = objectId;
            d.chars.splice(i, 0, c);
            return { insertInlineImage: { objectId } };
        }
        if (r.deleteContentRange) {
            const [a, b] = range(r.deleteContentRange.range);
            if (b >= d.chars.length) throw bad('cannot delete the last newline');
            if (suggest) {
                const sid = suggestionFor(a, b);
                for (let k = a; k < b; ++k) d.chars[k].del = [...(d.chars[k].del ?? []).filter((x) => x !== sid), sid];
                return {};
            }
            d.chars.splice(a, b - a);
            return {};
        }
        if (r.updateTextStyle) {
            const [a, b] = range(r.updateTextStyle.range);
            const fields = (r.updateTextStyle.fields ?? '').split(',').map((f) => f.trim()).filter(Boolean);
            for (let k = a; k < b; ++k) {
                for (const f of fields) {
                    const v = r.updateTextStyle.textStyle?.[f];
                    if (v === undefined || v === null || v === false) delete d.chars[k].style[f];
                    else d.chars[k].style[f] = clone(v);
                }
            }
            return {};
        }
        if (r.updateParagraphStyle) {
            const [a, b] = range(r.updateParagraphStyle.range);
            const fields = (r.updateParagraphStyle.fields ?? '').split(',').map((f) => f.trim());
            const st = r.updateParagraphStyle.paragraphStyle ?? {};
            for (const p of this.parasIn(d, a, b)) {
                if (fields.includes('namedStyleType')) p.named = st.namedStyleType ?? 'NORMAL_TEXT';
                if (fields.includes('indentStart')) p.indentStart = st.indentStart ?? null;
            }
            return {};
        }
        if (r.createParagraphBullets) {
            const [a, b] = range(r.createParagraphBullets.range);
            const listId = 'kix.list' + (++uid);
            d.lists[listId] = { listProperties: { preset: r.createParagraphBullets.bulletPreset } };
            // Leading tabs set the nesting level and are removed.
            let k = a;
            let end = b;
            while (k < end && k < d.chars.length) {
                const ps = k;
                let tabs = 0;
                while (d.chars[ps + tabs]?.ch === '\t') ++tabs;
                if (tabs) {
                    d.chars.splice(ps, tabs);
                    end -= tabs;
                }
                let e = ps;
                while (d.chars[e].ch !== '\n') ++e;
                d.chars[e].para.bullet = { listId, nestingLevel: tabs };
                k = e + 1;
            }
            return {};
        }
        if (r.deleteParagraphBullets) {
            const [a, b] = range(r.deleteParagraphBullets.range);
            for (const p of this.parasIn(d, a, b)) p.bullet = null;
            return {};
        }
        if (r.insertComment) {
            const [a, b] = range(r.insertComment.range);
            const t = { commentId: 'AAAB' + (++uid), anchor: d.chars.slice(a, b).map((c) => c.uid), status: 'OPEN', quote: d.chars.slice(a, b).map((c) => c.ch).join(''), posts: [{ postId: 'kix.p' + (++uid), content: r.insertComment.content, createTime: this.now(), author: this.user }] };
            if (!t.posts[0].content) throw bad('empty comment');
            d.comments.push(t);
            return { insertComment: { commentThread: { commentId: t.commentId, headPost: { postId: t.posts[0].postId } } } };
        }
        if (r.addCommentReply) {
            const t = d.comments.find((c) => c.commentId === r.addCommentReply.commentId);
            if (!t) throw bad('no such comment');
            const p = r.addCommentReply.post ?? {};
            const post = { postId: 'kix.p' + (++uid), content: p.content ?? '', createTime: this.now(), author: this.user, commentAction: p.commentAction };
            if (p.commentAction === 'RESOLVE') t.status = 'RESOLVED';
            if (p.commentAction === 'REOPEN') t.status = 'OPEN';
            t.posts.push(post);
            return { addCommentReply: { post: { postId: post.postId } } };
        }
        if (r.deleteComment) {
            const i = d.comments.findIndex((c) => c.commentId === r.deleteComment.commentId);
            if (i < 0) throw bad('no such comment');
            if (d.comments[i].posts[0].author !== this.user) throw Object.assign(new Error('Google Docs: The caller is not the author of the comment.'), { status: 400 });
            d.comments.splice(i, 1);
            return {};
        }
        if (r.acceptSuggestion || r.rejectSuggestion) {
            const accept = Boolean(r.acceptSuggestion);
            const id = (r.acceptSuggestion ?? r.rejectSuggestion).suggestionId;
            const s = d.suggestions.get(id);
            if (!s || s.status !== 'OPEN') throw bad('no open suggestion ' + id);
            d.chars = d.chars.filter((c) => {
                if (c.ins?.includes(id)) {
                    c.ins = c.ins.filter((x) => x !== id);
                    if (!c.ins.length) c.ins = null;
                    return accept;
                }
                if (c.del?.includes(id)) {
                    c.del = c.del.filter((x) => x !== id);
                    if (!c.del.length) c.del = null;
                    return !accept;
                }
                return true;
            });
            s.status = accept ? 'ACCEPTED' : 'REJECTED';
            return {};
        }
        throw bad('unsupported request ' + Object.keys(r)[0]);
    }

    parasIn(d, a, b) {
        const out = [];
        for (let k = a; k < d.chars.length; ++k) {
            if (d.chars[k].ch === '\n') {
                out.push(d.chars[k].para);
                if (k >= b - 1) break;
            }
        }
        return out;
    }

    /** A picture that Docs can fetch at this address. */
    addImage(uri, src = uri, width = 90, height = 60) {
        this.images.set(uri, { src, width, height });
        return uri;
    }

    /** What Drive makes of an HTML file: here only its pictures, each with the paragraph before it. PNG, JPEG, GIF and web addresses, as there. */
    importHtml(title, html) {
        const id = 'doc' + (this.docs.size + 1) + 'x' + (++uid);
        const d = new FakeDocument(id, title);
        const last = d.chars.pop();
        for (const [, content] of html.matchAll(/<p>(.*?)<\/p>/gs)) {
            const src = /<img src="([^"]*)"/.exec(content)?.[1];
            if (src === undefined) d.chars.push(...[...content].map((ch) => d.char(ch, {})));
            else if (/^(https?:|data:image\/(png|jpeg|gif);)/.test(src)) {
                // (A PNG file says how large it is.)
                const head = /^data:image\/png;base64,(.{32})/.exec(src)?.[1];
                const number = (at) => [...atob(head).slice(at, at + 4)].reduce((n, x) => n * 256 + x.charCodeAt(0), 0) * 0.75;
                const [width, height] = head && atob(head).startsWith('\x89PNG') ? [number(16), number(20)] : [90, 60];
                const uri = this.addImage(`https://images.example/${++uid}`, src, width, height);
                const c = d.char('\ufffc', {});
                c.object = 'i.' + uid;
                d.objects[c.object] = { uri, width, height };
                d.chars.push(c);
            }
            const end = d.char('\n', {});
            end.para = clone(last.para);
            d.chars.push(end);
        }
        d.chars.push(last);
        this.docs.set(id, d);
        return id;
    }

    /** What Drive makes of a Doc as HTML: here only its text and pictures. Suggested insertions are not in it, as there. */
    exportHtml(docId) {
        const d = this.docs.get(docId);
        if (!d) throw Object.assign(new Error('Google Drive: File not found'), { status: 404 });
        const px = (pt) => ((pt * 4) / 3).toFixed(2);
        const image = (id) => {
            const o = d.objects[id];
            const { src } = this.images.get(o.uri);
            const data = src.startsWith('data:') ? src : `data:image/png;base64,${btoa(src)}`;
            const size = `width: ${px(o.width)}px; height: ${px(o.height)}px;`;
            return `<span style="overflow: hidden; display: inline-block; border: 0.00px solid #000000; ${size}"><img alt="" src="${data}" style="${size}" title=""></span>`;
        };
        let html = '';
        let line = '';
        for (const c of d.chars) {
            if (c.ch === '\n') {
                html += `<p>${(c.para?.positioned ?? []).map(image).join('')}${line}</p>`;
                line = '';
            } else if (!c.ins) line += c.object ? image(c.object) : c.ch.replace(/[&<]/g, (x) => (x === '&' ? '&amp;' : '&lt;'));
        }
        return `<html><body>${html}</body></html>`;
    }

    // ---- For tests and the demo: someone working in Google Docs ----

    /** Takes a picture out of the running text, as "Wrap text" does. */
    wrapText(docId, objectId) {
        const d = this.docs.get(docId);
        const i = d.chars.findIndex((c) => c.object === objectId);
        (d.paraOf(i).para.positioned ??= []).push(objectId);
        d.chars.splice(i, 1);
        d.revision += 1;
    }

    /** Cuts a picture and pastes it before `find`, which makes it another object. */
    movePicture(docId, objectId, find) {
        const d = this.docs.get(docId);
        const [c] = d.chars.splice(d.chars.findIndex((x) => x.object === objectId), 1);
        const id = 'kix.i' + (++uid);
        d.objects[id] = d.objects[objectId];
        delete d.objects[objectId];
        d.chars.splice(this.indexOf(docId, find) - 1, 0, { ...c, object: id });
        d.revision += 1;
    }

    /** Copies a picture and pastes it at an index: another object of the same picture. */
    copyPicture(docId, objectId, index) {
        const d = this.docs.get(docId);
        const id = 'kix.i' + (++uid);
        d.objects[id] = { ...d.objects[objectId] };
        const c = d.char('\ufffc', {});
        c.object = id;
        d.chars.splice(index - 1, 0, c);
        d.revision += 1;
    }

    /** The ids of the pictures in the text, in order. */
    pictures(docId) {
        return this.docs.get(docId).chars.map((c) => c.object).filter(Boolean);
    }

    /** Runs fn as another user (their suggestions and posts carry the name). */
    async as(name, fn) {
        const was = this.user;
        this.user = name;
        try {
            return await fn();
        } finally {
            this.user = was;
        }
    }

    /** Body text (suggested insertions included) and the index of `find` in it (+1: a document index). */
    indexOf(docId, find, nth = 0) {
        const d = this.docs.get(docId);
        const text = d.chars.map((c) => c.ch).join('');
        let i = -1;
        for (let k = 0; k <= nth; ++k) {
            i = text.indexOf(find, i + 1);
            if (i < 0) throw new Error(`"${find}" not in the document`);
        }
        return i + 1;
    }

    text(docId) {
        return this.docs.get(docId).chars.map((c) => c.ch).join('');
    }

    /** The text with every open suggestion rejected. */
    committedText(docId) {
        return this.docs.get(docId).chars.filter((c) => !c.ins).map((c) => c.ch).join('');
    }
}
