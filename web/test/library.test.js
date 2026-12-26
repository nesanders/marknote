import assert from 'node:assert/strict';
import test from 'node:test';
import { FakeDrive, seedDemo } from '../src/fakedrive.js';
import { FOLDER, OfflineError } from '../src/drive.js';
import { Library, conflictName, editDirectory, parseDirectory } from '../src/library.js';
import { MemoryStore } from '../src/store.js';
import * as FM from '../src/frontmatter.js';

async function setup() {
    const drive = seedDemo(new FakeDrive());
    const store = new MemoryStore();
    const lib = new Library({ drive, store });
    await lib.loadNotebooks();
    const projects = lib.notebooks.find((n) => n.name === 'Projects');
    await lib.openNotebook(projects);
    return { drive, store, lib };
}

const byTitle = (lib, title) => [...lib.items.values()].find((i) => i.title === title);

test('notebooks come from Marknote/, with .directory colors', async () => {
    const { lib } = await setup();
    assert.deepEqual(lib.notebooks.map((n) => n.name), ['Journal', 'Personal', 'Projects']);
    assert.equal(lib.notebooks.find((n) => n.name === 'Projects').dir['X-MarkNote-Color'], '#2d7fb8');
});

test('tree, metadata, folder emoji and tag counts', async () => {
    const { lib } = await setup();
    const design = byTitle(lib, 'Design notes');
    assert.equal(design.icon, '🎨');
    assert.deepEqual(design.tags, ['design', 'planning']);
    const overhaul = byTitle(lib, 'Marknote overhaul');
    assert.equal(overhaul.isFolder, true);
    assert.equal(overhaul.icon, '🛠️');
    assert.equal(design.parentId, overhaul.id);
    assert.equal(byTitle(lib, 'Scratch').parentId, null);
    const tags = Object.fromEntries(lib.tagCounts().map((t) => [t.name, t.count]));
    assert.equal(tags.reference, 3);
    assert.ok(![...lib.items.values()].some((i) => i.name === '.directory'));
});

test('a note asked for again while it is on its way is fetched once, and says so once', async () => {
    const { lib, drive, store } = await setup();
    const { id } = byTitle(lib, 'Scratch');
    lib.texts.delete(id);
    await store.del('content', id);
    let fetched = 0;
    const getText = drive.getText.bind(drive);
    drive.getText = (...a) => (++fetched, getText(...a));
    drive.latency = 5;
    let told = 0;
    // (What draws the note asks for it at every change: this went round without an end.)
    lib.addEventListener('status', () => ++told < 50 && lib.readNote(id).catch(() => {}));
    const [a, b] = await Promise.all([lib.readNote(id), lib.readNote(id)]);
    assert.equal(a, b);
    assert.equal(fetched, 1);
    assert.equal(told, 2); // busy, and not
    // One that fails is asked for anew the next time.
    lib.texts.delete(id);
    drive.getText = () => Promise.reject(new Error('no'));
    await assert.rejects(lib.readNote(id), /no/);
    drive.getText = getText;
    assert.equal(await lib.readNote(id), a);
});

test('the data of pictures is let go with their notebook, and when they change', async () => {
    const { lib } = await setup();
    const [create, revoke] = [URL.createObjectURL, URL.revokeObjectURL];
    const live = new Set();
    let n = 0;
    URL.createObjectURL = () => (live.add(`blob:${++n}`), `blob:${n}`);
    URL.revokeObjectURL = (url) => live.delete(url);
    try {
        lib.imageBlob = async () => new Blob(['x']);
        const file = { id: 'f1', md5: 'a', name: 'a.png' };
        const [one, two] = await Promise.all([lib.imageUrl(file), lib.imageUrl(file)]);
        assert.equal(one, two);
        assert.notEqual(await lib.imageUrl({ ...file, md5: 'b' }), one);
        assert.deepEqual([...live], ['blob:2']);
        await lib.openNotebook(lib.notebooks[0]);
        assert.equal(live.size, 0);
    } finally {
        Object.assign(URL, { createObjectURL: create, revokeObjectURL: revoke });
    }
});

