// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Notebooks on Drive, as Marknote sees them: a folder per notebook, notes as
// Markdown files with YAML front matter, folder icons in ".directory" files.
// Same layout as the desktop app's Google Drive sync.
//
// Edits are conflict-safe (docs/sync.md): a note is overwritten directly only
// if Drive still has the version this device last saw (or one this device
// uploaded itself). If another device changed it meanwhile, the two edits are
// merged; when they overlap, this device's text stays in the note and the
// other device's is saved next to it as "Name (conflict yyyy-MM-dd HHmm).md".
// Earlier texts are kept on this device as snapshots (Version History).
// Offline, saves and new notes wait in an outbox on this device. What is typed
// and not saved yet is kept there too, as a draft, in case the page goes away.
//
// Encrypted notebooks (docs/encryption.md): Drive, this device's cache and the
// outbox only ever hold the encrypted files. Notes are decrypted in memory
// with the notebook key, which is kept only until the notebook is locked or
// the page is closed.

import { AuthError, OfflineError } from './drive.js';
import * as FM from './frontmatter.js';
import { withoutColors } from './colors.js';
import * as Actions from './actions.js';
import * as Vault from './vault.js';
import { md5 as md5Of } from './md5.js';
import { mergeNote } from './merge.js';
import { PictureFiles } from './gdocs/picturefiles.js';

// This device's history of a note (docs/sync.md).
const SHOW_EVERY = 500; // ms between looks of the note list while many notes load
const UPLOADS_KEPT = 50; // md5s of versions this device uploaded
const SNAPSHOTS_KEPT = 50; // earlier texts
const SNAPSHOT_DAYS = 30; // …dropped after this many days (the newest few stay)
const EDIT_SNAPSHOT_EVERY = 10 * 60000; // while typing: at most one snapshot per 10 minutes
const BASES_KEPT = 5; // texts of Drive versions seen last, to merge against

/** The note is in an encrypted notebook that is locked. */
export class LockedError extends Error {
    constructor() {
        super('This notebook is locked.');
    }
}

const NO_VAULT = 'The notebook’s key file (.marknote/vault.json) is missing on Google Drive, so its encrypted notes cannot be read or changed. Restore it from the trash of Google Drive.';

export const NOTE_SUFFIX = '.md';
export const IMAGE_TYPES = { png: 'image/png', jpg: 'image/jpeg', jpeg: 'image/jpeg', gif: 'image/gif', webp: 'image/webp', svg: 'image/svg+xml', avif: 'image/avif', bmp: 'image/bmp' };

export function isImageName(name) {
    const dot = name.lastIndexOf('.');
    return dot > 0 && Object.hasOwn(IMAGE_TYPES, name.slice(dot + 1).toLowerCase());
}

