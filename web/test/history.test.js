import assert from 'node:assert/strict';
import test from 'node:test';
import { FakeDrive, seedDemo } from '../src/fakedrive.js';
import { OfflineError } from '../src/drive.js';
import { Library, LockedError } from '../src/library.js';
import { MemoryStore } from '../src/store.js';
import { merge3, mergeNote, mergeReviewData, lineDiff } from '../src/merge.js';
import * as Review from '../src/review.js';
import * as FM from '../src/frontmatter.js';
import * as V from '../src/vault.js';

async function setup() {
    const drive = seedDemo(new FakeDrive());
    const store = new MemoryStore();
    const lib = new Library({ drive, store });
    await lib.loadNotebooks();
    await lib.openNotebook(lib.notebooks.find((n) => n.name === 'Projects'));
    return { drive, store, lib };
}

const byTitle = (lib, title) => [...lib.items.values()].find((i) => i.title === title);
const conflictCopies = (drive) => [...drive.nodes.values()].filter((n) => !n.trashed && n.name.includes('(conflict'));

test('a stale listing after our own upload makes no conflict', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    const stale = await drive.listTree(lib.notebook.id); // taken before the upload
    await lib.saveNote(scratch.id, '# Scratch\n\none\n');
    await lib.applyListing(stale, true); // a refresh whose listing lags behind
    assert.equal(lib.text(scratch.id), '# Scratch\n\none\n');
    const r = await lib.saveNote(scratch.id, '# Scratch\n\none two\n');
    assert.ok(!r.conflictCopy, 'no conflict copy');
    assert.equal(conflictCopies(drive).length, 0);
    assert.equal(drive.nodes.get(scratch.id).content, '# Scratch\n\none two\n');
    assert.equal(lib.text(scratch.id), '# Scratch\n\none two\n');
});

test('a refresh during a save does not put the old text back', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    const update = drive.updateFile.bind(drive);
    let release;
    const gate = new Promise((r) => (release = r));
    drive.updateFile = async (...a) => {
        await gate;
        return update(...a);
    };
    const saving = lib.saveNote(scratch.id, '# Scratch\n\nnewest typing\n');
    await lib.refresh(); // listed while the upload is still on its way
    assert.equal(lib.text(scratch.id), '# Scratch\n\nnewest typing\n');
    release();
    assert.deepEqual(await saving, {});
    await lib.refresh();
    assert.equal(lib.text(scratch.id), '# Scratch\n\nnewest typing\n');
    const r = await lib.saveNote(scratch.id, '# Scratch\n\nnewest typing, more\n');
    assert.ok(!r.conflictCopy);
    assert.equal(conflictCopies(drive).length, 0);
});

test('a listing older than our upload (by time) is not believed either', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    const stale = (await drive.listTree(lib.notebook.id)).map((f) => (f.id === scratch.id ? { ...f, md5Checksum: 'some-other-md5', modifiedTime: '2000-01-01T00:00:00Z' } : f));
    await lib.saveNote(scratch.id, '# Scratch\n\none\n');
    await lib.applyListing(stale, true);
    assert.equal(lib.text(scratch.id), '# Scratch\n\none\n');
    assert.ok(!(await lib.saveNote(scratch.id, '# Scratch\n\none two\n')).conflictCopy);
    assert.equal(conflictCopies(drive).length, 0);
});

test('edits from two devices to different lines are merged', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    drive.externalEdit(scratch.id, '# Scratch (desktop title)\n\nA plain note without front matter.\n');
    const r = await lib.saveNote(scratch.id, '# Scratch\n\nA plain note without front matter.\n\nWritten on the phone.\n');
    assert.deepEqual(r, { merged: true });
    const both = '# Scratch (desktop title)\n\nA plain note without front matter.\n\nWritten on the phone.\n';
    assert.equal(drive.nodes.get(scratch.id).content, both);
    assert.equal(lib.text(scratch.id), both);
    assert.equal(conflictCopies(drive).length, 0);
    assert.deepEqual(await lib.saveNote(scratch.id, both + 'More.\n'), {});
    // Both sides' texts are kept as snapshots.
    const reasons = (await lib.versions(scratch.id)).versions.filter((v) => v.source === 'device').map((v) => v.reason);
    assert.ok(reasons.includes('other-device') && reasons.includes('before-merge'), reasons.join());
});