test('filter by name, tags (all/any) and contents', async () => {
    const { lib } = await setup();
    const titles = (set) => [...set].map((id) => lib.items.get(id).title).filter((t) => !['Marknote overhaul', 'Research', 'Reading'].includes(t)).sort();
    assert.equal(lib.filter({}), null);
    assert.deepEqual(titles(lib.filter({ text: 'tag:kde tag:reference' })), ['Dolphin tree behaviour', 'KDE HIG excerpts']);
    assert.deepEqual(titles(lib.filter({ tags: ['qt', 'meetings'], any: true })), ['Qt Quick layouts', 'Weekly sync']);
    assert.deepEqual(titles(lib.filter({ text: 'dolphin' })), ['Dolphin tree behaviour']);
    assert.deepEqual(titles(lib.filter({ text: 'Dolphin', contents: true })), ['Design notes', 'Dolphin tree behaviour']);
    const visible = lib.filter({ text: 'notion' });
    assert.ok(visible.has(byTitle(lib, 'Research').id) && visible.has(byTitle(lib, 'Marknote overhaul').id));
});

test('save writes to Drive; reopening shows it', async () => {
    const { drive, lib, store } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    await lib.saveNote(scratch.id, '# Scratch\n\nEdited on the phone\n');
    assert.equal(drive.nodes.get(scratch.id).content, '# Scratch\n\nEdited on the phone\n');
    const lib2 = new Library({ drive, store: new MemoryStore() });
    await lib2.loadNotebooks();
    await lib2.openNotebook(lib2.notebooks.find((n) => n.name === 'Projects'));
    assert.equal(await lib2.readNote(scratch.id), '# Scratch\n\nEdited on the phone\n');
});

test('the same lines edited elsewhere meanwhile: ours stays in the note, theirs is the copy', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    drive.externalEdit(scratch.id, '# Scratch\n\nEdited on the desktop\n');
    const r = await lib.saveNote(scratch.id, '# Scratch\n\nEdited on the phone\n');
    assert.ok(r.conflictCopy);
    assert.match(r.conflictCopy.name, /^Scratch \(conflict \d{4}-\d\d-\d\d \d{4}\)\.md$/);
    assert.equal(drive.nodes.get(scratch.id).content, '# Scratch\n\nEdited on the phone\n');
    assert.equal(drive.nodes.get(r.conflictCopy.id).content, '# Scratch\n\nEdited on the desktop\n');
    assert.equal(lib.text(scratch.id), '# Scratch\n\nEdited on the phone\n');
    assert.equal(lib.text(r.conflictCopy.id), '# Scratch\n\nEdited on the desktop\n');
    // The next save is based on the version just uploaded, so it goes straight through.
    assert.deepEqual(await lib.saveNote(scratch.id, '# Scratch\n\nMerged\n'), {});
});

test('offline: saves and new notes wait, then upload', async () => {
    const { drive, lib, store } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    const real = { getMeta: drive.getMeta, createFile: drive.createFile };
    drive.getMeta = drive.createFile = async () => {
        throw new OfflineError('offline');
    };
    assert.deepEqual(await lib.saveNote(scratch.id, 'offline edit'), { queued: true });
    const fresh = await lib.createNote(null, 'Written offline');
    assert.ok(fresh.id.startsWith('local-'));
    await lib.saveNote(fresh.id, '# Written offline\n\nmore');
    assert.equal(lib.online, false);
    assert.equal(lib.pending, 2);

    // A reload while offline still shows both.
    const online = { ...real, listTree: drive.listTree, resolvePath: drive.resolvePath };
    for (const m of Object.keys(online)) {
        drive[m] = async () => {
            throw new OfflineError('offline');
        };
    }
    const lib2 = new Library({ drive, store });
    await lib2.loadNotebooks();
    await lib2.openNotebook(lib2.notebooks.find((n) => n.name === 'Projects'));
    assert.equal(lib2.text(scratch.id), 'offline edit');
    assert.equal(lib2.text(fresh.id), '# Written offline\n\nmore');
    assert.equal(byTitle(lib2, 'Written offline').pending, true);
    Object.assign(drive, online);

    await lib.flushOutbox();
    assert.equal(lib.pending, 0);
    assert.equal(drive.nodes.get(scratch.id).content, 'offline edit');
    const created = drive.findByPath('Marknote/Projects/Written offline.md');
    assert.equal(created.content, '# Written offline\n\nmore');
    assert.ok(!lib.items.has(fresh.id));
    assert.ok(lib.items.has(created.id));
});

