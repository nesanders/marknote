// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Gets a note's pictures to where Google Docs can fetch them (docs/gdocs.md,
// "Pictures"). The Docs API only takes an address, and the notebook's files are
// private. So they go to Drive in a temporary Doc, from which Google gives
// each an address of its own that works for half an hour; the Doc is deleted
// at the end of the sync. Nothing is ever shared.

const TITLE = 'Marknote pictures (temporary)';
export const TEMPORARY = { marknote: 'temporary-pictures' };
const DIRECT = ['image/png', 'image/jpeg', 'image/gif']; // what Google Docs takes
const MAX_BYTES = 2.5e6; // of one picture as it is; larger ones are made smaller
const MAX_SIDE = 2000; // pixels, then
const MAX_IMPORT = 4e6; // characters in one temporary Doc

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

/** The addresses in a temporary Doc, by the number in the paragraph before each picture. */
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
            if (o?.imageProperties?.contentUri && o.size?.width?.magnitude) out.set(n, o.imageProperties.contentUri);
        }
    }
    return out;
}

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
     */
    for(find, make = prepare) {
        const temporary = [];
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
                        const uri = at.get(srcs.indexOf(src));
                        if (uri) out.set(src, uri);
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
