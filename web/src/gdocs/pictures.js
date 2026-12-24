// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The pictures of a linked note (docs/gdocs.md, "Pictures"). In the texts a
// sync compares, each picture is one character of the private use area, the
// same one in the note and in the Doc, so that it is merged like text. Which
// one stands for which picture is kept in the link.

import { project } from './project.js';

const FIRST = 0xe000;
const LAST = 0xf8ff;
const KEEP_MS = 10 * 60 * 1000; // a picture cut in the Doc can be pasted again this long
const IN_ROW = { width: 150, height: 75 }; // points: how large a picture in a table's row is put in the Doc at most
const code = (ch) => ch.charCodeAt(0);

/**
 * The pictures in a Doc: {inline, around}, object id → its width by its height
 * (0: not a picture). `around` are those that are not in the running text,
 * `suggested` the ids of those that are only suggested.
 */
function objectsOf(json) {
    const tab = json.tabs?.[0]?.documentTab ?? json;
    const shape = (properties) => {
        const e = properties?.embeddedObject;
        const [w, h] = [e?.size?.width?.magnitude, e?.size?.height?.magnitude];
        return e?.imageProperties && w && h ? Math.round((w / h) * 100) / 100 : 0;
    };
    const inline = new Map();
    const around = new Map();
    const suggested = new Set();
    const walk = (content, into) => {
        for (const se of content ?? []) {
            for (const el of se.paragraph?.elements ?? []) {
                const id = el.inlineObjectElement?.inlineObjectId;
                if (id && el.inlineObjectElement.suggestedInsertionIds?.length) suggested.add(id);
                if (id) into.set(id, shape(tab.inlineObjects?.[id]?.inlineObjectProperties));
            }
            for (const id of se.paragraph?.positionedObjectIds ?? []) around.set(id, shape(tab.positionedObjects?.[id]?.positionedObjectProperties));
            for (const row of se.table?.tableRows ?? []) for (const cell of row.tableCells ?? []) walk(cell.content, around);
        }
    };
    walk(tab.body?.content, inline);
    return { inline, around, suggested };
}

