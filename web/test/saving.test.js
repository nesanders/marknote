// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Nothing that was typed gets lost (docs/sync.md): closed tabs, several tabs,
// lost connections, deletions elsewhere. The random rounds find what no one
// thought of; the others name what they found.

import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import test from 'node:test';
import { FakeDrive } from '../src/fakedrive.js';
import { DriveError, FOLDER, OfflineError } from '../src/drive.js';
import { Library, fingerprint } from '../src/library.js';
import { md5 } from '../src/md5.js';
import { MemoryStore } from '../src/store.js';
import * as Vault from '../src/vault.js';
import { FakeLocks } from './fakelocks.js';
import { round } from './random-sync.mjs';

const TEXT = 'one\ntwo\nthree\nfour\nfive\n';

/** A Drive with the notebook Book (Note.md) and Plain (Other.md), and one device whose tabs share a store. */
function setup() {
    const drive = new FakeDrive();
    const root = drive.add('root', 'Marknote', FOLDER);
    const book = drive.add(root.id, 'Book', FOLDER);
    const plain = drive.add(root.id, 'Plain', FOLDER);
    const note = drive.add(book.id, 'Note.md', 'text/markdown', TEXT);
    drive.add(plain.id, 'Other.md', 'text/markdown', 'other\n');
    const store = new MemoryStore();
    const locks = new FakeLocks();
    const net = { offline: false, loses: null }; // loses: the request whose answer gets lost, once
    const connection = new Proxy(drive, {
        get(target, name) {
            const value = target[name];
            if (typeof value !== 'function') return value;
            return async (...args) => {
                if (net.offline) throw new OfflineError('offline');
                const answer = await value.apply(target, args);
                if (net.loses === name) {
                    net.loses = null;
                    throw new OfflineError('answer lost');
                }
                return answer;
            };
        },
    });
    const tab = async (name = 'Book', init = () => {}) => {
        const lib = new Library({ drive: connection, store, locks: locks.tab() });
        lib.flushLater = () => {};
        init(lib);
        await lib.loadNotebooks();
        await lib.openNotebook(lib.notebooks.find((n) => n.name === name));
        return lib;
    };
    const close = async (lib) => {
        await lib.draftTurn;
        lib.drive = lib.store = new Proxy({}, { get: () => () => new Promise(() => {}) });
        lib.locks.close();
        await new Promise((r) => setTimeout(r));
    };
    const files = (folder = book) => [...drive.nodes.values()].filter((n) => !n.trashed && n.parents.includes(folder.id) && n.name.endsWith('.md'));
    return { drive, store, net, book, plain, note, tab, close, files };
}

for (const [name, options] of Object.entries({
    'one tab, no one else': { devices: 1, tabs: 1, others: false, trash: false },
    'three tabs': { devices: 1, tabs: 3 },
    'two devices': {},
    'an encrypted notebook': { enc: true },
})) {
    test(`random work: ${name}`, async () => {
        for (let seed = 1; seed <= 12; ++seed) {
            const { problems, log } = await round(seed, 50, { ...options, trace: true });
            assert.deepEqual(problems, [], `seed ${seed}\n${log.join('\n')}`);
        }
    });
}

test('a tab closed while typing: the next one saves it', async () => {
    const { note, tab, close, store } = setup();
    const first = await tab();
    first.keepDraft(note.id, TEXT + 'last words\n');
    await close(first);
    const second = await tab();
    assert.equal(second.text(note.id), TEXT + 'last words\n');
    assert.equal(note.content, TEXT + 'last words\n');
    assert.deepEqual((await store.keys('listings')).filter((k) => k.startsWith('draft:')), []);
});

test('a tab closed while its save is on the way', async () => {
    const { note, tab, close, net } = setup();
    const first = await tab();
    net.offline = true;
    first.saveNote(note.id, TEXT + 'nearly saved\n'); // not waited for
    await close(first);
    net.offline = false;
    await tab();
    assert.equal(note.content, TEXT + 'nearly saved\n');
});

