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
const code = (ch) => ch.charCodeAt(0);

/** The pictures in a Doc: {inline, around}, object id → its width by its height (0: not a picture). `around` are those that are not in the running text. */
function objectsOf(json) {
    const tab = json.tabs?.[0]?.documentTab ?? json;
    const shape = (properties) => {
        const e = properties?.embeddedObject;
        const [w, h] = [e?.size?.width?.magnitude, e?.size?.height?.magnitude];
        return e?.imageProperties && w && h ? Math.round((w / h) * 100) / 100 : 0;
    };
    const inline = new Map();
    const around = new Map();
    const walk = (content, into) => {
        for (const se of content ?? []) {
            for (const el of se.paragraph?.elements ?? []) {
                const id = el.inlineObjectElement?.inlineObjectId;
                if (id) into.set(id, shape(tab.inlineObjects?.[id]?.inlineObjectProperties));
            }
            for (const id of se.paragraph?.positionedObjectIds ?? []) around.set(id, shape(tab.positionedObjects?.[id]?.positionedObjectProperties));
            for (const row of se.table?.tableRows ?? []) for (const cell of row.tableCells ?? []) walk(cell.content, around);
        }
    };
    walk(tab.body?.content, inline);
    return { inline, around };
}

const alike = (a, b) => a > 0 && b > 0 && Math.abs(a / b - 1) < 0.03;

export class Pictures {
    /**
     * @param link the note's link; its `images` are {character: {src, alt, md5: [as sent, …], objects: [ids in the Doc], ratio, gone}},
     *        its `otherImages` the ids of pictures only the Doc has
     * @param source where the files come from: {info(src) → {md5} or null, upload(srcs) → Map src → address, refused(src)}
     */
    constructor(link, source, now) {
        this.source = source;
        this.now = now;
        this.entries = new Map(Object.entries(link.images ?? {})
            .filter(([ch, e]) => ch.length === 1 && code(ch) >= FIRST && code(ch) <= LAST && e?.src)
            .sort((a, b) => code(a[0]) - code(b[0]))
            .map(([ch, e]) => [ch, { ...e, objects: [...(e.objects ?? [])] }]));
        this.others = new Set(link.otherImages ?? []);
        this.chars = new Map(); // what project() takes: destination in the note → its character ('': not in the running text of the Doc)
        this.around = new Set(); // characters of pictures the Doc has beside its text
        this.uris = new Map(); // character → where Google can get the picture, in this sync
        this.failed = new Set(); // sources that could not be sent
    }

    /** The character of a Doc's object, or undefined for one the note does not have. */
    charOf(objectId) {
        for (const [ch, e] of this.entries) if (e.objects.includes(objectId)) return ch;
        return undefined;
    }

    /**
     * Finds the pictures in the Doc as it is at the start of a sync. One moved
     * there (cut and pasted, or taken out of the text) is another object with
     * the same shape: it stays the note's picture rather than being deleted.
     */
    find(json) {
        const { inline, around } = objectsOf(json);
        const has = (id) => inline.has(id) || around.has(id);
        const fresh = [...inline, ...around].filter(([id, ratio]) => ratio && this.charOf(id) === undefined && !this.others.has(id));
        const now = this.now();
        for (const [ch, e] of this.entries) {
            const here = e.objects.filter(has);
            const old = e.gone && Date.parse(now) - Date.parse(e.gone) > KEEP_MS;
            for (let missing = old ? 0 : Math.max(1, e.objects.length) - here.length; missing > 0; --missing) {
                const i = fresh.findIndex(([, ratio]) => alike(ratio, e.ratio));
                if (i >= 0) here.push(fresh.splice(i, 1)[0][0]);
            }
            e.objects = here;
            if (here.length) delete e.gone;
            else if (old) this.entries.delete(ch);
            else e.gone ??= now;
            if (here.length && !here.some((id) => inline.has(id))) this.around.add(ch);
        }
        this.others = new Set([...this.others].filter(has).concat(fresh.map(([id]) => id)));
    }

    /** Gives the note's pictures their characters. A picture that changed since it was sent gets a new one: it replaces the old. */
    async assign(body, ...texts) {
        this.chars.clear();
        const found = new Map();
        for (const { src, alt } of project(body).images) if (!found.has(src)) found.set(src, alt);
        const newest = (test) => [...this.entries].filter(([, e]) => test(e)).at(-1)?.[0];
        for (const [src, alt] of found) {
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
            if (md5 && !e.md5?.includes(md5) && !this.around.has(ch)) e.md5 = [...sent, md5];
            this.chars.set(src, this.around.has(ch) ? '' : ch);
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
        return e && `![${e.alt ?? ''}](${/\s/.test(e.src) ? `<${e.src}>` : e.src})`;
    }

    /** Has the pictures in a text ready to go into the Doc. False when one cannot: the note's text is then to be made anew, with its description. */
    async upload(text) {
        const want = [...new Set(text)].filter((ch) => this.entries.has(ch) && !this.uris.has(ch));
        if (!want.length) return true;
        const src = (ch) => this.entries.get(ch).src;
        const got = (await this.source?.upload(want.map(src))) ?? new Map();
        const missing = want.filter((ch) => !got.get(src(ch)));
        for (const ch of want) if (got.get(src(ch))) this.uris.set(ch, got.get(src(ch)));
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
            reqs.push({ insertInlineImage: { location: { index }, uri: this.uris.get(ch) } });
        }
        end();
        return reqs.reverse();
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
        for (const [ch, entry] of this.entries) {
            const e = { ...entry };
            if (json) {
                e.objects = e.objects.filter((id) => inline.has(id) || around.has(id));
                if (!e.objects.length && !e.gone) continue; // the note does not have it any more
                const ratio = e.objects.map((id) => inline.get(id) ?? around.get(id)).find(Boolean);
                if (ratio) e.ratio = ratio;
            } else if (!e.objects.length && !e.gone) continue;
            images[ch] = e;
        }
        return { images, otherImages: [...this.others] };
    }
}