test('create, rename, move, trash; folder icon', async () => {
    const { drive, lib } = await setup();
    const folder = await lib.createFolder(null, 'Ideas');
    const n = await lib.createNote(folder.id, 'First idea');
    assert.equal(drive.pathOf(n.id), 'Marknote/Projects/Ideas/First idea.md');
    assert.match(lib.text(n.id), /^---\nid: [0-9A-Z]{26}\ncreated: .+\n---\n\n# First idea\n$/);
    const n2 = await lib.createNote(folder.id, 'First idea');
    assert.equal(n2.name, 'First idea 2.md');
    await lib.rename(n2.id, 'Second idea');
    assert.equal(drive.pathOf(n2.id), 'Marknote/Projects/Ideas/Second idea.md');
    await lib.move(n2.id, null);
    assert.equal(drive.pathOf(n2.id), 'Marknote/Projects/Second idea.md');
    await assert.rejects(lib.move(folder.id, folder.id), /itself/);
    await lib.setFolderIcon(folder.id, '💡');
    assert.equal(lib.items.get(folder.id).icon, '💡');
    assert.match(drive.findByPath('Marknote/Projects/Ideas/.directory').content, /X-Marknote-Emoji=💡/);
    await lib.trash(folder.id);
    assert.equal(drive.nodes.get(n.id).trashed, true);
    assert.ok(!lib.items.has(n.id));
});

test('tags and icon edit the front matter and keep the body', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    await lib.setTags(scratch.id, ['#home', 'two words', 'home']);
    await lib.setIcon(scratch.id, '📝');
    const text = drive.nodes.get(scratch.id).content;
    const { raw, body } = FM.split(text);
    assert.deepEqual(FM.parse(raw).tags, ['home', 'two-words']);
    assert.equal(FM.parse(raw).icon, '📝');
    assert.ok(FM.parse(raw).id);
    assert.equal(body, '# Scratch\n\nA plain note without front matter.\n');
    assert.deepEqual(byTitle(lib, 'Scratch').tags, ['home', 'two-words']);
});

test('.directory helpers keep other keys', () => {
    const text = '[Desktop Entry]\nIcon=folder-blue\nX-MarkNote-Color=#fff\n\n[Other]\nA=1\n';
    const edited = editDirectory(text, { 'X-Marknote-Emoji': '💡', Icon: null });
    assert.equal(edited, '[Desktop Entry]\nX-MarkNote-Color=#fff\nX-Marknote-Emoji=💡\n\n[Other]\nA=1\n');
    assert.deepEqual(parseDirectory(edited), { 'X-MarkNote-Color': '#fff', 'X-Marknote-Emoji': '💡' });
    assert.equal(editDirectory('', { 'X-Marknote-Emoji': '🌱' }), '[Desktop Entry]\nX-Marknote-Emoji=🌱\n');
});

test('conflict names are unique', () => {
    const now = new Date(2026, 10, 24, 9, 15);
    assert.equal(conflictName('Note.md', new Set(), now), 'Note (conflict 2026-11-24 0915).md');
    assert.equal(conflictName('Note.md', new Set(['Note (conflict 2026-11-24 0915).md']), now), 'Note (conflict 2026-11-24 0915 2).md');
});