test('the draft of a page that is still there is left alone', async () => {
    const { note, tab, store } = setup();
    const first = await tab();
    first.keepDraft(note.id, TEXT + 'typing\n');
    await first.draftTurn;
    await tab();
    assert.equal(note.content, TEXT);
    assert.equal((await store.keys('listings')).filter((k) => k.startsWith('draft:')).length, 1);
});

test('two tabs edit a note offline: both edits arrive', async () => {
    const { note, tab, net, files } = setup();
    const [a, b] = [await tab(), await tab()];
    net.offline = true;
    assert.deepEqual(await a.saveNote(note.id, TEXT.replace('one', 'one, from A')), { queued: true });
    assert.deepEqual(await b.saveNote(note.id, TEXT.replace('five', 'five, from B')), { queued: true });
    assert.equal(a.pending, 1);
    net.offline = false;
    await a.refresh();
    await b.refresh();
    assert.equal(note.content, 'one, from A\ntwo\nthree\nfour\nfive, from B\n');
    assert.deepEqual([a.text(note.id), b.text(note.id), a.pending, b.pending], [note.content, note.content, 0, 0]);
    assert.equal(files().length, 1);
});

test('a save whose answer was lost, typed on since: no conflict with oneself', async () => {
    const { note, tab, net, files } = setup();
    const lib = await tab();
    net.loses = 'updateFile';
    assert.deepEqual(await lib.saveNote(note.id, TEXT + 'a'), { queued: true });
    assert.equal(note.content, TEXT + 'a'); // it did arrive
    assert.deepEqual(await lib.saveNote(note.id, TEXT + 'a b'), {});
    assert.equal(note.content, TEXT + 'a b');
    assert.equal(files().length, 1);
    assert.equal(lib.pending, 0);
});

test('a merge whose answer was lost keeps the other edit', async () => {
    const { drive, note, tab, net } = setup();
    const lib = await tab();
    drive.externalEdit(note.id, TEXT.replace('one', 'one, elsewhere'));
    net.loses = 'updateFile';
    await lib.saveNote(note.id, TEXT + 'here\n');
    await lib.saveNote(note.id, TEXT + 'here, and more\n');
    await lib.refresh();
    assert.equal(note.content, 'one, elsewhere\ntwo\nthree\nfour\nfive\nhere, and more\n');
    assert.equal(lib.text(note.id), note.content);
});

test('a new note whose answer was lost is made once', async () => {
    const { tab, net, files } = setup();
    const lib = await tab();
    net.loses = 'createFile';
    const item = await lib.createNote(null, 'Fresh', '# Fresh\n');
    assert.ok(item.id.startsWith('local-'));
    await lib.saveNote(item.id, '# Fresh\n\ntyped on\n');
    await lib.refresh();
    assert.deepEqual(files().map((f) => [f.name, f.content]), [['Note.md', TEXT], ['Fresh.md', '# Fresh\n\ntyped on\n']]);
    assert.equal(lib.pending, 0);
    assert.deepEqual([...lib.items.values()].map((i) => i.name).sort(), ['Fresh.md', 'Note.md']);
});

test('a note made just before going offline is there after a reload', async () => {
    const { tab, net } = setup();
    const lib = await tab();
    const item = await lib.createNote(null, 'Fresh', '# Fresh\n');
    net.offline = true;
    const again = await tab();
    assert.equal(again.text(item.id), '# Fresh\n');
});

test('a note deleted elsewhere while it is edited here comes back', async () => {
    const { drive, note, tab, files } = setup();
    const lib = await tab();
    await drive.trash(note.id);
    assert.deepEqual(await lib.saveNote(note.id, TEXT + 'still here\n'), { recreated: true });
    assert.deepEqual(files().map((f) => [f.name, f.content]), [['Note.md', TEXT + 'still here\n']]);
    assert.deepEqual([...lib.items.keys()], [files()[0].id]);
    // (saves still under the old id go to the new file)
    assert.deepEqual(await lib.saveNote(note.id, TEXT + 'still here, yes\n'), {});
    assert.equal(files()[0].content, TEXT + 'still here, yes\n');
});

