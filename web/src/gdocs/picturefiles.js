// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Gets a note's pictures to where Google Docs can fetch them, and those added
// in a Doc into the notebook (docs/gdocs.md, "Pictures"). The Docs API only takes an address, and the notebook's files are
// private. So they go to Drive in a temporary Doc, from which Google gives
// each an address of its own that works for half an hour; the Doc is deleted
// at the end of the sync. Nothing is ever shared. The other way, Drive gives the
// Doc as an HTML file with its pictures in it.

const TITLE = 'Marknote pictures (temporary)';
export const TEMPORARY = { marknote: 'temporary-pictures' };
const DIRECT = ['image/png', 'image/jpeg', 'image/gif']; // what Google Docs takes
const MAX_BYTES = 2.5e6; // of one picture as it is; larger ones are made smaller
const MAX_SIDE = 2000; // pixels, then
const MAX_IMPORT = 4e6; // characters in one temporary Doc
const EXTENSIONS = { 'image/png': 'png', 'image/jpeg': 'jpg', 'image/jpg': 'jpg', 'image/gif': 'gif', 'image/webp': 'webp' }; // of files made from a Doc's pictures
const PX = 4 / 3; // pixels of HTML in a point

const escapeHtml = (t) => t.replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;');

const dataUrl = (blob) => new Promise((resolve, reject) => {
    const reader = new FileReader();
    reader.onload = () => resolve(reader.result);
    reader.onerror = () => reject(reader.error);
    reader.readAsDataURL(blob);
});

/** A picture as Google Docs takes it (a data: URL), or null when it cannot be shown. */
export async function prepare(blob) {
    if (DIRECT.includes(blob.type) && blob.size <= MAX_BYTES) return dataUrl(blob);
    const url = URL.createObjectURL(blob);
    try {
        const img = new Image();
        img.src = url;
        await img.decode();
        const [w, h] = [img.naturalWidth || 600, img.naturalHeight || 400]; // (an SVG can lack a size)
        const scale = Math.min(1, MAX_SIDE / Math.max(w, h));
        const canvas = document.createElement('canvas');
        canvas.width = Math.max(1, Math.round(w * scale));
        canvas.height = Math.max(1, Math.round(h * scale));
        const ctx = canvas.getContext('2d');
        ctx.drawImage(img, 0, 0, canvas.width, canvas.height);
        const as = (type) => new Promise((r) => canvas.toBlob(r, type, 0.88));
        let out = blob.type === 'image/jpeg' ? await as('image/jpeg') : await as('image/png');
        if (out.size > MAX_BYTES) {
            ctx.globalCompositeOperation = 'destination-over'; // JPEG has no transparency
            ctx.fillStyle = '#fff';
            ctx.fillRect(0, 0, canvas.width, canvas.height);
            out = await as('image/jpeg');
        }
        return await dataUrl(out);
    } catch {
        return null; // not a picture this browser can read
    } finally {
        URL.revokeObjectURL(url);
    }
}

/** Whether two pictures show the same: Google saves them anew, so their files differ. Null when one cannot be read. */
export async function looksSame(a, b) {
    const N = 32;
    const small = async (blob) => {
        const url = URL.createObjectURL(blob);
        try {
            const img = new Image();
            img.src = url;
            await img.decode();
            const canvas = document.createElement('canvas');
            canvas.width = canvas.height = N;
            const ctx = canvas.getContext('2d');
            ctx.fillStyle = '#fff';
            ctx.fillRect(0, 0, N, N);
            ctx.imageSmoothingQuality = 'high';
            ctx.drawImage(img, 0, 0, N, N);
            return ctx.getImageData(0, 0, N, N).data;
        } finally {
            URL.revokeObjectURL(url);
        }
    };
    try {
        const [x, y] = [await small(a), await small(b)];
        return x.every((v, i) => Math.abs(v - y[i]) < 24);
    } catch {
        return null;
    }
}