test('a refresh that fetches another device\'s edit while we save: the save merges, nothing is lost', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    drive.externalEdit(scratch.id, '# Scratch (desktop title)\n\nA plain note without front matter.\n');
    const getText = drive.getText.bind(drive);
    let release;
    const gate = new Promise((r) => (release = r));
    let first = true;
    drive.getText = async (id) => {
        if (id === scratch.id && first) {
            first = false;
            await gate;
        }
        return getText(id);
    };
    const refreshing = lib.refresh();
    await new Promise((r) => setTimeout(r, 10));
    const saving = lib.saveNote(scratch.id, '# Scratch\n\nA plain note without front matter.\n\nPhone.\n');
    release();
    await refreshing;
    assert.deepEqual(await saving, { merged: true });
    assert.equal(lib.text(scratch.id), '# Scratch (desktop title)\n\nA plain note without front matter.\n\nPhone.\n');
    assert.equal(drive.nodes.get(scratch.id).content, lib.text(scratch.id));
    assert.equal(conflictCopies(drive).length, 0);
});

test('offline edits: merged when they do not overlap, else ours stays and theirs is the copy', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    const weekly = byTitle(lib, 'Weekly sync');
    await lib.readNote(weekly.id);
    const real = { getMeta: drive.getMeta };
    drive.getMeta = async () => {
        throw new OfflineError('offline');
    };
    assert.deepEqual(await lib.saveNote(scratch.id, '# Scratch\n\nA plain note without front matter.\n\nOffline line.\n'), { queued: true });
    const weeklyText = lib.text(weekly.id);
    assert.deepEqual(await lib.saveNote(weekly.id, weeklyText.replace('2. Blockers', '2. Blockers (phone)')), { queued: true });
    Object.assign(drive, real);
    drive.externalEdit(scratch.id, '# Scratch, renamed on the desktop\n\nA plain note without front matter.\n');
    drive.externalEdit(weekly.id, weeklyText.replace('2. Blockers', '2. Blockers (desktop)'));
    const events = [];
    lib.addEventListener('conflicts', (e) => events.push(e.detail));
    const conflicts = await lib.flushOutbox();
    assert.equal(lib.pending, 0);
    assert.equal(drive.nodes.get(scratch.id).content, '# Scratch, renamed on the desktop\n\nA plain note without front matter.\n\nOffline line.\n');
    assert.equal(lib.text(scratch.id), drive.nodes.get(scratch.id).content);
    assert.equal(conflicts.length, 1);
    assert.equal(events.length, 1);
    assert.match(drive.nodes.get(weekly.id).content, /Blockers \(phone\)/);
    assert.match(lib.text(weekly.id), /Blockers \(phone\)/);
    assert.match(drive.nodes.get(conflicts[0].id).content, /Blockers \(desktop\)/);
    assert.match(conflicts[0].name, /^Weekly sync \(conflict /);
});

test('two devices changing only the review data line: merged, newer Google sync wins', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    const body = '# Scratch\n\nSome {==text==}{#c1} here.\n';
    const base = Review.join(body, {
        comments: { c1: { status: 'open', posts: [{ author: 'Ann', text: 'Hm?', time: '2026-12-01T10:00:00Z' }] } },
        google: { docId: 'doc1', revision: 'r5', synced: '2026-12-01T10:00:00Z', base: 'Some text here.', outbox: [] },
    });
    await lib.saveNote(scratch.id, base);
    const theirs = Review.join(body, {
        comments: { c1: { status: 'open', posts: [{ author: 'Ann', text: 'Hm?', time: '2026-12-01T10:00:00Z' }, { author: 'Bob', text: 'Desktop reply', time: '2026-12-01T10:05:00Z' }] } },
        google: { docId: 'doc1', revision: 'r7', synced: '2026-12-01T10:06:00Z', base: 'Some text here.', outbox: [] },
    });
    drive.externalEdit(scratch.id, theirs);
    const ours = Review.join(body, {
        comments: { c1: { status: 'resolved', posts: [{ author: 'Ann', text: 'Hm?', time: '2026-12-01T10:00:00Z' }] } },
        google: { docId: 'doc1', revision: 'r6', synced: '2026-12-01T10:04:00Z', base: 'Some text here.', outbox: [{ type: 'deleteComment', google: 'x' }] },
    });
    const r = await lib.saveNote(scratch.id, ours);
    assert.deepEqual(r, { merged: true });
    const { body: b, data } = Review.split(drive.nodes.get(scratch.id).content);
    assert.equal(b, body);
    assert.equal(data.google.revision, 'r7');
    assert.equal(data.google.synced, '2026-12-01T10:06:00Z');
    assert.deepEqual(data.google.outbox, [{ type: 'deleteComment', google: 'x' }]);
    assert.equal(data.comments.c1.status, 'resolved');
    assert.deepEqual(data.comments.c1.posts.map((p) => p.text), ['Hm?', 'Desktop reply']);
    assert.equal(conflictCopies(drive).length, 0);
});