test('a note deleted here does not come back from an edit that waited', async () => {
    const { note, tab, net, files } = setup();
    const lib = await tab();
    net.offline = true;
    await lib.saveNote(note.id, TEXT + 'waiting\n');
    net.offline = false;
    await lib.trash(note.id);
    await lib.refresh();
    assert.equal(files().length, 0);
    assert.equal(lib.pending, 0);
});

test('Drive refusing a save: the text is kept and goes up when it can', async () => {
    const { drive, note, tab } = setup();
    const lib = await tab();
    const update = drive.updateFile;
    drive.updateFile = async () => {
        throw new DriveError('The user’s Drive storage quota has been exceeded.', 403);
    };
    const r = await lib.saveNote(note.id, TEXT + 'kept\n');
    assert.equal(r.queued, true);
    assert.match(r.error, /quota/);
    await lib.refresh();
    assert.equal(lib.pending, 1);
    assert.match(lib.flushError, /quota/);
    assert.equal(lib.text(note.id), TEXT + 'kept\n');
    drive.updateFile = update;
    await lib.refresh();
    assert.deepEqual([note.content, lib.pending, lib.flushError], [TEXT + 'kept\n', 0, '']);
});

test('text typed on an older state of the note: what changed since is merged in', async () => {
    const { note, tab } = setup();
    const lib = await tab();
    await lib.saveNote(note.id, TEXT.replace('one', 'one, by a card')); // not from the editor, which still has TEXT
    assert.deepEqual(await lib.saveNote(note.id, TEXT + 'typed\n', { from: TEXT }), { merged: true });
    assert.equal(note.content, 'one, by a card\ntwo\nthree\nfour\nfive\ntyped\n');
});

test('switching notebooks during a save, and back: the note shows what was typed', async () => {
    const { note, tab } = setup();
    const lib = await tab();
    const [book, plain] = ['Book', 'Plain'].map((n) => lib.notebooks.find((nb) => nb.name === n));
    const saving = lib.saveNote(note.id, TEXT + 'just typed\n');
    lib.openNotebook(plain);
    await lib.openNotebook(book);
    assert.equal(lib.text(note.id), TEXT + 'just typed\n');
    await saving;
    await lib.refresh();
    assert.deepEqual([lib.text(note.id), note.content], [TEXT + 'just typed\n', TEXT + 'just typed\n']);
});

test('edits kept by earlier versions of the app still go up', async () => {
    const { note, tab, store, drive, book } = setup();
    const lost = drive.add(book.id, 'Lost.md', 'text/markdown', TEXT);
    const first = await tab();
    // Version 1 of the outbox: one entry per note, and the text in the cache marked as edited.
    await store.set('outbox', `save:${note.id}`, { type: 'save', id: note.id, baseMd5: note.md5Checksum, text: TEXT + 'queued\n', at: 1 });
    await store.set('content', note.id, { md5: note.md5Checksum, text: TEXT + 'queued\n', dirty: true });
    // It could also lose the entry and keep only the text.
    await store.set('content', lost.id, { md5: lost.md5Checksum, text: TEXT + 'forgotten\n', dirty: true });
    first.locks.close();
    const lib = await tab();
    await lib.refresh();
    assert.deepEqual([note.content, lost.content], [TEXT + 'queued\n', TEXT + 'forgotten\n']);
    assert.deepEqual([lib.text(note.id), lib.text(lost.id), lib.pending], [TEXT + 'queued\n', TEXT + 'forgotten\n', 0]);
});