test('quick successive saves of one note never conflict with each other', async () => {
    const { drive, lib } = await setup();
    const scratch = byTitle(lib, 'Scratch');
    drive.latency = 5;
    const results = await Promise.all([
        lib.saveNote(scratch.id, 'one'),
        lib.setTags(scratch.id, ['a']),
        lib.saveNote(scratch.id, FM.join(FM.split(lib.text(scratch.id)).raw, 'three')),
    ]);
    assert.ok(results.every((r) => !r.conflictCopy), JSON.stringify(results));
    assert.ok(![...drive.nodes.values()].some((n) => n.name.includes('conflict')));
    const final = drive.nodes.get(scratch.id).content;
    assert.equal(FM.split(final).body, 'three');
    assert.deepEqual(FM.parse(FM.split(final).raw).tags, ['a']);
});

test('images: index, desktop file:// links, relative links, upload next to the note', async () => {
    const { drive, lib } = await setup();
    const rich = byTitle(lib, 'Rich note');
    assert.ok(lib.files.has('Rich note_1732400000000.svg'));
    assert.deepEqual(lib.resolveImage(rich.id, 'Rich%20note_1732400000000.svg'), { path: 'Rich note_1732400000000.svg' });
    const feature = byTitle(lib, 'Feature list');
    assert.deepEqual(lib.resolveImage(feature.id, 'file:///home/me/Documents/Notes/Projects/Marknote%20overhaul/Feature%20list_1732400000000.svg'),
        { path: 'Marknote overhaul/Feature list_1732400000000.svg' });
    assert.deepEqual(lib.resolveImage(feature.id, '../Rich note_1732400000000.svg'), { path: 'Rich note_1732400000000.svg' });
    assert.deepEqual(lib.resolveImage(feature.id, 'https://example.com/a.png'), { external: 'https://example.com/a.png' });
    assert.ok(lib.resolveImage(feature.id, 'nope.png').missing);
    // Images are not notes: not in the tree.
    assert.ok(![...lib.items.values()].some((i) => i.name.endsWith('.svg')));

    const link = await lib.addImage(feature.id, new Blob(['png-bytes'], { type: 'image/png' }), 'photo.jpg');
    assert.match(link, /^Feature%20list_\d+\.jpg$/);
    const stored = drive.findByPath(`Marknote/Projects/Marknote overhaul/${decodeURI(link)}`);
    assert.ok(stored, 'stored next to the note');
    assert.equal(stored.mimeType, 'image/jpeg');
    assert.deepEqual(lib.resolveImage(feature.id, link), { path: `Marknote overhaul/${decodeURI(link)}` });
    assert.equal(await (await drive.getBlob(stored.id)).text(), 'png-bytes');
});