test('merge helpers', () => {
    assert.equal(merge3('a\nb\nc\nd\n', 'A\nb\nc\nd\n', 'a\nb\nc\nD\n'), 'A\nb\nc\nD\n');
    assert.equal(merge3('a\nb\n', 'x\nb\n', 'y\nb\n'), null);
    assert.equal(merge3('a\nb\n', 'a\nb\nours\n', 'a\nb\ntheirs\n'), null); // both add at the end
    assert.equal(merge3('a\nb\nc\n', 'A\nb\nc\n', 'a\nB\nc\n'), null); // next to each other
    assert.equal(merge3('a\nb\n', 'a\nB\n', 'a\nB\n'), 'a\nB\n'); // the same change twice
    assert.equal(merge3('a', 'a\nb', 'z'), null);
    // The data line clashes but the bodies do not.
    const base = Review.join('x\n\ny\n', { google: { synced: '1', revision: 'a' } });
    const o = Review.join('X\n\ny\n', { google: { synced: '2', revision: 'b' } });
    const t = Review.join('x\n\nY\n', { google: { synced: '3', revision: 'c' } });
    assert.equal(mergeNote(base, o, t), Review.join('X\n\nY\n', { google: { synced: '3', revision: 'c' } }));
    assert.deepEqual(mergeReviewData({ a: [1, 2] }, { a: [1, 2, 3] }, { a: [2, 4] }), { a: [2, 3, 4] });
    const rows = lineDiff('1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n', '1\n2\n3\n4\n5\nfive\n7\n8\n9\n10\n', 1);
    assert.deepEqual(rows.map((r) => r.type), ['skip', 'same', 'del', 'add', 'same', 'skip']);
});

test('fake Drive keeps revisions', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    await lib.saveNote(scratch.id, 'one');
    drive.externalEdit(scratch.id, 'two', { user: 'Sam' });
    const revs = await drive.listRevisions(scratch.id);
    assert.equal(revs.length, 3);
    assert.equal(revs[2].lastModifyingUser.displayName, 'Sam');
    assert.equal(revs[1].lastModifyingUser.displayName, 'Demo User');
    assert.equal(await drive.getRevisionText(scratch.id, revs[0].id), '# Scratch\n\nA plain note without front matter.\n');
    assert.equal(await drive.getRevisionText(scratch.id, revs[1].id), 'one');
    assert.ok(!('revisions' in (await drive.getMeta(scratch.id))));
});

test('version history: snapshots and Drive revisions, restore (undoable), save as copy', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    const original = lib.text(scratch.id);
    await lib.saveNote(scratch.id, '# Scratch\n\nfirst\n');
    await lib.saveNote(scratch.id, '# Scratch\n\nsecond\n'); // within 10 minutes: no second snapshot
    const { versions, driveError } = await lib.versions(scratch.id);
    assert.equal(driveError, '');
    const local = versions.filter((v) => v.source === 'device');
    assert.equal(local.length, 1);
    assert.equal(await lib.versionText(scratch.id, local[0]), original);
    const remote = versions.filter((v) => v.source === 'drive');
    assert.equal(remote.length, 3);
    assert.ok(versions.every((v, i) => i === 0 || versions[i - 1].at >= v.at), 'newest first');
    const firstRev = remote.find((v) => v.revisionId === 'r' + Math.min(...remote.map((x) => Number(x.revisionId.slice(1)))));
    assert.equal(await lib.versionText(scratch.id, firstRev), original);

    // Restore: a normal save; the text before it is kept.
    assert.deepEqual(await lib.restoreVersion(scratch.id, original), {});
    assert.equal(drive.nodes.get(scratch.id).content, original);
    assert.equal(lib.text(scratch.id), original);
    const after = (await lib.versions(scratch.id)).versions.filter((v) => v.source === 'device');
    const undo = after.find((v) => v.reason === 'before-restore');
    assert.equal(await lib.versionText(scratch.id, undo), '# Scratch\n\nsecond\n');
    await lib.restoreVersion(scratch.id, await lib.versionText(scratch.id, undo));
    assert.equal(drive.nodes.get(scratch.id).content, '# Scratch\n\nsecond\n');

    // Save as Copy: a note of its own next to it, with a new id.
    const design = byTitle(lib, 'Design notes');
    const text = lib.text(design.id);
    const copy = await lib.saveVersionAsCopy(design.id, text, new Date(2026, 11, 9, 8, 5));
    assert.equal(copy.title, 'Design notes (version 2026-12-09 0805)');
    assert.equal(copy.parentId, design.parentId);
    const copied = drive.nodes.get(copy.id).content;
    assert.equal(FM.split(copied).body, FM.split(text).body);
    assert.notEqual(FM.value(FM.split(copied).raw, 'id'), FM.value(FM.split(text).raw, 'id'));
    assert.equal(lib.findByNoteId(FM.value(FM.split(text).raw, 'id')).id, design.id);
});