test('an edit made before the notebook was encrypted waits until it is opened and unlocked', async () => {
    const { note, tab, net, drive, book, files, close } = setup();
    const lib = await tab();
    net.offline = true;
    await lib.saveNote(note.id, TEXT + 'secret\n');
    await close(lib);
    // Another device encrypts the notebook meanwhile.
    const { vault, key } = await Vault.createVault('password');
    drive.add(drive.add(book.id, '.marknote', FOLDER).id, 'vault.json', 'application/json', JSON.stringify(vault));
    drive.externalEdit(note.id, await Vault.encryptNote(TEXT, key));
    net.offline = false;
    const other = await tab('Plain');
    await other.refresh();
    assert.equal(other.pending, 1);
    assert.ok(files().every((f) => Vault.isEncryptedNote(f.content)));
    await other.openNotebook(other.notebooks.find((n) => n.name === 'Book'));
    assert.equal(other.pending, 1);
    assert.ok(await other.unlock('password'));
    await other.flushOutbox();
    assert.equal(other.pending, 0);
    assert.ok(files().every((f) => Vault.isEncryptedNote(f.content)));
    assert.equal(files().length, 1);
    assert.equal(await Vault.decryptNote(note.content, key), TEXT + 'secret\n');
});

test('fingerprints tell texts apart', () => {
    const texts = ['', 'a', 'b', 'ab', 'ba', TEXT, TEXT + ' ', TEXT.toUpperCase(), 'é', 'e\u0301', '📝'];
    assert.equal(new Set(texts.map(fingerprint)).size, texts.length);
    assert.equal(fingerprint(TEXT), fingerprint('one\ntwo\n' + 'three\nfour\nfive\n'));
});

test('a note saved elsewhere between the listing and the download: the text is kept as the version it is', async () => {
    const { drive, note, tab, store } = setup();
    const lib = await tab();
    drive.externalEdit(note.id, TEXT + 'first\n');
    const listed = await drive.listTree(lib.notebook.id);
    drive.externalEdit(note.id, TEXT + 'first\nsecond\n');
    await lib.applyListing(listed, true);
    assert.equal(lib.text(note.id), TEXT + 'first\nsecond\n');
    assert.equal(lib.items.get(note.id).md5, note.md5Checksum);
    assert.deepEqual(await store.get('content', note.id), { md5: note.md5Checksum, text: TEXT + 'first\nsecond\n' });
});

test('md5 is what Drive computes', () => {
    for (const text of ['', 'a', TEXT, 'é 📝\n'.repeat(20), 'x'.repeat(55), 'x'.repeat(56), 'x'.repeat(63), 'x'.repeat(64), 'x'.repeat(1000)]) {
        assert.equal(md5(text), createHash('md5').update(text).digest('hex'));
    }
});

test('looking for changes made elsewhere: when it is time, one at a time, and quietly', async () => {
    const s = setup();
    const lib = await s.tab();
    let asked = 0;
    lib.addEventListener('auth-required', () => ++asked);
    const calls = () => s.drive.calls;
    await s.drive.updateFile(s.note.id, TEXT.replace('two', 'TWO'));
    const before = calls();
    await lib.lookForChanges(60000);
    assert.equal(calls(), before, 'just looked');
    await Promise.all([lib.lookForChanges(0), lib.lookForChanges(0)]);
    assert.equal(lib.texts.get(s.note.id), TEXT.replace('two', 'TWO'));
    const listed = calls();
    assert.equal(listed - before, 2, 'one listing and the note, not two of each');
    // Offline: nothing happens, and it works again later without a reload.
    s.net.offline = true;
    await lib.lookForChanges(0);
    assert.equal(lib.online, false);
    s.net.offline = false;
    await s.drive.updateFile(s.note.id, TEXT.replace('two', 'zwei'));
    await lib.lookForChanges(0);
    assert.ok(lib.online);
    assert.equal(lib.texts.get(s.note.id), TEXT.replace('two', 'zwei'));
    // The sign-in ran out: it is not asked for because of this.
    lib.drive = new Proxy(lib.drive, { get: (o, k) => (k === 'token' ? () => null : o[k]) });
    const quiet = calls();
    await lib.lookForChanges(0);
    assert.equal(calls(), quiet);
    assert.equal(asked, 0);
});