test('manual order: KDE list format, placing, renaming, new notes last', async () => {
    const { lib, drive } = await setup();
    const { parseConfigList, formatConfigList, sortManual } = await import('../src/library.js');
    // Exactly what KConfig writes (see src/autotests/ordertest.cpp).
    const kconfig = 'a\\\\,b.md,back\\\\\\\\slash.md, lead,trail ,plain.md,ünï.md';
    const list = parseConfigList(kconfig);
    assert.deepEqual(list, ['a,b.md', 'back\\slash.md', ' lead', 'trail ', 'plain.md', 'ünï.md']);
    assert.equal(formatConfigList(list), kconfig);

    const top = () => sortManual(lib.children(null), lib.orderOf(null)).map((i) => i.title);
    // Nothing arranged yet: by title, folders and notes mixed (as on the desktop).
    assert.deepEqual(top(), [...top()].sort((a, b) => a.toLowerCase().localeCompare(b.toLowerCase())));
    assert.ok(top().indexOf('Marknote overhaul') > top().indexOf('Long checklist'));
    const weekly = byTitle(lib, 'Weekly sync');
    const first = sortManual(lib.children(null), lib.orderOf(null))[0];
    await lib.placeInOrder(weekly.id, first.id, false);
    assert.equal(top()[0], 'Weekly sync');
    // Written to the notebook's .directory on Drive, other keys kept.
    const dir = (await drive.listChildren(lib.notebook.id)).find((f) => f.name === '.directory');
    const text = await drive.getText(dir.id);
    assert.match(text, /X-Marknote-Order=Weekly sync\.md,/);
    assert.match(text, /X-MarkNote-Color=#2d7fb8/);

    // Into a folder, after a given note.
    const design = byTitle(lib, 'Design notes');
    const scratch = byTitle(lib, 'Scratch');
    await lib.placeInOrder(scratch.id, design.id, true);
    assert.equal(scratch.parentId, design.parentId);
    const inFolder = sortManual(lib.children(design.parentId), lib.orderOf(design.parentId)).map((i) => i.title);
    assert.equal(inFolder[inFolder.indexOf('Design notes') + 1], 'Scratch');

    // Renaming keeps the place; a new note goes last.
    await lib.rename(weekly.id, 'Monday sync');
    assert.equal(top()[0], 'Monday sync');
    await lib.createNote(null, 'AAA new');
    assert.equal(top().at(-1), 'AAA new');
});

test('moving a note takes its own attachments along, not shared ones', async () => {
    const { drive, lib } = await setup();
    const trip = byTitle(lib, 'Trip to Lisbon');
    const overhaul = byTitle(lib, 'Marknote overhaul');
    await lib.readNote(trip.id);
    await lib.move(trip.id, overhaul.id);
    assert.equal(trip.movedFiles, 1);
    const pdf = [...drive.nodes.values()].find((n) => n.name === 'Itinerary.pdf');
    assert.deepEqual(pdf.parents, [overhaul.id]);
    assert.ok(lib.files.has('Marknote overhaul/Itinerary.pdf'));
    assert.deepEqual(lib.resolveImage(trip.id, 'Itinerary.pdf'), { path: 'Marknote overhaul/Itinerary.pdf' });

    // A file another note next to it also links stays where it is.
    const other = await lib.createNote(overhaul.id, 'Also links');
    await lib.saveNote(other.id, '# Also links\n\n[📎 Itinerary.pdf](Itinerary.pdf)\n');
    await lib.move(trip.id, null);
    assert.equal(trip.movedFiles, 0);
    assert.deepEqual([...drive.nodes.values()].find((n) => n.name === 'Itinerary.pdf').parents, [overhaul.id]);
});

test('looking at many items at once gives the same answers', async () => {
    const { lib } = await setup();
    const weekly = byTitle(lib, 'Weekly sync');
    await lib.moveUnder(byTitle(lib, 'Scratch').id, weekly.id); // a sub-page: a folder of the note's name
    const look = () => [...lib.items.values()].map((i) => [i.name, lib.children(i.id).map((c) => c.id), lib.subpagesFolder(i.id)?.id ?? null, lib.isSubpagesFolder(i)]);
    const plain = look();
    assert.ok(plain.some(([name, , sub]) => name === 'Weekly sync.md' && sub));
    assert.deepEqual(lib.withIndex(look), plain);
    assert.deepEqual(lib.withIndex(() => lib.children(null)), lib.children(null));
    assert.throws(() => lib.withIndex(() => { throw new Error('no'); }), /no/);
    assert.equal(lib.index, null); // not kept: items change in place
});

test('many notes that load are shown now and then, not after each few', async () => {
    const drive = new FakeDrive();
    const nb = drive.add('root', 'Many', FOLDER);
    for (let i = 0; i < 300; ++i) drive.add(nb.id, `Note ${i}.md`, 'text/markdown', `# Note ${i}\n`);
    const lib = new Library({ drive, store: new MemoryStore() });
    let told = 0;
    lib.addEventListener('tree', () => { told += 1; });
    await lib.openNotebook({ id: nb.id, name: 'Many' });
    assert.equal(lib.texts.size, 300);
    assert.ok(told >= 1 && told < 15, `${told} times`);
});
