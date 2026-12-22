// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Offline cache on this device: note contents by file id, the last listing of
// each notebook, edits waiting to be uploaded, and each note's history on this
// device (versions it uploaded, snapshots of earlier texts: docs/sync.md).
// Nothing here is shared with other devices; all tabs of this browser use it.

const STORES = ['content', 'listings', 'outbox', 'history'];

export class MemoryStore {
    constructor() {
        this.data = Object.fromEntries(STORES.map((s) => [s, new Map()]));
    }
    async get(store, key) {
        return structuredClone(this.data[store].get(key));
    }
    async set(store, key, value) {
        this.data[store].set(key, structuredClone(value));
    }
    async del(store, key) {
        this.data[store].delete(key);
    }
    async edit(store, key, fn) {
        const next = fn(structuredClone(this.data[store].get(key)));
        if (next === null) this.data[store].delete(key);
        else if (next !== undefined) this.data[store].set(key, structuredClone(next));
        return next;
    }
    async keys(store) {
        return [...this.data[store].keys()];
    }
    async all(store) {
        return [...this.data[store].entries()].map(([key, value]) => ({ key, value: structuredClone(value) }));
    }
    async clear() {
        for (const s of STORES) this.data[s].clear();
    }
}

export class IdbStore {
    constructor(name = 'marknote') {
        this.ready = new Promise((resolve, reject) => {
            const req = indexedDB.open(name, 2);
            req.onupgradeneeded = () => {
                for (const s of STORES) {
                    if (!req.result.objectStoreNames.contains(s)) req.result.createObjectStore(s);
                }
            };
            req.onsuccess = () => resolve(req.result);
            req.onerror = () => reject(req.error);
        });
    }
    async run(store, mode, fn) {
        const db = await this.ready;
        return new Promise((resolve, reject) => {
            const tx = db.transaction(store, mode);
            const req = fn(tx.objectStore(store));
            tx.oncomplete = () => resolve(req?.result);
            tx.onerror = tx.onabort = () => reject(tx.error ?? new Error('This device could not store the change.'));
            // Not waiting for the answer first: a page that is closing still gets it stored.
            if (mode === 'readwrite') tx.commit?.();
        });
    }
    get(store, key) {
        return this.run(store, 'readonly', (s) => s.get(key));
    }
    set(store, key, value) {
        return this.run(store, 'readwrite', (s) => s.put(value, key));
    }
    del(store, key) {
        return this.run(store, 'readwrite', (s) => s.delete(key));
    }
    /**
     * Changes a value in one step, also with other tabs at work: fn(value)
     * returns the new value, null to delete it, undefined to leave it.
     */
    async edit(store, key, fn) {
        const db = await this.ready;
        return new Promise((resolve, reject) => {
            const tx = db.transaction(store, 'readwrite');
            const s = tx.objectStore(store);
            let next;
            s.get(key).onsuccess = (e) => {
                next = fn(e.target.result);
                if (next === null) s.delete(key);
                else if (next !== undefined) s.put(next, key);
            };
            tx.oncomplete = () => resolve(next);
            tx.onerror = tx.onabort = () => reject(tx.error ?? new Error('This device could not store the change.'));
        });
    }
    keys(store) {
        return this.run(store, 'readonly', (s) => s.getAllKeys());
    }
    async all(store) {
        const db = await this.ready;
        return new Promise((resolve, reject) => {
            const out = [];
            const tx = db.transaction(store, 'readonly');
            const req = tx.objectStore(store).openCursor();
            req.onsuccess = () => {
                const c = req.result;
                if (c) {
                    out.push({ key: c.key, value: c.value });
                    c.continue();
                }
            };
            tx.oncomplete = () => resolve(out);
            tx.onerror = tx.onabort = () => reject(tx.error);
        });
    }
    async clear() {
        for (const s of STORES) await this.run(s, 'readwrite', (st) => st.clear());
    }
}

export function createStore() {
    try {
        if (typeof indexedDB !== 'undefined') return new IdbStore();
    } catch {
        // private mode without IndexedDB
    }
    return new MemoryStore();
}