/** {uri, width, height} of the pictures in a temporary Doc, by the number in the paragraph before each. */
export function addressesIn(json) {
    const tab = json.tabs?.[0]?.documentTab ?? json;
    const out = new Map();
    let n = -1;
    for (const se of tab.body?.content ?? []) {
        for (const el of se.paragraph?.elements ?? []) {
            const label = /^picture (\d+)$/.exec((el.textRun?.content ?? '').trim());
            if (label) n = Number(label[1]);
            const o = tab.inlineObjects?.[el.inlineObjectElement?.inlineObjectId]?.inlineObjectProperties?.embeddedObject;
            // A picture Google could not read has no size.
            if (o?.imageProperties?.contentUri && o.size?.width?.magnitude) out.set(n, { uri: o.imageProperties.contentUri, width: o.size.width.magnitude, height: o.size.height?.magnitude ?? 0 });
        }
    }
    return out;
}

/**
 * The pictures of a Doc in the HTML that Drive makes of it: object id → {type,
 * data (base64)}. The HTML names no objects, but has them in the Doc's order
 * and size. Suggested ones are not in it. One that could be either of two is
 * left out, as when a header has another one of its size.
 */
export function picturesIn(json, html) {
    const tab = json.tabs?.[0]?.documentTab ?? json;
    const objects = [];
    const add = (id, properties) => {
        const { width, height } = properties?.embeddedObject?.size ?? {};
        if (width?.magnitude && height?.magnitude) objects.push({ id, w: width.magnitude * PX, h: height.magnitude * PX });
    };
    const walk = (content) => {
        for (const se of content ?? []) {
            for (const id of se.paragraph?.positionedObjectIds ?? []) add(id, tab.positionedObjects?.[id]?.positionedObjectProperties);
            for (const { inlineObjectElement: e } of se.paragraph?.elements ?? []) {
                if (e?.inlineObjectId && !e.suggestedInsertionIds?.length) add(e.inlineObjectId, tab.inlineObjects?.[e.inlineObjectId]?.inlineObjectProperties);
            }
            for (const row of se.table?.tableRows ?? []) for (const cell of row.tableCells ?? []) walk(cell.content);
        }
    };
    for (const h of Object.values(tab.headers ?? {})) walk(h.content);
    walk(tab.body?.content);
    for (const f of Object.values(tab.footers ?? {})) walk(f.content);

    const images = [];
    const side = (style, name) => Number(new RegExp(`(?:^|[;\\s])${name}:\\s*([\\d.]+)px`).exec(style ?? '')?.[1] ?? 0);
    // (Around a cropped picture is a box of the size it has in the Doc.)
    for (const [tag, box, type, data] of html.matchAll(/(?:<span style="([^"]*overflow: ?hidden[^"]*)">)?<img [^>]*?src="data:([^";]+);base64,([^"]+)"[^>]*>/g)) {
        const style = box ?? / style="([^"]*)"/.exec(tag)?.[1];
        images.push({ type, data, w: side(style, 'width'), h: side(style, 'height') });
    }
    const out = new Map();
    for (const o of objects) {
        const near = (x) => Math.abs(x.w - o.w) < 0.6 && Math.abs(x.h - o.h) < 0.6;
        const mine = objects.filter(near);
        const there = images.filter(near);
        const found = mine.length === there.length ? there[mine.indexOf(o)] : there.every((x) => x.data === there[0].data) ? there[0] : undefined;
        if (found) out.set(o.id, { type: found.type, data: found.data });
    }
    return out;
}

/** The name for the file of a Doc's picture, the same on every device. */
async function nameOf(docId, objectId) {
    const hash = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(`${docId} ${objectId}`));
    return [...new Uint8Array(hash)].slice(0, 5).map((b) => b.toString(16).padStart(2, '0')).join('');
}

const blobOf = ({ type, data }) => new Blob([Uint8Array.from(atob(data), (c) => c.charCodeAt(0))], { type });

export class PictureFiles {
    /** @param drive a DriveApi, @param docs a DocsApi */
    constructor(drive, docs) {
        this.drive = drive;
        this.docs = docs;
        this.bad = new Set(); // pictures Google did not take: not tried again until the app is opened anew
        this.used = false;
        this.tidied = false; // looked for temporary Docs that an earlier sync left behind
    }