/** What a picture is described as in the Doc, as the alt text of an image. */
function altOf(json, objectId) {
    const e = (json.tabs?.[0]?.documentTab ?? json).inlineObjects?.[objectId]?.inlineObjectProperties?.embeddedObject;
    return (e?.description || e?.title || '').replace(/[\[\]\\`*_<>{}|\s]+/g, ' ').trim();
}

const alike = (a, b) => a > 0 && b > 0 && Math.abs(a / b - 1) < 0.03;

export class Pictures {
    /**
     * @param link the note's link; its `images` are {character: {src, alt, title, md5: [as sent, …], objects: [ids in the Doc], ratio, gone}},
     *        its `otherImages` the ids of pictures only the Doc has
     * @param source where the files come from: {info(src) → {md5} or null, upload(srcs) → Map src → {uri, width, height}, refused(src),
     *        receive(doc id, the Doc, object ids, object ids of the note's pictures) → Map id → {src, md5}, or {same: id} for another copy of one,
     *        unreadable(doc id, object id), same(doc id, the Doc, object id, src) → whether that object shows this file, null when it cannot tell}
     */
    constructor(link, source, now) {
        this.docId = link.docId;
        this.source = source;
        this.now = now;
        this.entries = new Map(Object.entries(link.images ?? {})
            .filter(([ch, e]) => ch.length === 1 && code(ch) >= FIRST && code(ch) <= LAST && e?.src)
            .sort((a, b) => code(a[0]) - code(b[0]))
            .map(([ch, e]) => [ch, { ...e, objects: [...(e.objects ?? [])] }]));
        this.others = new Set(link.otherImages ?? []);
        this.chars = new Map(); // what project() takes: destination in the note → its character ('': not in the running text of the Doc)
        this.around = new Set(); // characters of pictures the Doc has beside its text
        this.fresh = []; // ids of pictures added in the Doc that can come into the note
        this.uris = new Map(); // character → where Google can get the picture, in this sync
        this.sizes = new Map(); // character → {width, height} there, in points
        this.rows = new Set(); // sources of pictures that are only in rows of tables
        this.failed = new Set(); // sources that could not be sent
    }

    /** The character of a Doc's object, or undefined for one the note does not have. */
    charOf(objectId) {
        for (const [ch, e] of this.entries) if (e.objects.includes(objectId)) return ch;
        return undefined;
    }

    /**
     * Finds the pictures in the Doc as it is at the start of a sync. One moved
     * there (cut and pasted, or taken out of the text) is another object that
     * looks the same: it stays the note's picture rather than being deleted.
     */
    async find(json) {
        const { inline, around, suggested } = objectsOf(json);
        const has = (id) => inline.has(id) || around.has(id);
        const fresh = [...inline, ...around].filter(([id, ratio]) => ratio && this.charOf(id) === undefined && !this.others.has(id));
        const now = this.now();
        // Those that are gone since this sync first, then the ones cut last.
        const cut = ([, e]) => e.gone ?? '~';
        for (const [ch, e] of [...this.entries].sort((a, b) => (cut(a) < cut(b) ? 1 : cut(a) > cut(b) ? -1 : 0))) {
            const here = e.objects.filter(has);
            const old = e.gone && Date.parse(now) - Date.parse(e.gone) > KEEP_MS;
            for (let missing = old ? 0 : Math.max(1, e.objects.length) - here.length; missing > 0; --missing) {
                for (const [i, [id, ratio]] of fresh.entries()) {
                    if (!alike(ratio, e.ratio) || (await this.source?.same?.(this.docId, json, id, e.src)) === false) continue;
                    here.push(id);
                    fresh.splice(i, 1);
                    break;
                }
            }
            e.objects = here;
            if (here.length) delete e.gone;
            else if (old) this.entries.delete(ch);
            else e.gone ??= now;
            if (here.length && !here.some((id) => inline.has(id))) this.around.add(ch);
        }
        this.others = new Set([...this.others].filter(has).concat(fresh.map(([id]) => id)));
        // In the running text, and no suggestion (any more): the note can have it.
        this.fresh = [...inline].filter(([id, ratio]) => ratio && this.source?.receive && this.others.has(id) && !suggested.has(id) && !this.source.unreadable?.(this.docId, id)).map(([id]) => id);
    }

    /** Gives the note's pictures their characters. A picture that changed since it was sent gets a new one: it replaces the old. */
    async assign(body, ...texts) {
        this.chars.clear();
        const found = new Map();
        const { images } = project(body);
        for (const { src, alt, title } of images) if (!found.has(src)) found.set(src, { alt, title });
        this.rows = new Set(images.map((x) => x.src));
        for (const { src, row } of images) if (!row) this.rows.delete(src);
        const newest = (test) => [...this.entries].filter(([, e]) => test(e)).at(-1)?.[0];
        for (const [src, { alt, title }] of found) {
            if (this.failed.has(src)) continue;
            const info = (await this.source?.info(src)) ?? null;
            const md5 = info?.md5 ?? '';
            // The same file under another name: the picture was renamed, or its note moved.
            let ch = newest((e) => e.src === src) ?? (md5 ? newest((e) => !e.gone && e.md5?.includes(md5) && !found.has(e.src)) : undefined);
            const sent = this.entries.get(ch)?.md5 ?? [];
            if (!ch && !info) continue; // shown as its description
            if (!ch || (md5 && sent.length && !sent.includes(md5) && !this.around.has(ch))) {
                ch = this.free([body, ...texts]);
                this.entries.set(ch, { src, objects: [] });
            }
            const e = this.entries.get(ch);
            e.src = src;
            if (alt) e.alt = alt;
            else delete e.alt;
            if (title) e.title = title;
            else delete e.title;
            if (md5 && !e.md5?.includes(md5) && !this.around.has(ch)) e.md5 = [...sent, md5];
            this.chars.set(src, this.around.has(ch) ? '' : ch);
        }
        // Those added in the Doc: files of the note once they are in its text (receive).
        for (const id of this.fresh) {
            if (this.charOf(id) !== undefined) continue;
            this.entries.set(this.free([body, ...texts]), { src: `marknote-picture:${id}`, objects: [id], fresh: true });
            this.others.delete(id);
        }
        // Those the note does not have now can come back from the Doc.
        for (const [ch, e] of [...this.entries].reverse()) {
            if (!this.failed.has(e.src) && !this.chars.has(e.src)) this.chars.set(e.src, this.around.has(ch) ? '' : ch);
        }
    }

    /** A character that is not in use; later ones for newer pictures. */
    free(texts) {
        const last = [...this.entries.keys()].reduce((n, ch) => Math.max(n, code(ch)), FIRST - 1);
        const taken = (ch) => this.entries.has(ch) || texts.some((t) => t.includes(ch));
        for (let n = last + 1; n <= LAST; ++n) if (!taken(String.fromCharCode(n))) return String.fromCharCode(n);
        for (let n = FIRST; n < LAST; ++n) if (!taken(String.fromCharCode(n))) return String.fromCharCode(n);
        return String.fromCharCode(LAST);
    }

    /** A text without the pictures the Doc has beside its text. */
    running(text) {
        return this.around.size ? text.split('').filter((ch) => !this.around.has(ch)).join('') : text;
    }

    /** The Markdown of the picture a character stands for, or undefined. */
    markdown(ch) {
        const e = this.entries.get(ch);
        return e && `![${e.alt ?? ''}](${/\s/.test(e.src) ? `<${e.src}>` : e.src}${e.title ? ` ${e.title}` : ''})`;
    }

    /**
     * Makes files of the pictures that came into the note from the Doc, and
     * gives the note's text with their links. Null when some are none: they
     * stay in the Doc, or are another copy of one the note has, and the note's
     * text is to be made anew.
     */
    async receive(json, body) {
        const fresh = [...this.entries].filter(([, e]) => e.fresh);
        if (!fresh.length) return body;
        const here = fresh.filter(([ch]) => body.includes(this.markdown(ch))).map(([, e]) => e.objects[0]);
        const known = [...this.entries].filter(([ch, e]) => !e.fresh && !this.around.has(ch)).flatMap(([, e]) => e.objects);
        const got = here.length ? await this.source.receive(this.docId, json, here, known) : new Map();
        let all = true;
        for (const [ch, e] of fresh) {
            const [id] = e.objects;
            const file = got.get(id);
            const link = this.markdown(ch);
            this.entries.delete(ch);
            const same = file?.same ? this.charOf(file.same) : [...this.entries].find(([, x]) => file && x.src === file.src)?.[0];
            if (!file?.src || same !== undefined) {
                if (same !== undefined) this.entries.get(same).objects.push(id);
                else this.others.add(id);
                this.fresh = this.fresh.filter((x) => x !== id);
                all = false;
                continue;
            }
            const alt = altOf(json, id);
            this.entries.set(ch, { src: file.src, ...(alt ? { alt } : {}), objects: [id], ...(file.md5 ? { md5: [file.md5] } : {}) });
            this.chars.delete(e.src);
            this.chars.set(file.src, ch);
            body = body.split(link).join(this.markdown(ch));
        }
        return all ? body : null;
    }

    /** Has the pictures in a text ready to go into the Doc. False when one cannot: the note's text is then to be made anew, with its description. */
    async upload(text) {
        const want = [...new Set(text)].filter((ch) => this.entries.has(ch) && !this.uris.has(ch));
        if (!want.length) return true;
        const src = (ch) => this.entries.get(ch).src;
        const got = (await this.source?.upload(want.map(src))) ?? new Map();
        const missing = want.filter((ch) => !got.get(src(ch)));
        for (const ch of want) {
            const { uri, width, height } = got.get(src(ch)) ?? {};
            if (!uri) continue;
            this.uris.set(ch, uri);
            this.sizes.set(ch, { width, height });
        }
        this.fail(missing);
        return !missing.length;
    }

    fail(chars) {
        for (const ch of chars) {
            this.failed.add(this.entries.get(ch).src);
            this.uris.delete(ch);
        }
    }

    /** The requests putting a text with pictures at an index of the Doc: the last piece first, as each goes in at the same place. */
    inserts(index, text) {
        const reqs = [];
        let run = '';
        const end = () => {
            if (run) reqs.push({ insertText: { location: { index }, text: run } });
            run = '';
        };
        for (const ch of text.split('')) {
            if (!this.uris.has(ch)) {
                run += ch;
                continue;
            }
            end();
            reqs.push({ insertInlineImage: { location: { index }, uri: this.uris.get(ch), ...this.sizeOf(ch) } });
        }
        end();
        return reqs.reverse();
    }

    /** The size to give a picture that is only in a table's row, when its own is larger. */
    sizeOf(ch) {
        const { width, height } = this.sizes.get(ch) ?? {};
        if (!width || !height || !this.rows.has(this.entries.get(ch).src)) return {};
        const scale = Math.min(1, IN_ROW.width / width, IN_ROW.height / height);
        const pt = (n) => ({ magnitude: Math.round(n * scale * 100) / 100, unit: 'PT' });
        return scale < 1 ? { objectSize: { width: pt(width), height: pt(height) } } : {};
    }

    /** Notes which objects the requests made. */
    sent(reqs, replies) {
        reqs.forEach((r, i) => {
            const ch = r.insertInlineImage && this.sentAs(r);
            const id = replies?.[i]?.insertInlineImage?.objectId;
            if (!ch || !id) return;
            const e = this.entries.get(ch);
            e.objects.push(id);
            delete e.gone;
        });
    }

    sentAs(request) {
        return [...this.uris].find(([, uri]) => uri === request.insertInlineImage.uri)?.[0];
    }

    /** Google refused these requests. True when it may be for their pictures: they go as their descriptions then. */
    refused(reqs) {
        const chars = [...new Set(reqs.filter((r) => r.insertInlineImage).map((r) => this.sentAs(r)))];
        for (const ch of chars) this.source?.refused?.(this.entries.get(ch).src);
        this.fail(chars);
        return chars.length > 0;
    }

    /** What the link keeps, given the Doc as it is at the end (null: not known). */
    kept(json) {
        const { inline, around } = json ? objectsOf(json) : { inline: new Map(), around: new Map() };
        const images = {};
        const others = new Set(this.others);
        for (const [ch, entry] of this.entries) {
            if (entry.fresh) { // the sync did not get as far as the text
                others.add(entry.objects[0]);
                continue;
            }
            const e = { ...entry };
            if (json) {
                e.objects = e.objects.filter((id) => inline.has(id) || around.has(id));
                if (!e.objects.length && !e.gone) continue; // the note does not have it any more
                const ratio = e.objects.map((id) => inline.get(id) ?? around.get(id)).find(Boolean);
                if (ratio) e.ratio = ratio;
            } else if (!e.objects.length && !e.gone) continue;
            images[ch] = e;
        }
        return { images, otherImages: [...others] };
    }
}