/** A file name as a link target: every path segment URL-encoded. */
export function encodeLinkPath(path) {
    // (Brackets too, which would end the link.)
    return path.split('/').map((seg) => encodeURIComponent(seg).replace(/[!'()*]/g, (c) => `%${c.charCodeAt(0).toString(16).toUpperCase()}`)).join('/');
}

/** A link target back to a path, decoding each segment (also %23, %3F, %2F…). */
export function decodeLinkPath(link) {
    return link.split('/').map((seg) => {
        try {
            return decodeURIComponent(seg);
        } catch {
            return seg;
        }
    }).join('/');
}

/** `name`, or "Name (2).ext", "Name (3).ext"… when `taken(name)` says it is in use. */
export function freeName(name, taken) {
    const clean = name.replaceAll('/', '-').trim() || 'File';
    if (!taken(clean)) return clean;
    const dot = clean.lastIndexOf('.');
    const base = dot > 0 ? clean.slice(0, dot) : clean;
    const ext = dot > 0 ? clean.slice(dot) : '';
    for (let n = 2; ; ++n) {
        const candidate = `${base} (${n})${ext}`;
        if (!taken(candidate)) return candidate;
    }
}

/** Join and normalize "a/b" + "../c" style paths (no leading slash). */
export function joinPath(base, relative) {
    const parts = base ? base.split('/') : [];
    for (const part of relative.split('/')) {
        if (part === '..') parts.pop();
        else if (part && part !== '.') parts.push(part);
    }
    return parts.join('/');
}

/**
 * Where an image link in a note points inside the notebook, as a path relative
 * to the notebook root, or { external } for web URLs. Desktop Marknote writes
 * absolute "file:///home/…/Notes/<Notebook>/…" links; those are mapped by the
 * notebook folder name, else by file name.
 */
export function resolveAssetPath(src, notePath, notebookName, filesByPath) {
    let s = (src ?? '').trim();
    if (/^(https?:|data:image\/)/i.test(s)) return { external: s };
    // A link's own "?query" or "#part" is not part of the file name ("#" and
    // "?" in names are written encoded, as %23 and %3F).
    s = decodeLinkPath(s.replace(/[?#].*$/, ''));
    const noteDir = notePath.split('/').slice(0, -1).join('/');
    if (/^file:/i.test(s) || s.startsWith('/') || /^[a-z]:[\\/]/i.test(s)) {
        const abs = s.replace(/^file:\/\/(localhost)?/i, '').replaceAll('\\', '/');
        const marker = `/${notebookName}/`;
        const at = abs.lastIndexOf(marker);
        if (at >= 0) {
            const rel = abs.slice(at + marker.length);
            if (filesByPath.has(rel)) return { path: rel };
        }
        const base = abs.split('/').pop();
        const sameName = [...filesByPath.keys()].filter((p) => p.split('/').pop() === base);
        if (sameName.length === 1) return { path: sameName[0] };
        const nextToNote = joinPath(noteDir, base);
        return filesByPath.has(nextToNote) ? { path: nextToNote } : { missing: base };
    }
    const rel = joinPath(noteDir, s);
    return filesByPath.has(rel) ? { path: rel } : { missing: s };
}
const NOTEBOOKS_KEY = '__notebooks__';
const ORDER_KEY = 'X-Marknote-Order';

/** Manual order (View › Sort › Manual): listed names first, the rest by title. */
export function sortManual(items, order) {
    const pos = new Map((order ?? []).map((name, i) => [name, i]));
    return [...items].sort((a, b) => {
        const pa = pos.get(a.name) ?? Infinity;
        const pb = pos.get(b.name) ?? Infinity;
        if (pa !== pb) return pa - pb;
        return a.title.toLowerCase() < b.title.toLowerCase() ? -1 : a.title.toLowerCase() > b.title.toLowerCase() ? 1 : 0;
    });
}

/** A conflict copy keeps its note's front-matter id (docs/sync.md): it is never the one a card or the Inbox means. */
export function isConflictCopy(item) {
    return / \(conflict \d{4}-\d{2}-\d{2} \d{4}( \d+)?\)\.md$/.test(item.name);
}

export function noteName(fileName) {
    return fileName.endsWith(NOTE_SUFFIX) ? fileName.slice(0, -NOTE_SUFFIX.length) : fileName;
}

export function isNetworkError(e) {
    return e instanceof OfflineError;
}

/** Errors after which cached data is still shown and edits wait in the outbox. */
export function isRetryable(e) {
    return e instanceof OfflineError || e instanceof AuthError || e?.temporary === true;
}

// Drafts and uploaded offline notes, among the listings on this device.
const DRAFT_KEY = 'draft:'; // + session + ':' + note id
const VAULT_KEY = 'vault:'; // + a notebook's id -> {text: of its vault file, missing: when it was first not on Drive}
const RESTORE_AFTER = 5 * 60000; // ms before a missing vault file is put back
const RENAMED_KEY = 'renamed:'; // + the id a note had before it was on Drive -> {id, md5, at}
const PAGE_LOCK = 'marknote-page-'; // + session: held while that page is open
const LINEAGE_KEPT = 300;
const TRIES_KEPT = 5;

const newStamp = () => Math.random().toString(36).slice(2);

/** A short fingerprint of a text, to recognize it again (53 bits and its length). */
export function fingerprint(text) {
    let a = 0xdeadbeef;
    let b = 0x41c6ce57;
    for (let i = 0; i < text.length; ++i) {
        const c = text.charCodeAt(i);
        a = Math.imul(a ^ c, 2654435761);
        b = Math.imul(b ^ c, 1597334677);
    }
    a = Math.imul(a ^ (a >>> 16), 2246822507) ^ Math.imul(b ^ (b >>> 13), 3266489909);
    b = Math.imul(b ^ (b >>> 16), 2246822507) ^ Math.imul(a ^ (a >>> 13), 3266489909);
    return `${text.length}:${(4294967296 * (2097151 & b) + (a >>> 0)).toString(36)}`;
}

/** [Desktop Entry] values of a .directory file. */
export function parseDirectory(text) {
    const out = {};
    let inEntry = false;
    for (const line of (text ?? '').split(/\r?\n/)) {
        const t = line.trim();
        if (t.startsWith('[')) {
            inEntry = t === '[Desktop Entry]';
            continue;
        }
        const eq = t.indexOf('=');
        if (inEntry && eq > 0) out[t.slice(0, eq).trim()] = t.slice(eq + 1).trim();
    }
    return out;
}

/*
 * KDE config lists, as KConfig writes them: items joined by "," with "\\" and
 * "," escaped, then the whole value escaped again ("\\", "\s", "\n", "\t").
 */
export function parseConfigList(value) {
    // Undo the value escaping.
    let text = '';
    const raw = value ?? '';
    for (let i = 0; i < raw.length; ++i) {
        if (raw[i] === '\\' && i + 1 < raw.length) {
            const c = raw[++i];
            text += { s: ' ', n: '\n', t: '\t', r: '\r', '\\': '\\' }[c] ?? '\\' + c;
        } else {
            text += raw[i];
        }
    }
    // Split the list.
    const items = [];
    let cur = '';
    for (let i = 0; i < text.length; ++i) {
        if (text[i] === '\\' && i + 1 < text.length) {
            cur += text[++i];
        } else if (text[i] === ',') {
            items.push(cur);
            cur = '';
        } else {
            cur += text[i];
        }
    }
    if (cur.length || items.length) items.push(cur);
    return items;
}

export function formatConfigList(items) {
    const joined = items.map((s) => s.replaceAll('\\', '\\\\').replaceAll(',', '\\,')).join(',');
    let out = joined.replaceAll('\\', '\\\\').replaceAll('\n', '\\n').replaceAll('\t', '\\t').replaceAll('\r', '\\r');
    if (out.startsWith(' ')) out = '\\s' + out.slice(1);
    if (out.endsWith(' ')) out = out.slice(0, -1) + '\\s';
    return out;
}

/** Set (or delete, for null) keys in [Desktop Entry], keeping everything else. */
export function editDirectory(text, changes) {
    const lines = (text ?? '').split('\n');
    if (lines.length && lines[lines.length - 1] === '') lines.pop();
    let start = lines.findIndex((l) => l.trim() === '[Desktop Entry]');
    if (start < 0) {
        lines.unshift('[Desktop Entry]');
        start = 0;
    }
    let end = lines.findIndex((l, i) => i > start && l.trim().startsWith('['));
    if (end < 0) end = lines.length;
    for (const [key, value] of Object.entries(changes)) {
        const idx = lines.findIndex((l, i) => i > start && i < end && l.split('=')[0].trim() === key);
        if (idx >= 0) {
            if (value === null || value === '') {
                lines.splice(idx, 1);
                --end;
            } else {
                lines[idx] = `${key}=${value}`;
            }
        } else if (value !== null && value !== '') {
            let at = end;
            while (at - 1 > start && !lines[at - 1].trim()) --at; // before blank lines
            lines.splice(at, 0, `${key}=${value}`);
            ++end;
        }
    }
    return lines.join('\n') + '\n';
}

export function folderIconOf(dir) {
    return dir['X-Marknote-Emoji'] || dir['Icon'] || '';
}

export function conflictName(fileName, siblings, now = new Date()) {
    const p = (n) => String(n).padStart(2, '0');
    const stamp = `${now.getFullYear()}-${p(now.getMonth() + 1)}-${p(now.getDate())} ${p(now.getHours())}${p(now.getMinutes())}`;
    const dot = fileName.lastIndexOf('.');
    const base = dot > 0 ? fileName.slice(0, dot) : fileName;
    const ext = dot > 0 ? fileName.slice(dot) : '';
    let candidate = `${base} (conflict ${stamp})${ext}`;
    for (let n = 2; siblings.has(candidate); ++n) candidate = `${base} (conflict ${stamp} ${n})${ext}`;
    return candidate;
}

/** A file name for a note title: no slashes, unique among siblings. */
export function uniqueName(title, siblings, suffix = NOTE_SUFFIX) {
    const clean = title.replaceAll('/', '-').replace(/^\.+/, '').trim() || 'Untitled';
    let candidate = clean + suffix;
    for (let n = 2; siblings.has(candidate); ++n) candidate = `${clean} ${n}${suffix}`;
    return candidate;
}

export class Library extends EventTarget {
    constructor({ drive, store, rootPath = 'Marknote', extraNotebooks = [], locks = globalThis.navigator?.locks }) {
        super();
        this.drive = drive;
        this.store = store;
        this.locks = locks; // shared by the tabs of this browser (Web Locks)
        this.rootPath = rootPath;
        this.extraNotebooks = extraNotebooks;
        this.notebooks = [];
        this.notebook = null;
        this.items = new Map();
        this.index = null; // while withIndex() runs
        this.files = new Map(); // relative path -> image or attached file in this notebook
        this.blobUrls = new Map(); // file id -> {md5, url (a promise of the object URL)}, of the open notebook
        this.reading = new Map(); // id -> promise of the note text being fetched
        this.texts = new Map(); // id -> note text (this notebook), decrypted
        this.raws = new Map(); // id -> the file as stored (encrypted or not)
        this.vault = null; // { id, md5, data } when this notebook is encrypted
        this.keys = new Map(); // notebook id -> notebook key, in memory only
        this.lastUse = 0;
        this.saveChains = new Map(); // id -> promise of the running upload
        this.saveSeq = new Map(); // id -> number of the newest save
        this.saving = new Map(); // id -> saves started and not finished
        this.apart = new Map(); // id -> other texts of the note that the text here does not have, still to be stored as copies
        this.unsaved = new Map(); // id -> the newest text of them
        this.typing = new Set(); // ids of notes with typing not handed to saveNote yet
        this.merged = new Map(); // id -> {from, to}: a merge made of a save, for saves already waiting behind it
        this.edits = 0; // counts changes made here to the tree…
        this.refreshing = 0; // refreshes going on
        this.lookedAt = 0; // when the last one ended
        this.touched = new Map(); // …id -> the count when it was made, renamed or moved here
        this.trashed = new Map(); // …and when it was trashed here
        this.created = new Map(); // id -> when it was created here (a listing can lack it for a moment)
        this.historyLocks = new Map(); // id -> promise of the running history edit
        // Which uploads, queued edits and drafts are this page's own (all tabs share this device's store).
        this.session = newStamp();
        this.renamedIds = new Map(); // id of a note not on Drive yet -> its id there
        this.waiting = new Map(); // id -> {key, stamp}: the queued edit that the text here is, or was made from
        this.lineage = new Map(); // id -> fingerprints of the texts (as stored) that the text here was made from and that may be on Drive without this page knowing
        this.tried = new Map(); // id -> {merge, ours}: fingerprint of a merge sent to Drive, whose answer may not come back, and the text here it was made from
        this.drafts = new Map(); // id -> number of its newest draft
        this.fileIds = []; // ids from Drive for notes still to be made
        this.online = true;
        this.busy = 0;
        this.pending = 0;
        this.lastError = '';
        this.treeRev = 0; // counts 'tree' events: caches below are valid for one value
        this.memo = { rev: -1 };
    }

    emit(type, detail) {
        if (type === 'tree') this.treeRev += 1;
        this.dispatchEvent(new CustomEvent(type, { detail }));
    }

    // ---- Encryption ----------------------------------------------------------

    get encrypted() {
        return !!this.vault;
    }

    get locked() {
        return !!this.vault && !this.keys.has(this.notebook?.id);
    }

    key() {
        this.lastUse = Date.now();
        return this.notebook ? this.keys.get(this.notebook.id) : undefined;
    }

    /** Plain text of a stored file, or undefined while locked (or undecryptable). */
    async decode(raw, notebookId = this.notebook?.id) {
        if (!Vault.isEncryptedNote(raw)) return raw;
        const key = notebookId === this.notebook?.id ? this.key() : this.keys.get(notebookId);
        if (!key) return undefined;
        try {
            return await Vault.decryptNote(raw, key);
        } catch (e) {
            this.lastError = e.message;
            return undefined;
        }
    }

    /** What to store for a note's text: encrypted in an encrypted notebook. */
    async encode(text, id = null) {
        if (!this.vault) {
            if (this.lacksVault(id)) throw new Error(NO_VAULT);
            return text;
        }
        const key = this.key();
        if (!key) throw new LockedError();
        return Vault.encryptNote(text, key, id ? Vault.envelopeTitle(this.raws.get(id)) : '');
    }

    /** An encrypted note whose notebook has no vault file (any more): saving it would make it readable on Drive. */
    lacksVault(id) {
        return !this.vault && Boolean(id) && Vault.isEncryptedNote(this.raws.get(id));
    }

    async setRaw(id, raw) {
        this.raws.set(id, raw);
        const text = await this.decode(raw);
        if (text === undefined) this.texts.delete(id);
        else this.texts.set(id, text);
        return text;
    }

    isLockedNote(id) {
        return this.locked && Vault.isEncryptedNote(this.raws.get(id));
    }

    async unlock(secret, { recovery = false } = {}) {
        if (!this.vault) return true;
        const key = recovery ? await Vault.unlockWithRecoveryKey(this.vault.data, secret) : await Vault.unlockWithPassword(this.vault.data, secret);
        if (!key) return false;
        this.keys.set(this.notebook.id, key);
        this.lastUse = Date.now();
        for (const [id, raw] of this.raws) await this.setRaw(id, raw);
        for (const item of this.items.values()) if (!item.isFolder) this.applyMeta(item);
        this.emit('tree');
        this.emit('vault');
        if (this.pending) this.flushOutbox().catch(() => {}); // edits that needed the key
        return true;
    }

    /** Forget the keys of all notebooks (or one) and every decrypted text. */
    lock(notebookId = null) {
        const ids = notebookId ? [notebookId] : [...this.keys.keys()];
        if (!ids.length) return;
        // Open editors save now, while the key is still here (synchronous).
        this.emit('before-lock');
        // (Not zeroed: a save that started before locking may still use it.)
        for (const id of ids) this.keys.delete(id);
        if (this.notebook && ids.includes(this.notebook.id)) {
            for (const [id, raw] of this.raws) {
                if (Vault.isEncryptedNote(raw)) this.texts.delete(id);
            }
            for (const item of this.items.values()) {
                if (!item.isFolder && !this.texts.has(item.id)) {
                    item.icon = '';
                    item.tags = [];
                }
            }
        }
        this.emit('tree');
        this.emit('vault');
    }

    /** Lock after this many idle minutes (0: never). Call regularly. */
    autoLock(minutes) {
        if (minutes > 0 && this.keys.size && Date.now() - this.lastUse > minutes * 60000) this.lock();
    }

    /** Look up this notebook's vault file on Drive (two small requests). */
    async refreshVault() {
        const nb = this.notebook;
        const dot = (await this.drive.listChildren(nb.id)).find((f) => f.name === '.marknote' && f.mimeType.endsWith('.folder'));
        const file = dot ? (await this.drive.listChildren(dot.id)).find((f) => f.name === 'vault.json') : null;
        if (this.notebook === nb && (file || !this.vault)) await this.loadVault(file, true);
    }

    /** The vault from a copy of its file; one that cannot be read keeps the notebook locked. */
    vaultFrom(id, md5, text) {
        try {
            return { id, md5, data: Vault.parseVault(text) };
        } catch (e) {
            this.lastError = e.message;
            return { id, md5, data: null };
        }
    }

    async loadVault(file, fetchMissing) {
        const nb = this.notebook;
        const copy = nb && (await this.store.get('listings', VAULT_KEY + nb.id));
        if (this.notebook !== nb) return;
        if (!file) {
            // Not on Drive (any more). Until it is clear that the encryption was removed, the notebook is
            // encrypted: what is typed next must not go up as readable text (settleVault()).
            if (!copy) this.vault = null;
            else this.vault = { ...(this.vault ?? this.vaultFrom('', '', copy.text)), missing: true };
            return;
        }
        const md5 = file.md5Checksum ?? '';
        let text;
        const cached = await this.store.get('content', file.id);
        if (cached && (cached.md5 === md5 || !fetchMissing)) text = cached.text;
        else if (fetchMissing) {
            text = await this.drive.getText(file.id);
            await this.store.set('content', file.id, { md5, text });
        }
        if (text === undefined || this.notebook !== nb) return; // (another notebook was opened meanwhile)
        this.vault = this.vaultFrom(file.id, md5, text);
        if (!nb) return;
        nb.encrypted = true;
        if (this.vault.data && (copy?.text !== text || copy.missing)) await this.store.set('listings', VAULT_KEY + nb.id, { text });
    }

    /**
     * The vault file is not on Drive, and all notes are as they are there. The
     * desktop app removes it when it removes the encryption, after it made
     * every note readable. While a note is still encrypted it was a mistake,
     * or someone who wants to read what comes next: put it back (not at once,
     * another device may be in the middle of removing the encryption).
     */
    async settleVault() {
        const nb = this.notebook;
        const key = VAULT_KEY + nb.id;
        const copy = await this.store.get('listings', key);
        const raws = [...this.items.values()].filter((i) => !i.isFolder).map((i) => this.raws.get(i.id));
        if (!copy || this.notebook !== nb || !this.vault?.missing || raws.includes(undefined)) return;
        if (!raws.some((raw) => Vault.isEncryptedNote(raw))) {
            await this.store.del('listings', key);
            this.keys.delete(nb.id);
            this.vault = null;
            nb.encrypted = false;
            this.emit('vault');
            this.emit('notice', { text: `“${nb.name}” is no longer encrypted: its encryption was removed on another device.` });
            return;
        }
        if (!copy.missing) {
            await this.store.set('listings', key, { ...copy, missing: Date.now() });
        } else if (Date.now() - copy.missing > RESTORE_AFTER) {
            const dot = (await this.drive.listChildren(nb.id)).find((f) => f.name === '.marknote' && f.mimeType.endsWith('.folder')) ?? (await this.drive.createFolder(nb.id, '.marknote'));
            const file = (await this.drive.listChildren(dot.id)).find((f) => f.name === 'vault.json') ?? (await this.drive.createFile(dot.id, 'vault.json', copy.text, 'application/json'));
            if (this.notebook === nb) await this.loadVault(file, true);
        }
    }

    setOnline(online) {
        if (this.online !== online) {
            this.online = online;
            this.emit('status');
        }
    }

    /** Runs something that talks to Drive. ('status' says that it is busy, once for all that run at the same time.) */
    async guard(fn) {
        if (++this.busy === 1) this.emit('status');
        try {
            const r = await fn();
            this.setOnline(true);
            return r;
        } catch (e) {
            if (isNetworkError(e)) this.setOnline(false);
            if (e instanceof AuthError) this.emit('auth-required');
            throw e;
        } finally {
            if (--this.busy === 0) this.emit('status');
        }
    }

    // ---- Notebooks -------------------------------------------------------

    async loadNotebooks() {
        const cached = await this.store.get('listings', NOTEBOOKS_KEY);
        if (cached) {
            this.notebooks = cached;
            this.emit('notebooks');
        }
        try {
            await this.guard(async () => {
                const found = [];
                const rootId = await this.drive.resolvePath(this.rootPath);
                if (rootId) {
                    const children = await this.drive.listChildren(rootId);
                    for (const f of children.filter((c) => c.mimeType.endsWith('.folder'))) {
                        found.push({ id: f.id, name: f.name, path: `${this.rootPath}/${f.name}`, dirFileId: null, dir: {} });
                    }
                }
                for (const path of this.extraNotebooks) {
                    const id = await this.drive.resolvePath(path);
                    if (id && !found.some((n) => n.id === id)) {
                        found.push({ id, name: path.split('/').filter(Boolean).pop(), path, dirFileId: null, dir: {} });
                    }
                }
                await Promise.all(found.map(async (nb) => {
                    const files = await this.drive.listChildren(nb.id);
                    const dirFile = files.find((f) => f.name === '.directory');
                    if (dirFile) {
                        nb.dirFileId = dirFile.id;
                        nb.dir = parseDirectory(await this.drive.getText(dirFile.id));
                    }
                }));
                found.sort((a, b) => a.name.localeCompare(b.name));
                this.notebooks = found;
                await this.store.set('listings', NOTEBOOKS_KEY, found);
                this.emit('notebooks');
            });
        } catch (e) {
            if (!cached || !isRetryable(e)) throw e;
        }
        return this.notebooks;
    }

    async createNotebook(name) {
        return this.guard(async () => {
            const rootId = await this.drive.resolvePath(this.rootPath, true);
            const existing = await this.drive.findFolder(rootId, name);
            if (existing) throw new Error(`A notebook called “${name}” already exists.`);
            await this.drive.createFolder(rootId, name.replaceAll('/', '-'));
            await this.loadNotebooks();
            return this.notebooks.find((n) => n.name === name.replaceAll('/', '-'));
        });
    }

    // ---- Notebook contents ------------------------------------------------

    /** Cached listing first (instant, offline), then Drive. */
    async openNotebook(nb) {
        if (this.notebook) this.emit('flush'); // the open note's typing is saved while its notebook is still here
        this.notebook = nb;
        this.listed = false; // set once a listing (cached or Drive's) told whether it is encrypted
        this.fresh = false; // set once Drive's listing has been applied
        this.items = new Map();
        this.files = new Map();
        this.texts = new Map();
        this.raws = new Map();
        for (const entry of this.blobUrls.values()) this.dropUrl(entry);
        this.blobUrls.clear();
        this.vault = null;
        await this.holdPage();
        await this.recoverDrafts();
        const cached = await this.store.get('listings', nb.id);
        if (cached) {
            // (Kept from before a note became another file?)
            for (const f of cached) {
                const file = await this.store.get('listings', RENAMED_KEY + f.id);
                if (file && !cached.some((o) => o.id === file.id)) Object.assign(f, { id: file.id, md5Checksum: (await this.store.get('content', file.id))?.md5 ?? '' });
                else if (file) f.gone = true;
            }
            await this.applyListing(cached.filter((f) => !f.gone), false);
        }
        try {
            await this.refresh();
        } catch (e) {
            if (!cached || !isRetryable(e)) throw e;
        }
    }

    /** The notes of the other notebooks, as this device knows them (from when they were open here): [{id, title, folder, notebook}]. */
    async notesElsewhere() {
        const out = [];
        for (const nb of this.notebooks) {
            if (nb.id === this.notebook?.id) continue;
            for (const f of (await this.store.get('listings', nb.id)) ?? []) {
                if (f.isFolder || f.gone || !f.name.endsWith(NOTE_SUFFIX)) continue;
                out.push({ id: f.id, title: noteName(f.name), folder: [nb.name, ...f.path.split('/').slice(0, -1)].join('/'), notebook: nb });
            }
        }
        return out;
    }

    async refresh() {
        const nb = this.notebook;
        if (!nb) return;
        ++this.refreshing;
        try {
            await this.flushOutbox();
            await this.guard(async () => {
                const since = this.edits;
                const listing = await this.drive.listTree(nb.id);
                if (this.notebook !== nb) return;
                await this.applyListing(listing, true, since);
                await this.store.set('listings', nb.id, listing);
                if (this.notebook === nb) this.fresh = true;
            });
        } finally {
            --this.refreshing;
            this.lookedAt = Date.now();
        }
    }

    /**
     * Refreshes unless that was done less than `age` ms ago. For the page to
     * call when it comes into view and now and then: quietly, so it does not
     * ask to sign in, and what fails is tried again the next time.
     */
    async lookForChanges(age) {
        if (this.refreshing || Date.now() - this.lookedAt < age || this.drive.token?.() === null) return;
        await this.refresh().catch(() => {});
    }

    /**
     * Build items from a listing; fetch note texts whose md5 changed. Never
     * takes a note back to an older state: a note with a save on its way or
     * waiting keeps this device's text, and a listing older than this device's
     * own upload (Drive's listings can lag behind a write) is not believed.
     * Items already shown are updated in place.
     */
    async applyListing(listing, fetchMissing, since = Infinity) {
        const nb = this.notebook;
        const old = this.items;
        const listed = new Map(); // note id -> {md5, modified} as listed
        const items = new Map();
        const files = new Map();
        const dirFiles = new Map(); // folder id -> .directory file
        await this.loadVault(listing.find((f) => f.path === Vault.VAULT_PATH), fetchMissing);
        if (this.notebook !== nb) return;
        this.listed = true;
        for (const f of listing) {
            if (f.path === Vault.VAULT_PATH) continue;
            if (f.name === '.directory') {
                dirFiles.set(f.parentId, f);
                continue;
            }
            // Images and attachments (anything that is not a note).
            if (!f.isFolder && !f.name.endsWith(NOTE_SUFFIX)) {
                files.set(f.path, { id: f.id, name: f.name, path: f.path, parentId: f.parentId, md5: f.md5Checksum ?? '', mimeType: f.mimeType, size: f.size ? Number(f.size) : null });
                continue;
            }
            if (!f.isFolder && !f.name.endsWith(NOTE_SUFFIX)) continue;
            const fresh = {
                id: f.id,
                notebookId: nb.id,
                name: f.name,
                title: f.isFolder ? f.name : noteName(f.name),
                path: f.path,
                parentId: f.parentId === nb.id ? null : f.parentId,
                driveParentId: f.parentId,
                isFolder: f.isFolder,
                md5: f.md5Checksum ?? '',
                modified: f.modifiedTime ? new Date(f.modifiedTime) : null,
                created: f.createdTime ? new Date(f.createdTime) : null,
                icon: '',
                tags: [],
                dirFileId: null,
            };
            const prev = old.get(f.id);
            if (this.trashed.get(f.id) > since) continue;
            if (prev && this.touched.get(f.id) > since) {
                items.set(f.id, prev); // renamed or moved here after this listing was asked for
            } else if (prev && prev.isFolder === f.isFolder) {
                // Version fields are decided below, per note (an upload may be updating them).
                const { md5, modified, ...rest } = fresh;
                if (f.isFolder) Object.assign(prev, rest, { md5, modified, order: undefined });
                else Object.assign(prev, rest);
                items.set(f.id, prev);
            } else {
                items.set(f.id, fresh);
            }
            if (!f.isFolder) listed.set(f.id, { md5: fresh.md5, modified: fresh.modified, isNew: items.get(f.id) === fresh });
        }
        // Edits waiting on this device (from any tab): this page's own first, else the newest.
        const queued = new Map(); // note id -> op
        for (const { key, value } of await this.store.all('outbox')) {
            const op = { ...value, key };
            const file = await this.store.get('listings', RENAMED_KEY + op.id); // it is another file by now
            if (file && this.items.get(op.id) === undefined) Object.assign(op, { id: file.id, baseMd5: '' });
            if (this.trashed.has(op.id)) continue;
            const other = queued.get(op.id);
            const mine = (o) => (this.waiting.get(o.id)?.key === o.key ? 2 : o.session === this.session ? 1 : 0);
            if (!other || mine(op) - mine(other) > 0 || (mine(op) === mine(other) && op.at >= other.at)) queued.set(op.id, op);
        }
        if (this.notebook !== nb) return;
        for (const { value: op } of await this.store.all('outbox')) {
            // Made on Drive already, only the answer did not come back: it stays the note it is here until that is sorted out (flushCreate()).
            if (op.type === 'create' && op.fileId) {
                items.delete(op.fileId);
                listed.delete(op.fileId);
            }
        }
        // Notes that another tab put on Drive (or made anew) under another id. An edit here goes along.
        const moved = [];
        for (const from of new Set([...old.keys(), ...queued.keys()])) {
            if (items.has(from) || this.renamedIds.has(from) || this.trashed.has(from)) continue;
            const file = await this.store.get('listings', RENAMED_KEY + from);
            if (!file || !items.has(file.id)) continue;
            const to = file.id;
            if (this.isSaving(from) && old.has(from)) {
                // Not while it is being written: at the next listing.
                items.delete(to);
                listed.delete(to);
                items.set(from, old.get(from));
                continue;
            }
            if (old.has(from) && this.items.has(from)) moved.push({ from, to });
            this.renamedIds.set(from, to);
            const op = queued.get(from);
            if (!op) continue;
            queued.delete(from);
            if (queued.has(to)) continue;
            queued.set(to, { ...op, baseMd5: '' });
            if (old.has(to) || !this.waiting.has(from)) continue;
            for (const m of [this.texts, this.raws, this.lineage, this.waiting]) if (m.has(from)) m.set(to, m.get(from));
        }
        if (this.notebook !== nb) return;
        for (const op of queued.values()) {
            // Notes created offline and not uploaded yet, and edited ones that Drive does not list (any more).
            if (op.notebookId === nb.id && !items.has(op.id) && !this.renamedIds.has(op.id)) items.set(op.id, old.get(op.id) ?? this.itemFromOp(op));
        }

        // Keep what was made here after this listing was asked for, or is still being written.
        for (const [id, prev] of old) {
            if (items.has(id) || !this.items.has(id) || this.renamedIds.has(id)) continue;
            const recent = Date.now() - (this.created.get(id) ?? 0) < 60000; // (a listing can lag behind)
            if (this.touched.get(id) > since || recent || this.isSaving(id)) items.set(id, prev);
        }

        const notes = [...items.values()].filter((i) => !i.isFolder);
        const toFetch = [];
        for (const item of notes) {
            const id = item.id;
            // (Notes created offline are not listed: their text is this device's.)
            const l = listed.get(id) ?? { md5: item.md5, modified: item.modified, isNew: !old.has(id) };
            const before = this.texts.get(id);
            const cached = await this.store.get('content', id);
            let op = queued.get(id);
            if (cached?.dirty && !op && !this.isSaving(id)) {
                // Written here offline by an earlier version, which then lost it from its outbox.
                op = { type: 'save', id, notebookId: nb.id, folderId: item.driveParentId, name: item.name, baseMd5: cached.md5, text: cached.text, stamp: newStamp(), at: Date.now(), key: `save:${id}` };
                const { key, ...value } = op;
                await this.store.set('outbox', key, value);
                await this.store.del('content', id);
                await this.countPending();
            }
            if (this.isSaving(id) || op) {
                // A save is on its way or waiting: this device's text and the
                // version it is based on stay (the upload merges if Drive changed).
                if (op) item.pending = true;
                if (l.isNew) item.md5 = op?.baseMd5 ?? cached?.md5 ?? l.md5;
                const raw = op?.text ?? cached?.text;
                if (!this.texts.has(id) && this.unsaved.has(id)) {
                    // Its notebook was left and opened again meanwhile.
                    this.texts.set(id, this.unsaved.get(id));
                    if (raw !== undefined) this.raws.set(id, raw);
                    this.applyMeta(item);
                } else if (!this.texts.has(id) && this.raws.get(id) !== raw && raw !== undefined && (await this.replaceText(item, raw, item.md5, before)) && op) {
                    this.waiting.set(id, { key: op.key, stamp: op.stamp });
                    this.lineage.set(id, [...(op.lineage ?? []), fingerprint(op.text)]);
                }
                continue;
            }
            item.pending = false;
            if (cached && cached.md5 !== l.md5 && (await this.isStaleListing(item, cached.md5, l))) {
                // Drive listed an older version than this device uploaded.
                if (l.isNew) item.md5 = cached.md5;
                if (this.raws.get(id) !== cached.text) await this.replaceText(item, cached.text, cached.md5, before);
                continue;
            }
            if (cached && cached.md5 === l.md5) {
                if (this.raws.get(id) === cached.text) this.setVersion(item, l);
                else await this.replaceText(item, cached.text, l, before);
            } else if (fetchMissing) {
                // Until Drive's text is here, the note stays the version it shows.
                if (l.isNew) item.md5 = cached?.md5 ?? l.md5;
                toFetch.push({ item, l, before, cached });
            } else if (cached) {
                // Stale but better than nothing offline (edits are based on what it is).
                if (l.isNew) item.md5 = cached.md5;
                await this.replaceText(item, cached.text, cached.md5, before);
            }
        }
        const dirsToFetch = [];
        for (const [folderId, file] of dirFiles) {
            const target = folderId === nb.id ? null : items.get(folderId);
            if (!target && folderId !== nb.id) continue;
            const cached = await this.store.get('content', file.id);
            if (cached && cached.md5 === (file.md5Checksum ?? '')) {
                this.applyDirectory(target, file.id, cached.text);
            } else if (fetchMissing) {
                dirsToFetch.push({ target, file });
            } else if (cached) {
                this.applyDirectory(target, file.id, cached.text);
            }
        }
        this.items = items;
        this.files = files;
        for (const item of notes) this.applyMeta(item);
        for (const m of moved) this.emit('replaced', m);
        this.emit('tree');

        if (toFetch.length || dirsToFetch.length) {
            const jobs = [
                ...toFetch.map(({ item, l, before, cached }) => async () => {
                    const { text, ...v } = await this.fetchText(item.id, l.md5);
                    if (v.md5 !== l.md5) l = { ...l, ...v }; // saved again elsewhere since it was listed
                    if (this.notebook !== nb || this.isSaving(item.id) || this.texts.get(item.id) !== before) return; // edited meanwhile: the save merges
                    const fromCache = await this.store.get('content', item.id);
                    if (fromCache?.dirty || (cached && fromCache?.md5 !== cached.md5)) return;
                    if (cached && cached.text !== text) {
                        await this.snapshot(item.id, cached.text, { md5: cached.md5, reason: 'replaced' });
                        await this.rememberBase(item.id, cached.md5, cached.text);
                    }
                    if (await this.replaceText(item, text, l, before)) await this.store.set('content', item.id, { md5: l.md5, text });
                }),
                ...dirsToFetch.map(({ target, file }) => async () => {
                    const text = await this.drive.getText(file.id);
                    await this.store.set('content', file.id, { md5: file.md5Checksum ?? '', text });
                    if (this.notebook === nb) this.applyDirectory(target, file.id, text);
                }),
            ];
            // (One file that cannot be read does not keep the others from loading.)
            const run = (job) => job().catch((e) => {
                if (isRetryable(e)) throw e;
                this.lastError = e.message;
            });
            // Shown as they come, but not after each few: with thousands of notes the page did nothing else.
            let shown = Date.now();
            try {
                for (let i = 0; i < jobs.length; i += 6) {
                    await Promise.all(jobs.slice(i, i + 6).map(run));
                    if (Date.now() - shown < SHOW_EVERY) continue;
                    this.emit('tree');
                    shown = Date.now();
                }
            } finally {
                this.emit('tree');
            }
        }
        if (fetchMissing && this.notebook === nb && this.vault?.missing) await this.settleVault();
    }

    /**
     * A note's text on Drive, and which version that is: {text, md5}, with
     * `modified` when it is not the one asked for, but one saved since.
     */
    async fetchText(id, md5) {
        let modified;
        for (let tries = 0; ; ++tries) {
            const text = await this.drive.getText(id);
            if (md5Of(text) === md5) return { text, md5, ...(modified ? { modified } : {}) };
            const meta = await this.drive.getMeta(id);
            // (The same version still: its bytes are not the UTF-8 of its text, e.g. with a byte order mark.)
            if (meta.md5Checksum === md5 || tries >= 3) return { text, md5: meta.md5Checksum ?? '', ...(modified ? { modified } : {}) };
            md5 = meta.md5Checksum ?? '';
            modified = meta.modifiedTime ? new Date(meta.modifiedTime) : undefined;
        }
    }

    /** Sets which Drive version a note's text is: an md5, or a listing entry {md5, modified}. */
    setVersion(item, v) {
        if (typeof v === 'string') {
            item.md5 = v;
        } else {
            item.md5 = v.md5;
            if (v.modified) item.modified = v.modified;
        }
        this.waiting.delete(item.id);
        this.lineage.delete(item.id);
    }

    /**
     * Puts a stored text in place of a note's text, unless the note was edited
     * since `before` was read (or is being saved). Returns whether it did.
     */
    async replaceText(item, raw, version, before) {
        const text = await this.decode(raw);
        if (this.isSaving(item.id) || this.texts.get(item.id) !== before) return false;
        this.raws.set(item.id, raw);
        if (text === undefined) this.texts.delete(item.id);
        else this.texts.set(item.id, text);
        this.setVersion(item, version);
        this.applyMeta(item);
        return true;
    }

    /**
     * Whether a listing shows an older version of a note than `have`, a
     * version this device uploaded: the listed one is an earlier upload of
     * ours, or was modified before ours.
     */
    async isStaleListing(item, have, listedEntry) {
        const uploads = (await this.history(item.id)).uploads.map((u) => u.md5);
        const mine = uploads.indexOf(have);
        if (mine < 0) return false;
        const listedAt = uploads.indexOf(listedEntry.md5);
        const at = (await this.history(item.id)).uploads[mine].at ?? item.modified;
        if (at && listedEntry.modified) return listedEntry.modified < new Date(at);
        return listedAt >= 0 && listedAt < mine;
    }

    applyDirectory(target, fileId, text) {
        const dir = parseDirectory(text);
        if (target) {
            target.icon = folderIconOf(dir);
            target.dirFileId = fileId;
            target.order = parseConfigList(dir[ORDER_KEY]);
        } else if (this.notebook) {
            this.notebook.dirFileId = fileId;
            this.notebook.dir = dir;
        }
    }

    /** The note whose front-matter id is `noteId` (links use it), or null. */
    findByNoteId(noteId) {
        // Conflict copies keep the note's id: prefer the note itself.
        let copy = null;
        for (const item of this.items.values()) {
            if (item.isFolder || item.noteId !== noteId) continue;
            if (!/ \(conflict \d{4}-\d{2}-\d{2} \d{4}( \d+)?\)\.md$/.test(item.name)) return item;
            copy ??= item;
        }
        return copy;
    }

    /** Things worked out from the tree, kept until the next 'tree' event. */
    cache() {
        if (this.memo.rev !== this.treeRev) this.memo = { rev: this.treeRev };
        return this.memo;
    }

    /** The note a card points to: front-matter id → note (a lookup, not a scan). */
    noteByFrontId(noteId) {
        const c = this.cache();
        if (!c.byFrontId) {
            c.byFrontId = new Map();
            for (const item of this.items.values()) {
                if (item.isFolder || !item.noteId || isConflictCopy(item)) continue;
                if (!c.byFrontId.has(item.noteId)) c.byFrontId.set(item.noteId, item);
            }
        }
        return c.byFrontId.get(noteId) ?? null;
    }

    /** The notebook's Inbox (docs/todo.md): the note with `inbox: true`, the first by path; or null. */
    inboxItem() {
        const c = this.cache();
        if (c.inbox === undefined) {
            let best = null;
            let bestPath = '';
            for (const item of this.items.values()) {
                if (item.isFolder || !item.inbox || isConflictCopy(item)) continue;
                const path = this.pathOf(item.id).toLowerCase();
                if (!best || path < bestPath) [best, bestPath] = [item, path];
            }
            c.inbox = best;
        }
        return c.inbox;
    }

    /** The id of the Inbox while it is empty (it is then hidden from the tree, counts and filter), else null. */
    hiddenInboxId() {
        const c = this.cache();
        if (c.hiddenInbox === undefined) {
            const item = this.inboxItem();
            const text = item && this.texts.get(item.id);
            c.hiddenInbox = item && text !== undefined && Actions.isEmptyInbox(text) ? item.id : null;
        }
        return c.hiddenInbox;
    }

    /** The Inbox, made at the notebook's top level (with one empty to-do block) when there is none. */
    async createInbox() {
        return this.inboxItem() ?? this.createNote(null, Actions.INBOX_TITLE, Actions.newInboxText());
    }

    /**
     * Whether a note's text is Drive's current version: the notebook was
     * refreshed from Drive in this session and nothing is waiting to upload.
     */
    isCurrent(id) {
        const item = this.items.get(id);
        return !!item && this.fresh && this.online && !item.pending && !id.startsWith('local-');
    }

    /** Whether some notes cannot be read until the notebook is unlocked. */
    hasLockedNotes() {
        return [...this.items.values()].some((i) => !i.isFolder && this.isLockedNote(i.id));
    }

    applyMeta(item) {
        const text = this.texts.get(item.id);
        if (text === undefined) return;
        const meta = FM.parse(FM.split(text).raw);
        item.icon = meta.icon;
        item.tags = meta.tags;
        item.noteId = meta.id;
        item.inbox = meta.inbox;
        if (meta.created) item.created = meta.created;
    }

    /** A note that only this device has (yet), from its queued edit. */
    itemFromOp(op) {
        const folderId = op.type === 'create' ? op.parentId ?? op.notebookId : op.folderId ?? op.notebookId;
        return {
            id: op.id, notebookId: op.notebookId, name: op.name, title: noteName(op.name), path: op.name, parentId: folderId === op.notebookId ? null : folderId,
            driveParentId: folderId, isFolder: false, md5: op.baseMd5 ?? '', modified: new Date(op.at),
            created: new Date(op.at), icon: '', tags: [], pending: true,
        };
    }

    children(parentId) {
        if (this.index) return this.index.get(parentId)?.items ?? [];
        return [...this.items.values()].filter((i) => i.parentId === parentId);
    }

    /**
     * Runs something that only looks, and at many items (the note list, its counts), with what each folder holds
     * worked out once: looking through all notes for each of them took seconds with thousands. (Items change in
     * place and in many ways, so this is not kept.)
     */
    withIndex(look) {
        if (this.index) return look();
        const index = new Map();
        for (const item of this.items.values()) {
            let place = index.get(item.parentId);
            if (!place) index.set(item.parentId, (place = { items: [], folders: new Map(), notes: new Set() }));
            place.items.push(item);
            if (!item.isFolder) place.notes.add(noteName(item.name));
            else if (!place.folders.has(item.name)) place.folders.set(item.name, item);
        }
        this.index = index;
        try {
            return look();
        } finally {
            this.index = null;
        }
    }

    // ---- Sub-pages (docs/pages.md): a note's folder of the same name, next to it ----

    /** The sub-pages folder of a note, or null. */
    subpagesFolder(id) {
        const item = this.items.get(id);
        if (!item || item.isFolder) return null;
        const name = noteName(item.name);
        if (this.index) return this.index.get(item.parentId)?.folders.get(name) ?? null;
        return this.children(item.parentId).find((c) => c.isFolder && c.name === name) ?? null;
    }

    /** Whether a folder is some note's sub-pages folder (the tree shows it under that note). */
    isSubpagesFolder(item) {
        if (this.index) return Boolean(item?.isFolder && this.index.get(item.parentId)?.notes.has(item.name));
        return Boolean(item?.isFolder) && this.children(item.parentId).some((c) => !c.isFolder && noteName(c.name) === item.name);
    }

    /** How many notes are under a note (its sub-pages, theirs, and notes in plain folders among them). */
    subpageCount(id) {
        const folder = this.subpagesFolder(id);
        if (!folder) return 0;
        const count = (fid) => this.children(fid).reduce((n, c) => n + (c.isFolder ? count(c.id) : 1), 0);
        return count(folder.id);
    }

    /** The note's sub-pages folder, made if there is none yet. */
    async ensureSubpagesFolder(id) {
        const existing = this.subpagesFolder(id);
        if (existing) return existing;
        const item = this.items.get(id);
        const file = await this.guard(() => this.drive.createFolder(item.parentId ?? this.notebook.id, noteName(item.name)));
        return this.addItem(file, item.parentId);
    }

    /** A new sub-page of a note. */
    async createSubpage(id, title) {
        const folder = await this.ensureSubpagesFolder(id);
        return this.createNote(folder.id, title);
    }

    /** Moves a note or folder under a note (into its sub-pages folder). */
    async moveUnder(id, noteId) {
        const own = this.subpagesFolder(id);
        if (id === noteId || (own && this.isInside(own.id, this.items.get(noteId)?.parentId))) throw new Error('A note cannot be moved under itself.');
        const folder = await this.ensureSubpagesFolder(noteId);
        return this.move(id, folder.id);
    }

    siblingsNames(parentId) {
        return new Set(this.children(parentId).map((i) => i.name));
    }

    tagCounts() {
        const counts = new Map();
        for (const item of this.items.values()) {
            for (const t of item.tags) counts.set(t, (counts.get(t) ?? 0) + 1);
        }
        return [...counts.entries()].map(([name, count]) => ({ name, count })).sort((a, b) => a.name.localeCompare(b.name));
    }

    text(id) {
        return this.texts.get(this.renamedIds?.get(id) ?? id);
    }

    async readNote(id) {
        const item = this.items.get(id);
        if (!item) throw new Error('Note not found');
        if (this.texts.has(id)) return this.texts.get(id);
        if (this.isLockedNote(id)) throw new LockedError();
        // (Asked for again while it is on its way: the same answer.)
        if (!this.reading.has(id)) {
            this.reading.set(id, Promise.resolve().then(() => this.guard(async () => {
                const { text: raw, ...v } = await this.fetchText(id, item.md5);
                this.setVersion(item, v);
                await this.store.set('content', id, { md5: v.md5, text: raw });
                const text = await this.setRaw(id, raw);
                if (text === undefined) throw this.locked ? new LockedError() : new Error(this.lacksVault(id) ? NO_VAULT : this.lastError || 'This note could not be decrypted.');
                this.applyMeta(item);
                return text;
            })).finally(() => this.reading.delete(id)));
        }
        return this.reading.get(id);
    }

    // ---- Images --------------------------------------------------------------

    /** Live path of a note (folders may have been renamed or moved since listing). */
    pathOf(id) {
        const parts = [];
        for (let i = this.items.get(id); i; i = i.parentId ? this.items.get(i.parentId) : null) parts.unshift(i.name);
        return parts.join('/');
    }

    /** The note a relative link from a note points to (docs/pages.md), or null. */
    noteAt(fromId, href) {
        let raw = href.split('#')[0];
        try {
            raw = decodeURIComponent(raw);
        } catch {
            // keep it as written
        }
        const base = this.pathOf(fromId).split('/').slice(0, -1);
        for (const part of raw.split('/')) {
            if (part === '..') base.pop();
            else if (part && part !== '.') base.push(part);
        }
        const path = base.join('/');
        for (const i of this.items.values()) {
            if (i.isFolder) continue;
            const p = this.pathOf(i.id);
            if (p === path || p === path + NOTE_SUFFIX) return i;
        }
        return null;
    }

    resolveImage(noteId, src) {
        return resolveAssetPath(src, this.pathOf(noteId), this.notebook?.name ?? '', this.files);
    }

    /** An image file's content, from this device's cache or Drive. */
    async imageBlob(file) {
        const key = `blob:${file.id}`;
        let blob = null;
        const cached = await this.store.get('content', key);
        if (cached && (cached.md5 === file.md5 || !this.online)) blob = cached.blob;
        if (!blob) {
            blob = await this.guard(() => this.drive.getBlob(file.id));
            const type = IMAGE_TYPES[file.name.split('.').pop().toLowerCase()];
            if (type && blob.type !== type) blob = new Blob([blob], { type });
            await this.store.set('content', key, { md5: file.md5, blob });
        }
        return blob;
    }

    /** An object URL for an image file. */
    imageUrl(file) {
        return this.objectUrl(file.id, file.md5, () => this.imageBlob(file));
    }

    /** One object URL for a file, as long as it stays the same one and its notebook is open: they hold its content in memory. */
    objectUrl(key, md5, blob) {
        const known = this.blobUrls.get(key);
        if (known && known.md5 === md5) return known.url;
        if (known) this.dropUrl(known);
        const entry = { md5, url: blob().then((b) => URL.createObjectURL(b)) };
        this.blobUrls.set(key, entry);
        entry.url.catch(() => this.blobUrls.get(key) === entry && this.blobUrls.delete(key));
        return entry.url;
    }

    dropUrl(entry) {
        entry.url.then((url) => URL.revokeObjectURL(url), () => {});
    }

    /** A note's pictures, for its Google Doc (docs/gdocs.md). */
    picturesOf(noteId) {
        this.pictureFiles ??= new PictureFiles(this.drive, this.docs);
        return this.pictureFiles.for((src) => {
            const { path } = this.resolveImage(noteId, src);
            const file = path && isImageName(path) ? this.files.get(path) : null;
            return file ? { md5: file.md5, blob: () => this.imageBlob(file) } : null;
        }, undefined, (name, ext, blob) => this.addDocPicture(noteId, name, ext, blob));
    }

    /**
     * Stores a picture added in a note's Google Doc next to the note, as
     * "<Note>_<name>.<ext>". Another device may have done so already: it uses
     * the same name. Returns {src (the relative link), md5}.
     */
    async addDocPicture(noteId, name, ext, blob) {
        const note = this.items.get(noteId);
        const file = `${note.title}_${name}.${ext}`.replaceAll('/', '-');
        const path = note.parentId ? `${this.pathOf(note.parentId)}/${file}` : file;
        let entry = this.files.get(path);
        if (!entry) {
            const made = await this.guard(async () => (await this.drive.findFile(note.driveParentId, file)) ?? this.drive.createFile(note.driveParentId, file, blob, blob.type));
            entry = await this.fileAdded(note, file, made, blob);
        }
        return { src: encodeLinkPath(file), md5: entry.md5 };
    }

    /** Takes in an image that was put next to a note on Drive. */
    async fileAdded(note, name, { id, md5Checksum, mimeType }, blob) {
        const path = note.parentId ? `${this.pathOf(note.parentId)}/${name}` : name;
        const entry = { id, name, path, parentId: note.driveParentId, md5: md5Checksum ?? '', mimeType };
        this.files.set(path, entry);
        await this.store.set('content', `blob:${id}`, { md5: entry.md5, blob });
        this.emit('tree');
        return entry;
    }

    /**
     * Store an image next to a note as "<Note>_<timestamp>.<ext>" (the desktop
     * sketch naming) and return the relative link for the note.
     */
    async addImage(noteId, blob, fileName = '') {
        const note = this.items.get(noteId);
        if (note.id.startsWith('local-')) throw new Error('Wait until the note is uploaded before adding images.');
        const fromName = fileName.split('.').pop()?.toLowerCase();
        const fromType = Object.entries(IMAGE_TYPES).find(([, t]) => t === blob.type)?.[0];
        const ext = isImageName(fileName) ? fromName : fromType ?? 'png';
        const names = new Set([...this.files.values()].map((f) => f.path));
        const dir = this.pathOf(note.parentId ?? '') ;
        let name = `${note.title}_${Date.now()}.${ext}`.replaceAll('/', '-');
        while (names.has(dir ? `${dir}/${name}` : name)) name = `${note.title}_${Date.now() + 1}.${ext}`;
        const file = await this.guard(() => this.drive.createFile(note.driveParentId, name, blob, IMAGE_TYPES[ext] ?? blob.type));
        await this.fileAdded(note, name, file, blob);
        return encodeLinkPath(name);
    }

    /**
     * Attaches a file to a note (docs/attachments.md): uploaded next to the
     * note under its own name ("Name (2).ext" when taken). Returns the link
     * target for the note.
     */
    async addAttachment(noteId, file) {
        const note = this.items.get(noteId);
        if (note.id.startsWith('local-')) throw new Error('Wait until the note is uploaded before attaching files.');
        if (!this.online) throw new Error('Attaching files needs a connection.');
        if (/\.md$/i.test(file.name ?? '')) throw new Error('Markdown files are notes: it would show up as a note, not as an attachment.');
        const dir = this.pathOf(note.parentId ?? '');
        const at = (n) => (dir ? `${dir}/${n}` : n);
        const taken = (n) => this.files.has(at(n)) || [...this.items.values()].some((i) => this.pathOf(i.id) === at(n));
        // A leading dot would hide the file (and ".directory" is folder settings).
        const name = freeName((file.name || 'File').replace(/^\.+/, '_'), taken);
        const created = await this.guard(() => this.drive.createFile(note.driveParentId, name, file, file.type || 'application/octet-stream'));
        const path = at(name);
        this.files.set(path, { id: created.id, name, path, parentId: note.driveParentId, md5: created.md5Checksum ?? '', mimeType: created.mimeType, size: file.size ?? null });
        this.emit('tree');
        return { name, link: encodeLinkPath(name) };
    }

    /**
     * What an attachment link points to: {name, size, mimeType, driveUrl,
     * downloadUrl} or {missing}. Demo files have no Drive pages; they download
     * from memory.
     */
    async resolveAttachment(noteId, src) {
        const r = resolveAssetPath(src, this.pathOf(noteId), this.notebook?.name ?? '', this.files);
        if (!r.path) return { missing: r.missing ?? src };
        const f = this.files.get(r.path);
        const info = { name: f.name, size: f.size, mimeType: f.mimeType };
        if (this.drive.fake) {
            info.downloadUrl = await this.objectUrl(`att:${f.id}`, f.md5, () => this.drive.getBlob(f.id));
        } else {
            info.driveUrl = `https://drive.google.com/file/d/${encodeURIComponent(f.id)}/view`;
            info.downloadUrl = `https://drive.google.com/uc?export=download&id=${encodeURIComponent(f.id)}`;
        }
        return info;
    }

    /** What is in an attached file, as bytes. */
    async readAttachment(noteId, src) {
        const r = resolveAssetPath(src, this.pathOf(noteId), this.notebook?.name ?? '', this.files);
        if (!r.path) throw new Error('the file is not in this notebook.');
        const blob = await this.guard(() => this.drive.getBlob(this.files.get(r.path).id));
        return { name: this.files.get(r.path).name, bytes: new Uint8Array(await blob.arrayBuffer()) };
    }

    // ---- Writing -----------------------------------------------------------

    /**
     * Save a note's full text. `from`: the text it was made from, when that may
     * not be the note's text any more (an editor's; a merge can have changed
     * the note meanwhile): what changed since is merged in. Returns {} when it
     * is on Drive, or
     * - {merged: true}: another edit was merged in (the note's text is the merge),
     * - {conflictCopy}: the edits overlapped: this text is the note, the other one the copy,
     * - {recreated: true}: the note was deleted elsewhere and is a new file now,
     * - {queued: true}: kept on this device until Drive can be reached; with
     *   `error` when Drive refused it.
     * Fails only when the text could not be kept on this device either.
     */
    saveNote(id, text, { from } = {}) {
        id = this.currentId(id);
        const item = this.items.get(id);
        if (!item) return Promise.reject(new Error('Note not found'));
        const now = this.texts.get(id);
        const clashes = []; // other texts of the note that could not be merged in
        let joined = false;
        if (from !== undefined && now !== undefined && from !== now && text !== now) {
            const both = mergeNote(from, text, now);
            if (both === null) clashes.push(now);
            else [joined, text] = [both !== text, both];
        }
        if (now === text) {
            // Nothing new; the draft of it goes once the save on its way is done.
            const draft = this.drafts.get(id);
            const saved = this.saving.has(id) ? this.saveChains.get(id).then((r) => r ?? {}) : Promise.resolve({});
            saved.then(() => this.dropDraft(id, draft), () => {});
            return joined ? saved.then((r) => ({ ...r, merged: true })) : saved;
        }
        if (this.vault && !this.key()) return Promise.reject(new LockedError());
        if (this.lacksVault(id)) return Promise.reject(new Error(NO_VAULT));
        // Encrypt with the key as it is now, so locking right after still saves.
        const encoded = this.encode(text, id);
        encoded.catch(() => {});
        const at = Date.now();
        const apart = (n) => this.apart.set(id, (this.apart.get(id) ?? 0) + n);
        apart(clashes.length);
        const draft = this.writeDraft(item, encoded);
        // The text before this edit, now and then, for Version History.
        const before = this.raws.get(id);
        if (before !== undefined) this.snapshot(id, before, { reason: 'edit', every: EDIT_SNAPSHOT_EVERY }).catch(() => {});
        // From here until the upload is done, a refresh leaves this note's text alone.
        this.saving.set(id, (this.saving.get(id) ?? 0) + 1);
        this.unsaved.set(id, text);
        this.texts.set(id, text);
        this.applyMeta(item);
        this.emit('tree');
        // One upload per note at a time, each based on the version the previous
        // one produced; a save superseded while waiting is skipped.
        const seq = (this.saveSeq.get(id) ?? 0) + 1;
        this.saveSeq.set(id, seq);
        return this.inTurn(id, async () => {
            const copies = [];
            const keepCopies = async (sample) => {
                while (clashes.length) {
                    copies.push(await this.keepCopy(this.items.get(this.currentId(id)) ?? item, clashes[0], sample));
                    clashes.shift();
                    apart(-1);
                }
            };
            try {
                let current = this.items.get(this.currentId(id)) ?? item;
                const renamed = this.renamedIds.has(id);
                if (renamed && !this.items.has(this.currentId(id))) {
                    current = item; // (and its notebook was left)
                } else if (renamed) {
                    // It got its id on Drive while this waited, and its newest text went along (becomes()).
                    await keepCopies(await encoded);
                    return await this.saveNote(id, this.texts.get(current.id) ?? text);
                }
                if (this.saveSeq.get(id) !== seq) {
                    await keepCopies(await encoded);
                    return { superseded: true };
                }
                const open = this.isOpenItem(current);
                let raw = await encoded;
                const m = this.merged.get(id); // the note got another device's edit while this waited
                this.merged.delete(id);
                if (m) {
                    const both = mergeNote(m.from, text, m.to);
                    if (both === null) apart(clashes.push(m.to) && 1);
                    else raw = await this.sealLike(raw, both, item.notebookId);
                    if (this.saveSeq.get(id) === seq) {
                        this.unsaved.set(id, both ?? text);
                        if (open) {
                            this.texts.set(id, both ?? text);
                            this.applyMeta(current);
                        }
                    }
                    joined = joined || both !== null;
                }
                if (open) this.raws.set(id, raw);
                try {
                    await keepCopies(raw);
                    const r = await this.upload(current, raw, current.md5, { session: this.session, notebookId: item.notebookId, at, file: this.currentId(current.id) });
                    return { ...r, ...(joined ? { merged: true } : {}), ...(copies.length ? { conflictCopy: copies[0] } : {}) };
                } catch (e) {
                    // (A copy that could not be stored: nothing says what this text was made from, so that the other one is kept later.)
                    await this.queueSave(clashes.length ? { ...current, md5: '' } : current, raw, at, clashes.length ? [] : undefined); // kept on this device; a flush uploads it
                    const later = isRetryable(e) || e instanceof LockedError;
                    if (later) this.flushLater();
                    return { queued: true, ...(later ? {} : { error: e.message }), ...(joined ? { merged: true } : {}), ...(copies.length ? { conflictCopy: copies[0] } : {}) };
                }
            } finally {
                apart(-clashes.length);
                const n = (this.saving.get(id) ?? 1) - 1;
                if (n > 0) this.saving.set(id, n);
                else {
                    this.saving.delete(id);
                    this.unsaved.delete(id);
                    this.merged.delete(id);
                }
                this.emit('tree');
            }
        }).then((r) => {
            if (!r.superseded) this.dropDraft(id, draft); // on Drive, or in the outbox
            return r;
        });
    }

    /** The id a note has now (one made offline gets another once it is on Drive). */
    currentId(id) {
        return this.renamedIds.get(id) ?? id;
    }

    /** Runs a note's saves, uploads and queue changes one after another. */
    inTurn(id, fn) {
        const run = (this.saveChains.get(id) ?? Promise.resolve()).catch(() => {}).then(fn);
        this.saveChains.set(id, run);
        run.catch(() => {});
        return run;
    }

    /** One tab at a time (per name). */
    exclusive(name, fn) {
        return this.locks ? this.locks.request(`marknote-${name}`, fn) : fn();
    }

    /** The texts that the note's text here was made from and that may be on Drive (see upload()). */
    lineageOf(id) {
        return this.lineage.get(id) ?? [];
    }

    addLineage(id, raw) {
        const print = fingerprint(raw);
        this.lineage.set(id, [...this.lineageOf(id).filter((x) => x !== print), print].slice(-LINEAGE_KEPT));
    }

    /** Whether a save of this note has started and not finished. */
    isSaving(id) {
        return this.saving.has(id) || this.typing.has(id);
    }

    // Uploading. An edit is {session, notebookId, lineage}: the page that made
    // it, and fingerprints of earlier texts (as stored) that it was made from and
    // that may have reached Drive without an answer coming back; `at`: when it
    // was made. `file`: the note's id on Drive, which this page may not know yet.
    // `base`, for a note that is another file by now: {id, md5} of the version
    // it was made from, or its text: {raw}. Of a queued edit also its key and stamp.

    /**
     * Upload a note's stored form (raw: encrypted in an encrypted notebook),
     * made from Drive's version baseMd5. Returns {} when it went up as it is,
     * {merged: true} when another device's edit was merged in (the note's text
     * is then the merge), {conflictCopy} when the edits overlapped: this
     * device's text is the note, the other device's is the copy, or
     * {recreated: true} when the note is not on Drive any more: edits win.
     * `still`: asked when it is this tab's turn; false when there is nothing left to do.
     */
    async upload(item, raw, baseMd5, edit, still = null) {
        const id = edit.file ?? item.id;
        if (id.startsWith('local-')) throw new OfflineError('not uploaded yet');
        raw = await this.sealIfNeeded(raw, edit.notebookId);
        edit = { ...edit, file: id, raw, who: edit.session && `${edit.session}/${edit.note ?? item.id}` };
        return this.exclusive(`note-${id}`, async () => {
            if (still && !(await still())) return {};
            return this.guard(async () => {
                const remote = await this.meta(id);
                if (!remote) {
                    const other = await this.store.get('listings', RENAMED_KEY + id); // made anew by another tab
                    if (other && (await this.meta(other.id))) return this.upload(item, raw, baseMd5, { base: { id, md5: baseMd5 }, ...edit, file: other.id }, still);
                    return this.recreate(item, raw, edit);
                }
                // A page's later text is there: this one is part of it.
                if ((await this.history(id)).uploads.some((u) => edit.who && u.by === edit.who && u.made > edit.at)) return {};
                item.name ||= remote.name;
                item.driveParentId ??= remote.parents?.[0];
                const remoteMd5 = remote.md5Checksum ?? '';
                // Drive has another version than this edit is based on?
                if (remoteMd5 !== baseMd5) return this.reconcile(item, raw, baseMd5, remoteMd5, edit);
                await this.put(item, raw, edit);
                return {};
            });
        });
    }

    /** A file's or folder's entry on Drive; null when it is not there or in the trash. */
    async meta(id) {
        try {
            const meta = await this.drive.getMeta(id);
            return meta.trashed ? null : meta;
        } catch (e) {
            if (e.status === 404) return null;
            throw e;
        }
    }

    /**
     * A plain note written before this device knew its notebook was encrypted
     * (e.g. queued offline): encrypt it now, or keep it back while locked.
     */
    async sealIfNeeded(raw, notebookId) {
        if (Vault.isEncryptedNote(raw) || !notebookId) return raw;
        const encrypted = notebookId === this.notebook?.id ? !!this.vault : await this.hasVault(notebookId);
        return encrypted ? this.seal(raw, notebookId) : raw;
    }

    async seal(text, notebookId, title = '') {
        const key = this.keys.get(notebookId);
        if (!key) throw new LockedError();
        return Vault.encryptNote(text, key, title);
    }

    /** A text to store in place of (or next to) `sample`: encrypted if that is. */
    async sealLike(sample, text, notebookId) {
        return Vault.isEncryptedNote(sample) ? this.seal(text, notebookId, Vault.envelopeTitle(sample)) : text;
    }

    /** Whether a notebook that is not open is encrypted, as Drive has it now. */
    async hasVault(notebookId) {
        return this.guard(async () => {
            if (await this.store.get('listings', VAULT_KEY + notebookId)) return true; // (also when the file is missing: settleVault())
            const dot = (await this.drive.listChildren(notebookId)).find((f) => f.name === '.marknote' && f.mimeType.endsWith('.folder'));
            return Boolean(dot && (await this.drive.listChildren(dot.id)).some((f) => f.name === 'vault.json'));
        });
    }

    /** Writes a note's stored form to Drive and remembers that this device did. merge: more than the edit's own text. */
    async put(item, raw, edit, merge = false) {
        const id = edit.file;
        if (edit.stamp === undefined && !merge) {
            // Known to be there only once the answer is back; and what is typed meanwhile is made from it.
            this.addLineage(item.id, raw);
            const key = `${DRAFT_KEY}${this.session}:${item.id}`;
            await this.store.edit('listings', key, (draft) => (draft ? { ...draft, lineage: [...draft.lineage, fingerprint(raw)] } : undefined));
        }
        if (merge) {
            const tried = { merge: fingerprint(raw), ours: edit.raw };
            if (edit.stamp === undefined) this.tried.set(item.id, tried);
            else if (edit.key) await this.store.edit('outbox', edit.key, (op) => (op && (op.stamp ?? null) === edit.stamp ? { ...op, tried } : undefined));
        }
        const file = await this.drive.updateFile(id, raw);
        const md5 = file.md5Checksum ?? '';
        const prev = await this.store.get('content', id);
        if (prev && !prev.dirty && prev.md5 && prev.md5 !== md5) await this.rememberBase(id, prev.md5, prev.text);
        await this.store.set('content', id, { md5, text: raw });
        await this.recordUpload(id, md5, file.modifiedTime ?? null, merge ? null : edit.who, edit.at);
        await this.settle(item, { md5, modified: file.modifiedTime ? new Date(file.modifiedTime) : new Date() }, raw, edit);
    }

    /**
     * Drive's version of a note is now `version`, with this stored form, made
     * of `edit`. The note on this page follows, unless it holds another edit
     * that waits for its own upload. A queued edit that is part of it is done.
     */
    async settle(item, version, raw, edit) {
        const id = item.id;
        const nb = edit.notebookId;
        const open = this.items.get(id);
        const mine = this.isMine(id, edit);
        if (!mine && (this.waiting.has(id) || (!open && this.saving.has(id)))) return;
        for (const it of new Set([item, open])) if (it) Object.assign(it, version, { pending: false });
        const before = mine ? edit.raw : open ? this.raws.get(id) : undefined;
        if (open && before === raw) this.raws.set(id, raw);
        if (before !== raw && (open || before !== undefined)) {
            const was = await this.decode(before, nb);
            const plain = await this.decode(raw, nb);
            // What was typed meanwhile takes this in when it is saved.
            if (this.saving.has(id) && was !== undefined && plain !== undefined) this.merged.set(id, { from: was, to: plain });
            if (open && this.isOpenItem(open)) {
                this.raws.set(id, raw);
                if (plain === undefined) this.texts.delete(id);
                else this.texts.set(id, plain);
                this.applyMeta(open);
            }
        }
        if (!mine) return;
        this.lineage.set(id, [fingerprint(raw)]);
        this.tried.delete(id);
        await this.clearQueued(id);
    }

    /** Whether this note is in the open notebook (not a queued save from another one). */
    isOpenItem(item) {
        return this.items.get(item.id) === item;
    }

    /** Another device changed the note since `baseMd5`: merge, or keep both. */
    async reconcile(item, ours, baseMd5, remoteMd5, edit) {
        const nb = edit.notebookId;
        const id = edit.file;
        const { text: theirs, md5: theirMd5 } = await this.fetchText(id, remoteMd5);
        remoteMd5 = theirMd5;
        const oursPlain = await this.decode(ours, nb);
        const theirsPlain = theirs === ours ? oursPlain : await this.decode(theirs, nb);
        const adoptTheirs = async () => {
            await this.store.set('content', id, { md5: remoteMd5, text: theirs });
            await this.settle(item, { md5: remoteMd5 }, theirs, edit);
        };
        if (theirs === ours || (theirsPlain !== undefined && theirsPlain === oursPlain)) {
            await adoptTheirs();
            return {};
        }
        // A text that this one was made from: this page's last upload, or one that got no answer (or it is in a copy already).
        if ((edit.lineage ?? this.lineageOf(item.id)).includes(fingerprint(theirs))) {
            await this.put(item, ours, edit);
            return {};
        }
        // Without the key there is no telling what changed: wait until the notebook is unlocked.
        if ((oursPlain === undefined || theirsPlain === undefined) && !this.keys.has(nb)) throw new LockedError();
        await this.snapshot(id, theirs, { md5: remoteMd5, reason: 'other-device' });
        // A three-way merge with the version both edits started from.
        // (Drive may already have our merge of an earlier text of ours, only its answer got lost: then that text is what both have in common.)
        const tried = edit.stamp === undefined ? this.tried.get(item.id) : edit.tried;
        const baseRaw = tried?.merge === fingerprint(theirs) ? tried.ours : edit.base?.raw ?? (await this.baseText(edit.base?.id ?? id, edit.base?.md5 ?? baseMd5));
        const basePlain = baseRaw === undefined ? undefined : await this.decode(baseRaw, nb);
        const merged = [basePlain, oursPlain, theirsPlain].includes(undefined) ? null : mergeNote(basePlain, oursPlain, theirsPlain);
        if (merged !== null) {
            if (merged === theirsPlain) {
                await adoptTheirs();
                return { merged: true };
            }
            const raw = await this.sealLike(Vault.isEncryptedNote(ours) ? ours : theirs, merged, nb);
            await this.snapshot(id, ours, { reason: 'before-merge' });
            await this.put(item, raw, edit, true);
            return { merged: true };
        }
        // The edits overlap: this device's text stays in the note (what is on
        // screen), the other device's version is saved next to it.
        const open = this.isOpenItem(item);
        const name = conflictName(item.name, open ? this.siblingsNames(item.parentId) : new Set());
        const copy = await this.drive.createFile(item.driveParentId, name, theirs);
        const copyItem = open ? this.addItem(copy, item.parentId, theirs, theirsPlain) : { ...copy, title: noteName(copy.name) };
        // (If the next step fails, trying again makes no second copy.)
        if (edit.session === this.session) this.addLineage(item.id, theirs);
        if (edit.key) await this.store.edit('outbox', edit.key, (op) => (op ? { ...op, lineage: [...(op.lineage ?? []), fingerprint(theirs)] } : undefined));
        await this.put(item, ours, edit);
        return { conflictCopy: copyItem };
    }

    /** The note was deleted elsewhere while it was edited here: edits win, as on the desktop. It is a new file. */
    async recreate(item, raw, edit) {
        const folder = item.driveParentId && item.driveParentId !== edit.notebookId ? await this.meta(item.driveParentId) : null;
        const folderId = folder?.id ?? edit.notebookId;
        if (!folderId) throw new Error('This note is not on Google Drive any more.');
        const parentId = folderId === edit.notebookId ? null : folderId;
        const names = edit.notebookId === this.notebook?.id ? this.siblingsNames(parentId) : new Set();
        if (this.items.get(item.id)?.parentId === parentId) names.delete(item.name);
        const file = await this.drive.createFile(folderId, uniqueName(noteName(item.name || 'Untitled'), names), raw);
        if (edit.file !== item.id) await this.store.set('listings', RENAMED_KEY + edit.file, { id: file.id, at: Date.now() });
        await this.becomes(item.id, file, raw, { ...edit, parentId });
        return { recreated: true };
    }

    /** Whether the text here (of note id) is that edit, or was made from it; else an edit that waits is another one. */
    isMine(id, edit) {
        if (edit.stamp === undefined) return edit.session === this.session;
        const waiting = this.waiting.get(id);
        return Boolean(waiting) && (waiting.stamp ?? null) === edit.stamp;
    }

    /**
     * A note that Drive did not have (made offline, or deleted elsewhere) is a
     * file now, made of `edit`. Other edits still under the old id, from any
     * tab, follow it (flushSave()). `rest`: {key, stamp} of the queued edit that
     * has what the file does not have yet of this one. `changed`: someone else
     * changed the file already.
     */
    async becomes(from, file, raw, { parentId, rest = null, changed = false, ...edit }) {
        const md5 = file.md5Checksum ?? '';
        await this.store.set('content', file.id, { md5, text: raw });
        await this.store.set('listings', RENAMED_KEY + from, { id: file.id, at: Date.now() });
        await this.recordUpload(file.id, md5, file.modifiedTime ?? null, edit.session && `${edit.session}/${from}`, edit.at);
        await this.store.del('content', from);
        await this.relist(edit.notebookId, parentId ?? edit.notebookId, file, from);
        const mine = this.isMine(from, edit);
        if (mine && !changed) this.addLineage(from, raw);
        const waiting = mine ? rest : this.waiting.get(from); // this page shows an edit that has not gone up
        if (mine) await this.clearQueued(from);
        const sent = await this.decode(raw);
        const was = await this.decode(this.raws.get(from));
        this.renamedIds.set(from, file.id);
        if (this.notebook?.id !== edit.notebookId || !this.items.has(from)) return;
        const now = this.texts.get(from);
        const [ownRaw, lineage] = [this.raws.get(from), this.lineageOf(from)];
        const listed = this.items.has(file.id); // (made by an earlier try: a listing had it already)
        for (const m of [this.items, this.texts, this.raws, this.lineage, this.waiting]) m.delete(from);
        if (this.typing.delete(from)) this.typing.add(file.id);
        const item = listed ? this.items.get(file.id) : this.addItem(file, parentId, raw, sent);
        if (waiting && !listed) {
            item.pending = true;
            if (!mine) item.md5 = '';
            this.waiting.set(file.id, waiting);
            this.lineage.set(file.id, lineage);
            this.raws.set(file.id, ownRaw);
            if (was !== undefined) this.texts.set(file.id, was);
        }
        this.emit('replaced', { from, to: file.id });
        // Written meanwhile.
        if (now !== undefined && now !== was) this.saveNote(file.id, now, { from: was }).catch(() => {});
    }

    /** A new file (in place of note `from`, if any) in this device's copy of the listing, to be there offline. */
    async relist(notebookId, folderId, file, from = null) {
        await this.store.edit('listings', notebookId, (listing) => {
            if (!listing) return undefined;
            const folder = listing.find((f) => f.id === folderId);
            const path = folder ? `${folder.path}/${file.name}` : file.name;
            return [...listing.filter((f) => f.id !== from && f.id !== file.id), { ...file, path, parentId: folderId, isFolder: false }];
        });
    }

    /** Another version of a note that could not be merged into it, saved next to it. */
    async keepCopy(item, text, sample) {
        const names = this.isOpenItem(item) ? this.siblingsNames(item.parentId) : new Set();
        const raw = await this.sealLike(sample, text, item.notebookId);
        return this.addNote({ notebookId: item.notebookId, folderId: item.driveParentId, name: conflictName(item.name, names), raw, text });
    }

    // ---- This device's history of a note (docs/sync.md) -------------------

    async history(id) {
        await this.historyLocks.get(id);
        const h = (await this.store.get('history', id)) ?? {};
        h.uploads ??= [];
        h.snapshots ??= [];
        return h;
    }

    /** Changes a note's history record (one change at a time per note). */
    editHistory(id, edit) {
        const run = (this.historyLocks.get(id) ?? Promise.resolve()).then(async () => {
            const h = (await this.store.get('history', id)) ?? {};
            h.uploads ??= [];
            h.snapshots ??= [];
            const r = await edit(h);
            await this.store.set('history', id, h);
            return r;
        });
        this.historyLocks.set(id, run.catch(() => {}));
        return run;
    }

    /**
     * by: whose edit it is, as <page>/<the note's id there> (null: a merge, which
     * has more in it than what was written there); made: when, by this device's clock.
     */
    recordUpload(id, md5, at = null, by = `${this.session}/${id}`, made = Date.now()) {
        if (!md5) return Promise.resolve();
        return this.editHistory(id, (h) => {
            h.uploads = [...h.uploads.filter((u) => u.md5 !== md5), { md5, by, at, made }].slice(-UPLOADS_KEPT);
        });
    }

    /**
     * Keeps an earlier text of a note (its stored form). The same text is kept
     * once (at its latest time). `every`: skip when the newest snapshot is
     * younger than this many milliseconds. md5: Drive's version, if it is one.
     */
    snapshot(id, raw, { md5 = '', reason = '', every = 0 } = {}) {
        if (typeof raw !== 'string' || id.startsWith('local-')) return Promise.resolve();
        return this.editHistory(id, (h) => {
            const now = Date.now();
            const last = h.snapshots.at(-1);
            if (every && last && now - last.at < every) return;
            const same = h.snapshots.find((x) => x.raw === raw);
            h.snapshots = h.snapshots.filter((x) => x !== same);
            h.snapshots.push({ at: now, raw, md5: md5 || same?.md5 || '', reason: same && !reason ? same.reason : reason });
            const cutoff = now - SNAPSHOT_DAYS * 86400000;
            h.snapshots = h.snapshots.filter((x, i, all) => x.at >= cutoff || i >= all.length - 5).slice(-SNAPSHOTS_KEPT);
        });
    }

    /** Keeps the text of a Drive version of a note, to merge edits based on it. */
    rememberBase(id, md5, raw) {
        if (!md5 || typeof raw !== 'string') return Promise.resolve();
        return this.editHistory(id, (h) => {
            h.bases = [...(h.bases ?? []).filter((b) => b.md5 !== md5), { md5, raw }].slice(-BASES_KEPT);
        });
    }

    /** The stored form of Drive's version md5 of a note, if this device still has it. */
    async baseText(id, md5) {
        if (!md5) return undefined;
        const cached = await this.store.get('content', id);
        if (cached && !cached.dirty && cached.md5 === md5) return cached.text;
        const h = await this.history(id);
        return (h.bases ?? []).find((b) => b.md5 === md5)?.raw ?? h.snapshots.findLast((x) => x.md5 === md5)?.raw;
    }

    /**
     * A note's earlier versions, newest first: snapshots on this device
     * ({source: 'device', at, reason, raw}) and Drive's revisions
     * ({source: 'drive', at, user, revisionId}). driveError: why Drive's could
     * not be listed.
     */
    async versions(id) {
        const local = (await this.history(id)).snapshots.map((x) => ({ source: 'device', at: new Date(x.at), reason: x.reason, raw: x.raw, key: `d${x.at}` }));
        let drive = [];
        let driveError = '';
        if (id.startsWith('local-')) {
            driveError = 'This note is not on Google Drive yet.';
        } else if (!this.drive.listRevisions) {
            driveError = 'Not available.';
        } else {
            try {
                const revs = await this.guard(() => this.drive.listRevisions(id));
                drive = revs.map((r) => ({ source: 'drive', at: new Date(r.modifiedTime), user: r.lastModifyingUser?.displayName ?? '', revisionId: r.id, keepForever: !!r.keepForever, key: `r${r.id}` }));
            } catch (e) {
                driveError = isRetryable(e) ? 'Google Drive’s versions need a connection.' : e.message;
            }
        }
        return { versions: [...local, ...drive].sort((a, b) => b.at - a.at), driveError };
    }

    /** The text of a version from versions(). Throws LockedError while its notebook is locked. */
    async versionText(id, v) {
        const raw = v.source === 'drive' ? await this.guard(() => this.drive.getRevisionText(id, v.revisionId)) : v.raw;
        const text = await this.decode(raw);
        if (text === undefined) throw this.locked ? new LockedError() : new Error(this.lastError || 'This version could not be decrypted.');
        return text;
    }

    /**
     * Makes an earlier text the note's text, with a normal save. The current
     * text is kept as a snapshot first, so restoring can be undone.
     */
    async restoreVersion(id, text) {
        this.emit('flush'); // open editors save what is typed first
        await (this.saveChains.get(id) ?? Promise.resolve()).catch(() => {});
        const current = this.raws.get(id);
        if (current !== undefined) await this.snapshot(id, current, { reason: 'before-restore' });
        return this.saveNote(id, text);
    }

    /** A new note next to this one holding an earlier text: "Title (version yyyy-MM-dd HHmm)". */
    async saveVersionAsCopy(id, text, at = new Date()) {
        const item = this.items.get(id);
        const p = (n) => String(n).padStart(2, '0');
        const stamp = `${at.getFullYear()}-${p(at.getMonth() + 1)}-${p(at.getDate())} ${p(at.getHours())}${p(at.getMinutes())}`;
        const name = uniqueName(`${item.title} (version ${stamp})`, this.siblingsNames(item.parentId));
        // A note of its own: links to the note keep going to the note.
        const { raw: fm, body, present } = FM.split(text);
        const plain = present && FM.value(fm, 'id') ? FM.join(FM.setValue(fm, 'id', FM.newId()), body) : text;
        const raw = await this.encode(plain);
        return this.addNote({ notebookId: item.notebookId, folderId: item.driveParentId, name, raw, text: plain });
    }

    /** text: the stored form; plain: its decrypted text (defaults to text). */
    addItem(file, parentId, text, plain = text) {
        const item = {
            id: file.id, notebookId: this.notebook.id, name: file.name, title: file.mimeType?.endsWith('.folder') ? file.name : noteName(file.name),
            path: file.name, parentId, driveParentId: parentId ?? this.notebook.id,
            isFolder: file.mimeType?.endsWith('.folder') ?? false, md5: file.md5Checksum ?? '',
            modified: file.modifiedTime ? new Date(file.modifiedTime) : new Date(),
            created: file.createdTime ? new Date(file.createdTime) : new Date(), icon: '', tags: [],
        };
        this.items.set(item.id, item);
        this.touched.set(item.id, ++this.edits);
        this.created.set(item.id, Date.now());
        if (text !== undefined) {
            this.raws.set(item.id, text);
            if (plain !== undefined) this.texts.set(item.id, plain);
            this.store.set('content', item.id, { md5: item.md5, text });
            this.applyMeta(item);
        }
        this.emit('tree');
        return item;
    }

    async createNote(parentId, title, initialText = null) {
        if (!this.vault && !this.listed) await this.refreshVault().catch((e) => {
            if (!isRetryable(e)) throw e;
        });
        const name = uniqueName(title, this.siblingsNames(parentId));
        const text = initialText ?? FM.join(FM.initialRaw(new Date()), `# ${noteName(name)}\n`);
        return this.addNote({ notebookId: this.notebook.id, folderId: parentId ?? this.notebook.id, name, raw: await this.encode(text), text });
    }

    /** Makes a note's file on Drive, or queues it. Returns its item. */
    async addNote({ notebookId, folderId, name, raw, text }) {
        const parentId = folderId === notebookId ? null : folderId;
        const op = { type: 'create', id: `local-${FM.newId()}`, notebookId, parentId, name, text: raw, session: this.session, stamp: newStamp(), at: Date.now() };
        try {
            const file = await this.guard(async () => {
                op.fileId = await this.newFileId();
                op.sent = [raw]; // (made or not, if no answer comes back: the next try finds out)
                return this.drive.createFile(folderId, name, raw, undefined, op.fileId);
            });
            await this.recordUpload(file.id, file.md5Checksum ?? '', file.modifiedTime ?? null);
            await this.store.set('content', file.id, { md5: file.md5Checksum ?? '', text: raw });
            await this.relist(notebookId, folderId, file);
            if (this.notebook?.id !== notebookId) return { ...file, title: noteName(file.name) };
            return this.addItem(file, parentId, raw, text);
        } catch (e) {
            if (!isRetryable(e)) throw e;
            await this.store.set('outbox', op.id, op);
            const item = this.itemFromOp(op);
            if (this.notebook?.id === notebookId) {
                this.items.set(item.id, item);
                this.raws.set(item.id, raw);
                this.texts.set(item.id, text);
                this.applyMeta(item);
            }
            this.addLineage(item.id, raw);
            await this.countPending();
            this.flushLater();
            this.emit('tree');
            return item;
        }
    }

    /** An id for a file to be made, so that a try that got no answer can be repeated. */
    async newFileId() {
        if (!this.fileIds.length && this.drive.generateIds) this.fileIds = [...(await this.drive.generateIds(10))];
        return this.fileIds.shift();
    }

    async createFolder(parentId, title) {
        const name = uniqueName(title, this.siblingsNames(parentId), '');
        const file = await this.guard(() => this.drive.createFolder(parentId ?? this.notebook.id, name));
        return this.addItem(file, parentId);
    }

    async rename(id, title) {
        const item = this.items.get(id);
        const names = this.siblingsNames(item.parentId);
        names.delete(item.name);
        const sub = this.subpagesFolder(id);
        if (sub) names.delete(sub.name);
        const name = uniqueName(title, names, item.isFolder ? '' : NOTE_SUFFIX);
        if (name === item.name) return item;
        if (sub && names.has(noteName(name))) throw new Error(`A folder “${noteName(name)}” already exists here.`);
        await this.guard(() => this.drive.rename(id, name));
        if (sub) {
            // Its sub-pages folder follows (docs/pages.md).
            await this.guard(() => this.drive.rename(sub.id, noteName(name)));
            const order = this.orderOf(item.parentId);
            if (order.includes(sub.name)) await this.editFolderDirectory(item.parentId, { [ORDER_KEY]: formatConfigList(order.map((n) => (n === sub.name ? noteName(name) : n))) }).catch(() => {});
            sub.name = noteName(name);
            sub.title = sub.name;
            this.reindexFiles();
        }
        const order = this.orderOf(item.parentId);
        if (order.includes(item.name)) {
            const next = order.map((n) => (n === item.name ? name : n));
            item.name = name;
            await this.editFolderDirectory(item.parentId, { [ORDER_KEY]: formatConfigList(next) }).catch(() => {});
        }
        item.name = name;
        this.touched.set(id, ++this.edits);
        if (sub) this.touched.set(sub.id, this.edits);
        item.title = item.isFolder ? name : noteName(name);
        if (item.isFolder) this.reindexFiles();
        this.emit('tree');
        return item;
    }

    /** Images and attachments are found by path: after a folder rename or move, rebuild their paths. */
    reindexFiles() {
        const files = new Map();
        for (const f of this.files.values()) {
            const dir = !f.parentId || f.parentId === this.notebook?.id ? '' : this.pathOf(f.parentId);
            const path = dir ? `${dir}/${f.name}` : f.name;
            files.set(path, { ...f, path });
        }
        this.files = files;
    }

    isInside(id, folderId) {
        for (let p = folderId; p; p = this.items.get(p)?.parentId) {
            if (p === id) return true;
        }
        return false;
    }

    /**
     * The files next to a note that only it links to (attachments, images):
     * they move with the note, so its relative links keep working. Files that
     * another note in the same folder also links to stay.
     */
    ownFiles(id) {
        const item = this.items.get(id);
        const text = this.texts.get(id);
        if (!item || item.isFolder || text === undefined) return [];
        const notePath = this.pathOf(id);
        const dirOf = (p) => p.split('/').slice(0, -1).join('/');
        const targets = (t) => [...(t ?? '').matchAll(/\]\(\s*(<[^>\n]+>|[^\s)]+)/g)].map((m) => m[1].replace(/^<|>$/g, ''));
        const resolve = (src, path) => resolveAssetPath(src, path, this.notebook?.name ?? '', this.files).path;
        const mine = new Set(targets(text).map((src) => resolve(src, notePath)).filter((p) => p && dirOf(p) === dirOf(notePath)));
        for (const other of this.items.values()) {
            if (other.id === id || other.isFolder || other.parentId !== item.parentId) continue;
            for (const src of targets(this.texts.get(other.id))) mine.delete(resolve(src, this.pathOf(other.id)));
        }
        return [...mine].map((p) => this.files.get(p)).filter(Boolean);
    }

    async move(id, toParentId) {
        const item = this.items.get(id);
        if (item.parentId === toParentId) return item;
        if (item.isFolder && this.isInside(id, toParentId)) throw new Error('A folder cannot be moved into itself.');
        const names = this.siblingsNames(toParentId);
        if (names.has(item.name)) throw new Error(`“${item.title}” already exists there.`);
        const sub = this.subpagesFolder(id);
        if (sub && this.isInside(sub.id, toParentId)) throw new Error('A note cannot be moved under itself.');
        if (sub && names.has(sub.name)) throw new Error(`A folder “${sub.name}” already exists there.`);
        const to = toParentId ?? this.notebook.id;
        // A note's own attachments and images go with it (unless the name is taken there).
        const destDir = toParentId ? this.pathOf(toParentId) : '';
        const own = this.ownFiles(id).filter((f) => !this.files.has(destDir ? `${destDir}/${f.name}` : f.name) && !names.has(f.name));
        await this.guard(() => this.drive.move(id, item.driveParentId, to));
        item.parentId = toParentId;
        item.driveParentId = to;
        this.touched.set(id, ++this.edits);
        if (sub) {
            // Its sub-pages go with it.
            await this.guard(() => this.drive.move(sub.id, sub.driveParentId, to));
            sub.parentId = toParentId;
            sub.driveParentId = to;
            this.touched.set(sub.id, ++this.edits);
        }
        for (const f of own) {
            try {
                await this.guard(() => this.drive.move(f.id, f.parentId, to));
                f.parentId = to;
            } catch {
                // the note moved; this file stays where it was
            }
        }
        if (item.isFolder || sub || own.length) this.reindexFiles();
        this.emit('tree');
        item.movedFiles = own.length;
        return item;
    }

    async trash(id) {
        this.emit('flush'); // what is typed goes with it
        await (this.saveChains.get(id) ?? Promise.resolve()).catch(() => {});
        id = this.currentId(id);
        const forget = async (which) => {
            // Edits of it, from any tab, are not to bring it back.
            for (const { key, value } of await this.store.all('outbox')) if (which(value.id)) await this.store.del('outbox', key);
        };
        const item = this.items.get(id);
        const sub = this.subpagesFolder(id);
        if (sub && !sub.id.startsWith('local-')) {
            // Its sub-pages go too (the confirmation said so).
            await this.trash(sub.id);
        }
        await this.inTurn(id, async () => {
            if (!id.startsWith('local-')) await this.guard(() => this.drive.trash(id));
            await forget((i) => i === id);
        });
        const remove = (i) => {
            for (const child of this.children(i)) remove(child.id);
            this.trashed.set(i, ++this.edits);
            this.items.delete(i);
            this.texts.delete(i);
            this.raws.delete(i);
        };
        remove(item.id);
        await forget((i) => this.trashed.has(i)); // (what was in a folder)
        await this.countPending();
        this.emit('tree');
    }

    async editFrontMatter(id, edit) {
        // Use the in-memory text when there is one, so the edit applies to the
        // latest version, not one read before an await.
        const text = this.texts.has(id) ? this.texts.get(id) : await this.readNote(id);
        const { raw, body } = FM.split(text);
        let newRaw = raw;
        if (!FM.value(newRaw, 'id')) newRaw = FM.setValue(newRaw, 'id', FM.newId());
        if (!FM.value(newRaw, 'created')) {
            const item = this.items.get(id);
            newRaw = FM.setValue(newRaw, 'created', item.created ?? new Date());
        }
        newRaw = edit(newRaw);
        return this.saveNote(id, FM.join(newRaw, body));
    }

    setTags(id, tags) {
        const clean = [...new Set(tags.map(FM.normalizeTag).filter(Boolean))];
        return this.editFrontMatter(id, (raw) => FM.setValue(raw, 'tags', clean));
    }

    setIcon(id, icon) {
        return this.editFrontMatter(id, (raw) => FM.setValue(raw, 'icon', icon));
    }

    /** The manual order of a folder (null: the notebook's top level). */
    orderOf(parentId) {
        if (!parentId) return parseConfigList(this.notebook?.dir?.[ORDER_KEY]);
        return this.items.get(parentId)?.order ?? [];
    }

    /** Write a folder's .directory with some keys changed. */
    async editFolderDirectory(folderId, changes) {
        const target = folderId ? this.items.get(folderId) : null;
        const fileId = target ? target.dirFileId : this.notebook.dirFileId;
        const driveFolder = folderId ?? this.notebook.id;
        await this.guard(async () => {
            const current = fileId ? await this.drive.getText(fileId) : '';
            const text = editDirectory(current, changes);
            const saved = fileId ? await this.drive.updateFile(fileId, text, 'text/plain') : await this.drive.createFile(driveFolder, '.directory', text, 'text/plain');
            await this.store.set('content', saved.id, { md5: saved.md5Checksum ?? '', text });
            this.applyDirectory(target, saved.id, text);
        });
    }

    /** Put an item just before or after another (moving it to that folder first if needed). */
    async placeInOrder(id, targetId, after) {
        const target = this.items.get(targetId);
        if (!target || id === targetId) return;
        let item = this.items.get(id);
        if (item.parentId !== target.parentId) item = await this.move(id, target.parentId);
        const parentId = target.parentId;
        const present = this.children(parentId);
        const order = sortManual(present, this.orderOf(parentId)).map((i) => i.name).filter((n) => n !== item.name);
        let at = order.indexOf(target.name);
        if (at < 0) at = order.length;
        else if (after) ++at;
        order.splice(at, 0, item.name);
        await this.editFolderDirectory(parentId, { [ORDER_KEY]: formatConfigList(order) });
        this.emit('tree');
    }

    async setFolderIcon(folderId, emoji) {
        const target = folderId ? this.items.get(folderId) : null;
        const fileId = target ? target.dirFileId : this.notebook.dirFileId;
        const driveFolder = folderId ?? this.notebook.id;
        await this.guard(async () => {
            const current = fileId ? await this.drive.getText(fileId) : '';
            const text = editDirectory(current, { 'X-Marknote-Emoji': emoji || null, ...(emoji ? { Icon: null } : {}) });
            const saved = fileId ? await this.drive.updateFile(fileId, text, 'text/plain') : await this.drive.createFile(driveFolder, '.directory', text, 'text/plain');
            await this.store.set('content', saved.id, { md5: saved.md5Checksum ?? '', text });
            this.applyDirectory(target, saved.id, text);
        });
        this.emit('tree');
    }

    // ---- Offline outbox (docs/sync.md) ------------------------------------
    //
    // {type: 'create', id: 'local-…', name, parentId, text}: a note Drive does not have yet, under its id.
    // {type: 'save', id, baseMd5, text, lineage}: a page's newest text of a note, under save:<id>:<session>:
    // each tab has its own, so no tab writes over another's; they are merged when they are uploaded.
    // Both have the notebook, the page (session) and a stamp that changes with the text.

    async countPending() {
        this.pending = new Set((await this.store.all('outbox')).map((o) => o.value.id)).size; // notes, not texts
        this.emit('status');
    }

    /** Keeps a save (made at `at`) on this device until it can be uploaded. */
    async queueSave(item, raw, at, lineage = this.lineageOf(item.id)) {
        const id = item.id;
        const had = this.waiting.get(id);
        const stamp = newStamp();
        let key = `save:${id}:${this.session}`;
        // A note not on Drive yet: its text there, if this one was made from it.
        const taken = id.startsWith('local-') && (await this.store.edit('outbox', id, (op) => (op && (op.session === this.session || op.stamp === had?.stamp) ? { ...op, text: raw, session: this.session, stamp, made: at } : undefined)));
        if (taken) {
            key = id;
        } else {
            await this.store.set('outbox', key, {
                type: 'save', id, notebookId: item.notebookId, folderId: item.driveParentId, name: item.name, baseMd5: item.md5,
                text: raw, lineage, tried: this.tried.get(id), session: this.session, stamp, at,
            });
            if (had && had.key !== key) await this.dropQueued(had.key, had.stamp); // this text was made from it
        }
        this.waiting.set(id, { key, stamp });
        this.addLineage(id, raw);
        for (const it of [item, this.items.get(id)]) if (it) it.pending = true;
        await this.countPending();
    }

    /** Removes a queued edit, unless it changed since. */
    dropQueued(key, stamp) {
        return this.store.edit('outbox', key, (op) => (op && op.stamp === stamp ? null : undefined));
    }

    /** This page's text of a note is on Drive: what it had queued is done. */
    async clearQueued(id) {
        const waiting = this.waiting.get(id);
        this.waiting.delete(id);
        if (waiting) await this.dropQueued(waiting.key, waiting.stamp);
        await this.countPending();
    }

    /** Upload queued edits, one flush at a time. Returns the conflict copies it had to make. */
    flushOutbox() {
        this.flushing ??= this.flushOnce().finally(() => (this.flushing = null));
        return this.flushing;
    }

    /** Tries again by itself while edits wait: soon, then less and less often. */
    flushLater() {
        if (this.flushTimer) return;
        this.flushDelay = Math.min((this.flushDelay ?? 500) * 2, 300000);
        this.flushTimer = setTimeout(async () => {
            this.flushTimer = null;
            const offline = globalThis.navigator?.onLine === false; // (the browser says when that is over)
            if (!offline) await this.flushOutbox().catch(() => {});
            if (this.pending && !offline) this.flushLater();
            else this.flushDelay = undefined;
        }, this.flushDelay);
        this.flushTimer.unref?.();
    }

    async flushOnce() {
        await this.recoverDrafts();
        const conflicts = [];
        const done = new Set(); // (one upload can leave another to do: a note's later text once the note is made)
        let offline = false;
        this.flushError = '';
        for (let ops = await this.queued(done), first = true; ops.length && !offline; ops = await this.queued(done), first = false) {
            // Learn whether the notebook was encrypted meanwhile, before anything readable goes up.
            if (first && this.notebook) await this.refreshVault().catch((e) => {
                if (!isRetryable(e)) throw e;
            });
            for (const { id, key, stamp } of ops) {
                done.add(`${key} ${stamp}`);
                // In turn with this note's other saves (under the id it has on this page), with what is queued then (a newer save drops or replaces it).
                const now = (await this.store.get('listings', RENAMED_KEY + id))?.id;
                const run = this.inTurn(now && (this.items.has(now) || !this.items.has(id)) ? now : id, async () => {
                    const op = await this.store.get('outbox', key);
                    if (op) await (op.type === 'create' ? this.flushCreate(op) : this.flushSave({ ...op, key }, conflicts));
                });
                try {
                    await run;
                } catch (e) {
                    offline = isRetryable(e);
                    if (offline) break;
                    if (e instanceof LockedError) continue; // waits for the notebook to be unlocked
                    this.flushError = this.lastError = e.message; // kept: tried again at the next flush
                }
            }
        }
        await this.countPending();
        if (conflicts.length) this.emit('conflicts', conflicts);
        return conflicts;
    }

    /** The queued edits in order, without those in `done`. */
    async queued(done) {
        return (await this.store.all('outbox')).map(({ key, value }) => ({ ...value, key })).filter((o) => !done.has(`${o.key} ${o.stamp}`)).sort((a, b) => a.at - b.at);
    }

    async flushCreate({ id }) {
        this.emit('flush'); // the open note's typing follows it (becomes())
        await this.exclusive(`note-${id}`, async () => {
            let op = await this.store.get('outbox', id);
            if (!op) return; // another tab did it
            const raw = await this.sealIfNeeded(op.text, op.notebookId);
            const made = await this.guard(async () => {
                const make = async (fileId) => {
                    // (If no answer comes back, the next try finds the file made, with one of these texts.)
                    await this.store.edit('outbox', id, (o) => (o ? { ...o, fileId, sent: [...(o.sent ?? []).slice(0, TRIES_KEPT), raw] } : undefined));
                    try {
                        return { file: await this.drive.createFile(op.parentId ?? op.notebookId, op.name, raw, undefined, fileId), text: raw };
                    } catch (e) {
                        if (e.status !== 409) throw e;
                        const file = await this.meta(fileId);
                        if (!file) return null;
                        const { text, md5 } = await this.fetchText(fileId, file.md5Checksum ?? '');
                        return { file: { ...file, md5Checksum: md5 }, text };
                    }
                };
                return (op.fileId && (await make(op.fileId))) || make(await this.newFileId()); // (made earlier and deleted elsewhere since: edits win)
            });
            // Someone else changed it since, from one of the texts sent: merge with that.
            const changed = made.text !== raw && !op.sent?.includes(made.text);
            if (changed) made.file = { ...made.file, md5Checksum: '' };
            const save = async (o, lineage, base) => {
                const rest = { key: `save:${made.file.id}:${o.session}`, stamp: newStamp() };
                await this.store.set('outbox', rest.key, {
                    type: 'save', id: made.file.id, notebookId: o.notebookId, folderId: o.parentId ?? o.notebookId, name: o.name,
                    baseMd5: made.file.md5Checksum ?? '', base, text: o.text, lineage, session: o.session, stamp: rest.stamp, at: o.made ?? o.at,
                });
                return rest;
            };
            const rest = made.text === raw ? null : await save(op, [], changed && op.sent ? { raw: op.sent[0] } : undefined);
            await this.becomes(id, made.file, made.text, { ...op, at: op.made ?? op.at, rest, changed });
            let late = null; // written by another tab while it went up
            await this.store.edit('outbox', id, (o) => {
                late = o && o.stamp !== op.stamp ? o : null;
                return o ? null : undefined;
            });
            if (late) await save(late, [fingerprint(raw)]);
        });
    }

    async flushSave(op, conflicts) {
        const { id, baseMd5 } = op;
        let { base } = op;
        const other = await this.store.get('listings', RENAMED_KEY + id); // it is another file by now
        if (!other && id.startsWith('local-')) {
            if (await this.store.get('outbox', id)) return; // after the note itself
            // Deleted in another tab, or lost: edits win.
            const { key, folderId, baseMd5: _, ...rest } = op;
            await this.store.set('outbox', id, { ...rest, type: 'create', parentId: folderId === op.notebookId ? null : folderId });
            await this.dropQueued(op.key, op.stamp);
            return this.flushCreate({ id });
        }
        if (other && !id.startsWith('local-')) base = { id, md5: baseMd5 };
        const file = other?.id ?? id;
        const item = this.items.get(file) ?? this.items.get(id) ?? { id: file, notebookId: op.notebookId, name: op.name ?? '', parentId: null, driveParentId: op.folderId ?? null, md5: baseMd5 };
        const still = async () => (await this.store.get('outbox', op.key))?.stamp === op.stamp;
        const r = await this.upload(item, op.text, other ? '' : baseMd5, { session: op.session, notebookId: op.notebookId, lineage: op.lineage ?? [], stamp: op.stamp ?? null, at: op.made ?? op.at, key: op.key, tried: op.tried, base, file, note: id }, still);
        if (r.conflictCopy) conflicts.push(r.conflictCopy);
        await this.dropQueued(op.key, op.stamp);
    }

    // ---- Drafts: typing that is not saved yet ------------------------------
    //
    // A save starts a moment after the last key and takes a while. Until it is
    // on Drive or in the outbox, the text is also kept on this device, under
    // the page that is writing it. If that page goes away before that (closed,
    // crashed, reloaded), the next one to look puts the draft in the outbox.

    /** Keeps what is being typed in a note. `from`: as for saveNote(). */
    keepDraft(id, text, { from } = {}) {
        const item = this.items.get(this.currentId(id));
        if (!item || (this.vault && !this.keys.has(item.notebookId))) return;
        const now = this.texts.get(item.id);
        const both = from === undefined || now === undefined || from === now ? text : mergeNote(from, text, now);
        this.writeDraft(item, this.encode(both ?? text, item.id), { whole: both !== null });
    }

    /**
     * Returns the draft's number, for dropDraft(). `whole`: what the note has
     * now is in it. Else nothing says what it was made from, so that the other
     * text is kept too when it is taken up.
     */
    writeDraft(item, encoded, { whole = true } = {}) {
        const id = item.id;
        whole = whole && !this.apart.get(id);
        const n = (this.drafts.get(id) ?? 0) + 1;
        this.drafts.set(id, n);
        const draft = { id, session: this.session, notebookId: item.notebookId, folderId: item.driveParentId, name: item.name, baseMd5: whole ? item.md5 : '', lineage: whole ? this.lineageOf(id) : [], at: Date.now() };
        this.draftTurn = (this.draftTurn ?? Promise.resolve()).then(async () => {
            const text = await encoded;
            if (this.drafts.get(id) !== n) return;
            await this.store.set('listings', `${DRAFT_KEY}${this.session}:${id}`, { ...draft, text });
            for (const [from, to] of this.renamedIds) if (to === id && this.drafts.delete(from)) await this.store.del('listings', `${DRAFT_KEY}${this.session}:${from}`);
        }).catch(() => {});
        return n;
    }

    /** The draft is saved, if it is still the newest one. */
    dropDraft(id, n) {
        if (n === undefined || this.drafts.get(id) !== n) return;
        this.draftTurn = (this.draftTurn ?? Promise.resolve()).then(async () => {
            if (this.drafts.get(id) === n) await this.store.del('listings', `${DRAFT_KEY}${this.session}:${id}`);
        }).catch(() => {});
    }

    /** From now on, other tabs know that this page is there (until it is gone). */
    async holdPage() {
        if (!this.locks || this.held) return;
        this.held = true;
        await new Promise((resolve) => {
            this.locks.request(PAGE_LOCK + this.session, () => {
                resolve();
                return new Promise((done) => (this.leave = done));
            }).catch(resolve);
        });
    }

    /** Puts drafts of pages that are gone in the outbox. */
    async recoverDrafts() {
        const keys = (await this.store.keys('listings')).filter((k) => typeof k === 'string' && k.startsWith(DRAFT_KEY) && !k.startsWith(`${DRAFT_KEY}${this.session}:`));
        if (!keys.length) return;
        await this.exclusive('drafts', () => this.takeDrafts(keys));
        await this.countPending();
    }

    async takeDrafts(keys) {
        const pages = this.locks ? new Set((await this.locks.query()).held.map((l) => l.name)) : null;
        const found = [];
        for (const key of keys) {
            const draft = await this.store.get('listings', key);
            // (Without locks: a page that is there saves within seconds.)
            if (draft && (pages ? !pages.has(PAGE_LOCK + draft.session) : Date.now() - draft.at > 60000)) found.push({ key, draft });
        }
        for (const { key, draft: { text, lineage, session, id, baseMd5, at, ...of } } of found.sort((a, b) => a.draft.at - b.draft.at)) {
            const stamp = newStamp();
            // Later than anything that page had queued.
            const taken = id.startsWith('local-') && (await this.store.edit('outbox', id, (op) => (op && (op.session === session || lineage.includes(fingerprint(op.text))) ? { ...op, text, session, stamp, made: at } : undefined)));
            if (!taken) await this.store.set('outbox', `save:${id}:${session}`, { type: 'save', id, baseMd5, text, lineage, session, stamp, at, ...of });
            // What it was made from is in it.
            for (const { key: older, value } of await this.store.all('outbox')) {
                if (value.id === id && value.stamp !== stamp && value.type === 'save' && lineage.includes(fingerprint(value.text))) await this.dropQueued(older, value.stamp);
            }
            await this.store.del('listings', key);
        }
    }

    // ---- Filtering ---------------------------------------------------------

    /**
     * Ids of items to show for a filter: matching notes and the folders on the
     * way to them. { text, tags, any, contents }; "tag:x" in text adds a tag.
     */
    filter({ text = '', tags = [], any = false, contents = false }) {
        const words = [];
        const wanted = [...tags];
        for (const w of text.trim().split(/\s+/).filter(Boolean)) {
            if (w.toLowerCase().startsWith('tag:') && w.length > 4) wanted.push(w.slice(4));
            else words.push(w.toLowerCase());
        }
        if (!words.length && !wanted.length) return null;
        const wantedLower = wanted.map((t) => t.toLowerCase());
        const visible = new Set();
        const hidden = this.hiddenInboxId();
        for (const item of this.items.values()) {
            if (item.isFolder || item.id === hidden) continue;
            const itemTags = item.tags.map((t) => t.toLowerCase());
            const tagOk = !wantedLower.length || (any ? wantedLower.some((t) => itemTags.includes(t)) : wantedLower.every((t) => itemTags.includes(t)));
            if (!tagOk) continue;
            let textOk = true;
            if (words.length) {
                const name = item.title.toLowerCase();
                const body = contents ? withoutColors(FM.split(this.texts.get(item.id) ?? '').body).toLowerCase() : '';
                textOk = words.every((w) => name.includes(w) || (contents && body.includes(w)));
            }
            if (!textOk) continue;
            for (let p = item.id; p; p = this.items.get(p)?.parentId) visible.add(p);
        }
        return visible;
    }
}