    /**
     * What a sync needs of a note's pictures (./pictures.js).
     * @param find (src) → {md5, blob: async () → Blob} for a file of the notebook, or null
     * @param save async (name, extension, Blob) → {src, md5}: makes a file of a picture from the Doc, next to the note
     */
    for(find, make = prepare, save = null, compare = looksSame) {
        const temporary = [];
        let read = null; // the Doc's pictures: {key, pictures}
        const picturesOf = async (docId, json) => {
            const at = `${docId} ${json.revisionId}`;
            if (read?.key !== at) {
                let pictures = new Map();
                try {
                    pictures = picturesIn(json, await this.drive.exportDoc(docId));
                } catch (e) {
                    // Too large, or not allowed: they stay in the Doc. Anything else: try the sync again later.
                    if (![400, 403, 404, 413].includes(e?.status) || e.temporary) throw e;
                }
                read = { key: at, pictures };
            }
            return read.pictures;
        };
        const web = (src) => /^https?:\/\//i.test(src);
        const file = (src) => (web(src) || /^[a-z][a-z0-9+.-]+:/i.test(src) && !/^file:/i.test(src) ? null : find(src));
        const key = (src) => `${file(src)?.md5 ?? ''} ${src}`;
        return {
            info: (src) => {
                if (this.bad.has(key(src))) return null;
                if (web(src)) return { md5: '' };
                const f = file(src);
                return f ? { md5: f.md5 ?? '' } : null;
            },
            refused: (src) => this.bad.add(key(src)),
            unreadable: (docId, id) => this.bad.has(`${docId} ${id}`),
            same: async (docId, json, id, src) => {
                const f = file(src);
                const picture = f && (await picturesOf(docId, json)).get(id);
                return picture ? compare(await f.blob(), blobOf(picture)) : null;
            },
            receive: save && (async (docId, json, ids, known) => {
                const out = new Map();
                const there = await picturesOf(docId, json);
                const seen = new Map();
                for (const id of known) if (there.has(id)) seen.set(there.get(id).data, id);
                for (const id of ids) {
                    const picture = there.get(id);
                    if (!EXTENSIONS[picture?.type]) {
                        this.bad.add(`${docId} ${id}`);
                        continue;
                    }
                    if (seen.has(picture.data)) {
                        out.set(id, { same: seen.get(picture.data) });
                        continue;
                    }
                    seen.set(picture.data, id);
                    out.set(id, await save(await nameOf(docId, id), EXTENSIONS[picture.type], blobOf(picture)));
                }
                return out;
            }),
            upload: async (srcs) => {
                const out = new Map();
                let html = '';
                let batch = [];
                const send = async () => {
                    if (!batch.length) return;
                    let at = new Map();
                    try {
                        const id = await this.drive.importDoc(TITLE, `<html><body>${html}</body></html>`, TEMPORARY);
                        temporary.push(id);
                        this.used = true;
                        at = addressesIn(await this.docs.get(id));
                    } catch (e) {
                        // Refused (no room on Drive, say): the text goes without them. Anything else: try the sync again later.
                        if (![400, 403, 413].includes(e?.status) || e.temporary) throw e;
                    }
                    for (const src of batch) {
                        const picture = at.get(srcs.indexOf(src));
                        if (picture) out.set(src, picture);
                        else this.bad.add(key(src));
                    }
                    html = '';
                    batch = [];
                };
                for (const [n, src] of srcs.entries()) {
                    if (this.bad.has(key(src))) continue;
                    const f = file(src);
                    const url = web(src) ? src : f && (await make(await f.blob()));
                    if (!url) {
                        this.bad.add(key(src));
                        continue;
                    }
                    if (html.length + url.length > MAX_IMPORT) await send();
                    html += `<p>picture ${n}</p><p><img src="${escapeHtml(url)}"></p>`;
                    batch.push(src);
                }
                await send();
                return out;
            },
            done: async () => {
                // Not worth failing a sync for: one that stays behind goes the next time.
                for (const id of temporary.splice(0)) await this.drive.deleteForever(id).catch(() => (this.tidied = false));
                if (this.tidied || !this.used) return;
                this.tidied = true;
                for (const id of await this.drive.oldFiles(TEMPORARY, 3600).catch(() => [])) await this.drive.deleteForever(id).catch(() => {});
            },
        };
    }
}