test('snapshots are bounded and de-duplicated', async () => {
    const { lib } = await setup();
    const id = byTitle(lib, 'Scratch').id;
    for (let i = 0; i < 60; ++i) await lib.snapshot(id, `text ${i % 55}`);
    const { snapshots } = await lib.history(id);
    assert.equal(snapshots.length, 50);
    assert.equal(new Set(snapshots.map((s) => s.raw)).size, 50);
    assert.equal(snapshots.at(-1).raw, 'text 4');
});

test('version history of an encrypted note: Drive revisions are decrypted; locked says so', async () => {
    const drive = seedDemo(new FakeDrive());
    const lib = new Library({ drive, store: new MemoryStore() });
    await lib.loadNotebooks();
    const personal = lib.notebooks.find((n) => n.name === 'Personal');
    const password = 'hunter22 hunter22';
    const { vault, key } = await V.createVault(password);
    const dot = await drive.createFolder(personal.id, '.marknote');
    await drive.createFile(dot.id, 'vault.json', JSON.stringify(vault), 'application/json');
    const recipesFile = (await drive.listTree(personal.id)).find((f) => f.name === 'Recipes.md');
    await drive.updateFile(recipesFile.id, await V.encryptNote(await drive.getText(recipesFile.id), key));
    await lib.openNotebook(personal);
    assert.ok(await lib.unlock(password));
    const recipes = byTitle(lib, 'Recipes');
    await lib.saveNote(recipes.id, lib.text(recipes.id) + '\nSecret soup.\n');
    assert.ok(V.isEncryptedNote(drive.nodes.get(recipes.id).content));
    const { versions } = await lib.versions(recipes.id);
    const newest = versions.find((v) => v.source === 'drive');
    assert.match(await lib.versionText(recipes.id, newest), /Secret soup/);
    const snap = versions.find((v) => v.source === 'device');
    assert.ok(V.isEncryptedNote(snap.raw), 'snapshots hold the encrypted form');
    lib.lock();
    await assert.rejects(lib.versionText(recipes.id, newest), LockedError);
});

test('another tab on this device is another editor: its upload is merged, not overwritten', async () => {
    const { drive, store, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    const tab2 = new Library({ drive, store });
    await tab2.loadNotebooks();
    await tab2.openNotebook(tab2.notebooks.find((n) => n.name === 'Projects'));
    await tab2.saveNote(scratch.id, '# Scratch (tab 2)\n\nA plain note without front matter.\n');
    const r = await lib.saveNote(scratch.id, '# Scratch\n\nA plain note without front matter.\n\nTab 1.\n');
    assert.deepEqual(r, { merged: true });
    assert.equal(drive.nodes.get(scratch.id).content, '# Scratch (tab 2)\n\nA plain note without front matter.\n\nTab 1.\n');
});

test('an edit queued offline is dropped once a newer save of the note went up', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    const getMeta = drive.getMeta;
    drive.getMeta = async () => {
        throw new OfflineError('offline');
    };
    assert.deepEqual(await lib.saveNote(scratch.id, '# Scratch\n\nqueued\n'), { queued: true });
    drive.getMeta = getMeta;
    assert.deepEqual(await lib.saveNote(scratch.id, '# Scratch\n\nqueued, then more online\n'), {});
    assert.equal(lib.pending, 0);
    await lib.flushOutbox();
    assert.equal(drive.nodes.get(scratch.id).content, '# Scratch\n\nqueued, then more online\n');
    assert.equal(conflictCopies(drive).length, 0);
});
