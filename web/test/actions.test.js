// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import * as A from '../src/actions.js';
import * as Todo from '../src/todo.js';
import * as FM from '../src/frontmatter.js';
import { mergeNote, merge3 } from '../src/merge.js';
import { FakeDrive, seedDemo } from '../src/fakedrive.js';
import { Library } from '../src/library.js';
import { MemoryStore } from '../src/store.js';
import * as Flow from '../src/actionflow.js';

const fixtures = JSON.parse(readFileSync(new URL('../../src/autotests/data/action.json', import.meta.url), 'utf8'));

const flat = (body) => Todo.findBlocks(body).flatMap((b) => [...b.open, ...b.done]).map((i) => ({ text: i.text, checked: i.checked, due: i.due, done: i.done, id: i.id }));

// What each kind of shared case calls (the desktop test does the same with its own port).
const runners = {
    items: (c) => flat(c.input),
    find: (c) => {
        const loc = A.findRow(A.buildIndex(c.input), c.id);
        return loc ? { block: loc.block, list: loc.list, index: loc.index, line: loc.line, text: loc.item.text } : null;
    },
    edit: (c) => A.editRow(c.input, c.id, c.op, c.today),
    'todo-op': (c) => Todo.apply(c.input, c.op, c.today),
    append: (c) => {
        const out = A.appendRow(c.input, c.block, c.row, { today: c.today });
        if (c.expected?.fresh) return { fresh: out.id !== c.row.id && A.isRowId(out.id) && out.text.includes(`^${out.id}`) && out.text.includes('^aaaa') };
        return out && { text: out.text, id: out.id };
    },
    move: (c) => {
        const taken = A.takeRow(c.src, c.id, c.today);
        const put = taken && A.putRow(c.dst, c.block, taken.row, { today: c.today });
        if (c.expected && 'sameId' in c.expected) return { sameId: put.id === c.id };
        return put && { src: taken.text, dst: put.text, id: put.id };
    },
    'move-within': (c) => {
        const taken = A.takeRow(c.input, c.id, c.today);
        const put = A.putRow(taken.text, c.block, taken.row, { today: c.today });
        return { text: put.text, id: put.id };
    },
    'card-read': (c) => {
        const card = A.parseCardLine(c.line);
        return card && { id: card.id, to: card.to, meta: card.meta };
    },
    'card-write': (c) => A.cardLine(c.card),
    cards: (c) => A.findCards(c.input).map((x) => ({ start: x.start, id: x.id, to: x.to })),
    inbox: (c) => ({ inbox: A.isInboxText(c.input), empty: A.isEmptyInbox(c.input) }),
    destinations: (c) => {
        const r = A.destinations(c.notes, c.inboxId);
        return { labels: r.entries.map((e) => e.label), keys: r.entries.map((e) => `${e.itemId}#${e.block}`), skipped: r.skipped };
    },
    merge: (c) => mergeNote(c.base, c.ours, c.theirs),
};

for (const c of fixtures.cases) {
    test(`shared: ${c.kind}: ${c.name}`, () => {
        assert.ok(runners[c.kind], `unknown kind ${c.kind}`);
        assert.deepEqual(runners[c.kind](c), c.expected);
    });
}

test('ids survive every to-do operation', () => {
    const start = '<!-- marknote-todo -->\n- [ ] A 📅 2026-12-01 ^aaaa\n- [ ] B ^bbbb\n  notes\n- [ ] C ^cccc\n';
    const lineOf = (b, id) => A.findRow(A.buildIndex(b), id).line;
    const ops = [
        ['aaaa', (l) => ({ type: 'toggle', line: l })], ['aaaa', (l) => ({ type: 'toggle', line: l })],
        ['bbbb', (l) => ({ type: 'due', line: l, date: '2026-12-03' })], ['bbbb', (l) => ({ type: 'due', line: l, date: null })],
        ['cccc', (l) => ({ type: 'move', line: l, to: 0 })], ['aaaa', (l) => ({ type: 'text', line: l, text: 'Changed' })],
        ['bbbb', (l) => ({ type: 'toggle', line: l, checked: true })], ['bbbb', (l) => ({ type: 'toggle', line: l, checked: false })],
        ['cccc', () => ({ type: 'sort', line: 0, sort: 'due' })],
    ];
    let out = start;
    for (const [id, make] of ops) {
        const op = make(lineOf(out, id));
        const next = Todo.apply(out, op, '2026-12-11');
        assert.ok(next !== null, JSON.stringify(op));
        out = next;
        assert.deepEqual(flat(out).map((i) => i.id).sort(), ['aaaa', 'bbbb', 'cccc'], JSON.stringify(op));
    }
    assert.equal(Todo.toggleLine(start, 1, true, '2026-12-11').includes('^aaaa'), true);
    // The id is the last token, after the dates, and dates are still read before it.
    assert.match(Todo.apply(start, { type: 'toggle', line: 1 }, '2026-12-11'), /- \[x\] A 📅 2026-12-01 ✅ 2026-12-11 \^aaaa/);
});

test('a row id in a note body is not shown in the rendered text', async () => {
    const { renderUnsafeForTests } = await import('../src/markdown.js');
    const html = renderUnsafeForTests('<!-- marknote-todo -->\n- [ ] Call Sam 📅 2026-12-20 ^a3f9\n\n<!-- marknote-action {"id":"a3f9","to":"N1"} -->\n');
    assert.ok(!html.includes('^a3f9'));
    assert.match(html, /class="action-card-host" data-action-line="3"/);
});

test('row ids are unique in a note and fresh ones avoid the taken ones', () => {
    const taken = new Set();
    let n = 0;
    const rand = () => (n++ % 2 ? 0.5 : 0); // "aaaa", then "i..." style repeated: forces collisions
    const first = A.newRowId(taken, rand);
    taken.add(first);
    const second = A.newRowId(taken, rand);
    assert.notEqual(first, second);
    for (let i = 0; i < 2000; ++i) taken.add(A.newRowId(taken));
    assert.equal(taken.size, 2001);
    assert.ok([...taken].every(A.isRowId));
});

// ---- the memoised index -------------------------------------------------------

test('the row index is parsed once per note text, however many cards ask', () => {
    A.clearIndexMemo();
    const note = '# N\n\n<!-- marknote-todo -->\n' + Array.from({ length: 200 }, (_, i) => `- [ ] Row ${i} ^r${String(i).padStart(3, '0')}`).join('\n') + '\n';
    const before = A.stats.parses;
    for (let i = 0; i < 200; ++i) assert.equal(A.findRow(A.indexFor('note1', note), `r${String(i).padStart(3, '0')}`).item.text, `Row ${i}`);
    assert.equal(A.stats.parses - before, 1);
    // The same text as a different string object is still the same text.
    A.indexFor('note1', '# N\n\n' + note.slice(5));
    assert.equal(A.stats.parses - before, 1);
    // A changed text is parsed again, once.
    const changed = note + '- [ ] More ^more\n';
    A.indexFor('note1', changed);
    A.indexFor('note1', changed);
    assert.equal(A.stats.parses - before, 2);
    assert.ok(A.findRow(A.indexFor('note1', changed), 'more'));
    // Notes without a to-do block are not parsed at all.
    A.indexFor('plain', '# Plain\n\nText');
    assert.equal(A.stats.parses - before, 2);
});

test('resolving 200 cards on one note is a lookup, not a scan', async () => {
    const { lib } = await setup();
    const n = await lib.createNote(null, 'Big');
    const rows = Array.from({ length: 200 }, (_, i) => `- [ ] Row ${i} ^r${String(i).padStart(3, '0')}`).join('\n');
    await lib.saveNote(n.id, FM.join(FM.setValue(FM.split(lib.text(n.id)).raw, 'id', 'BIGNOTE'), `# Big\n\n<!-- marknote-todo -->\n${rows}\n`));
    A.clearIndexMemo();
    const before = A.stats.parses;
    const t0 = performance.now();
    for (let i = 0; i < 200; ++i) {
        const r = Flow.resolveCard(lib, { id: `r${String(i).padStart(3, '0')}`, to: 'BIGNOTE' });
        assert.equal(r.status, 'ok');
        assert.equal(r.row.text, `Row ${i}`);
    }
    const ms = performance.now() - t0;
    assert.equal(A.stats.parses - before, 1);
    assert.ok(ms < 100, `200 cards resolved in ${ms.toFixed(1)} ms`);
    // The target moving to another note id, or a missing row, are told apart.
    assert.equal(Flow.resolveCard(lib, { id: 'zzzz', to: 'BIGNOTE' }).status, 'no-row');
    assert.equal(Flow.resolveCard(lib, { id: 'r001', to: 'NOPE' }).status, 'no-note');
});

// ---- the library: inbox, destinations, capture, move -------------------------------

async function setup() {
    const drive = seedDemo(new FakeDrive());
    const lib = new Library({ drive, store: new MemoryStore() });
    await lib.loadNotebooks();
    await lib.openNotebook(lib.notebooks.find((n) => n.name === 'Projects'));
    return { drive, lib };
}

/** A context for cards held by a note that is not being edited. */
const ctxFor = (lib, id, toasts = []) => ({ noteId: id, text: () => lib.text(id), apply: (t) => lib.saveNote(id, t), toast: (m) => toasts.push(m), open() {} });

test('the Inbox is made on the first capture, hidden while empty, shown with content', async () => {
    const { lib } = await setup();
    const source = [...lib.items.values()].find((i) => i.title === 'Scratch');
    const ctx = ctxFor(lib, source.id);
    assert.equal(lib.inboxItem(), null);
    assert.equal(lib.hiddenInboxId(), null);
    const dests = Flow.destinationsOf(lib, ctx);
    assert.equal(dests.entries[0].label, 'Inbox');
    assert.equal(dests.entries[0].itemId, null);

    const card = await Flow.capture(lib, ctx, { text: 'Call Sam', due: '2026-12-20', dest: dests.entries[0] });
    const inbox = lib.inboxItem();
    assert.equal(inbox.name, 'Inbox.md');
    assert.equal(inbox.parentId, null);
    const text = lib.text(inbox.id);
    assert.match(text, /^---\nid: [0-9A-Z]{26}\ncreated: [^\n]+\ninbox: true\n---\n\n# Inbox\n\n<!-- marknote-todo -->\n- \[ \] Call Sam 📅 2026-12-20 \^[a-z0-9]{4}\n$/);
    assert.equal(card.to, FM.parse(FM.split(text).raw).id);
    assert.equal(lib.hiddenInboxId(), null, 'with a row it is shown');
    const hit = Flow.resolveCard(lib, card, ctx);
    assert.equal(hit.status, 'ok');
    assert.equal(hit.place, 'Inbox');

    // Done rows count as content; with nothing left it is hidden again.
    await Flow.editFromCard(lib, ctx, card, { type: 'toggle', checked: true });
    assert.equal(lib.hiddenInboxId(), null);
    assert.match(lib.text(inbox.id), /Done \(1\)/);
    await lib.saveNote(inbox.id, A.newInboxText(new Date()).replace(/id: \w+/, `id: ${card.to}`));
    assert.equal(lib.hiddenInboxId(), inbox.id);
    const all = lib.filter({ text: 'inbox' });
    assert.ok(!all.has(inbox.id), 'hidden from the filter');
    // The next capture reuses it (no second Inbox).
    await Flow.capture(lib, ctx, { text: 'Again', dest: Flow.destinationsOf(lib, ctx).entries[0] });
    assert.equal([...lib.items.values()].filter((i) => i.inbox).length, 1);
    assert.equal(lib.hiddenInboxId(), null);
});

test('the first Inbox by path wins when there are several', async () => {
    const { lib } = await setup();
    const a = await lib.createNote(null, 'Zed');
    const b = await lib.createNote(null, 'Alpha');
    for (const n of [a, b]) await lib.editFrontMatter(n.id, (raw) => FM.setValue(raw, 'inbox', true));
    assert.equal(lib.inboxItem().title, 'Alpha');
});

test('capture appends to the bottom of the chosen list; to the same note it is one save', async () => {
    const { drive, lib } = await setup();
    const note = [...lib.items.values()].find((i) => i.title === 'Long checklist');
    const body = (t) => FM.split(t).body;
    await lib.saveNote(note.id, FM.join(FM.split(lib.text(note.id)).raw, '# Long checklist\n\n## Chores\n\n<!-- marknote-todo -->\n- [ ] One ^one1\n'));
    const ctx = ctxFor(lib, note.id);
    const dests = Flow.destinationsOf(lib, ctx);
    const mine = dests.entries.find((e) => e.itemId === note.id);
    assert.equal(mine.label, 'Long checklist › Chores (1 open)');
    const calls = drive.calls;
    const card = await Flow.capture(lib, ctx, { text: 'Two', dest: mine });
    assert.match(body(lib.text(note.id)), /- \[ \] One \^one1\n- \[ \] Two \^[a-z0-9]{4}\n/);
    assert.equal(card.to, FM.parse(FM.split(lib.text(note.id)).raw).id);
    assert.ok(drive.calls - calls < 12, 'only that note is written');
});

test('moving a card moves the row (open and done), keeps notes, writes the new place first', async () => {
    const { lib } = await setup();
    const make = async (title, todo) => {
        const n = await lib.createNote(null, title);
        await lib.saveNote(n.id, FM.join(FM.split(lib.text(n.id)).raw, `# ${title}\n\n${todo}`));
        return n;
    };
    const a = await make('List A', '<!-- marknote-todo -->\n- [ ] Task ^t001\n    a note\n- [ ] Other ^o002\n');
    const b = await make('List B', '<!-- marknote-todo -->\n- [ ] Existing ^e003\n');
    const holder = await make('Holder', 'Cards:\n');
    const idA = FM.parse(FM.split(lib.text(a.id)).raw).id;
    const idB = FM.parse(FM.split(lib.text(b.id)).raw).id;
    await lib.saveNote(holder.id, lib.text(holder.id) + `\n${A.cardLine({ id: 't001', to: idA })}\n`);
    const ctx = ctxFor(lib, holder.id);
    const order = [];
    const save = lib.saveNote.bind(lib);
    lib.saveNote = (id, t) => (order.push(id), save(id, t));

    const dest = Flow.destinationsOf(lib, ctx).entries.find((e) => e.itemId === b.id);
    const card = { id: 't001', to: idA };
    const next = await Flow.moveCard(lib, ctx, card, dest, 3);
    assert.equal(next.to, idB);
    assert.deepEqual(order, [b.id, holder.id, a.id], 'new place, then the card, then the old place');
    assert.match(lib.text(b.id), /- \[ \] Existing \^e003\n- \[ \] Task \^t001\n {4}a note\n/);
    assert.ok(!lib.text(a.id).includes('Task'));
    assert.ok(lib.text(a.id).includes('Other ^o002'));
    assert.ok(lib.text(holder.id).includes(A.cardLine({ id: 't001', to: idB })));
    assert.equal(Flow.resolveCard(lib, next, ctx).place, 'List B › to-do list 1', 'the note title as a heading is not a place');

    // A done row stays done in the new list.
    await Flow.editFromCard(lib, ctx, next, { type: 'toggle', checked: true });
    const destA = Flow.destinationsOf(lib, ctx).entries.find((e) => e.itemId === a.id);
    const back = await Flow.moveCard(lib, ctx, next, destA, 3);
    const r = Flow.resolveCard(lib, back, ctx);
    assert.equal(r.loc.list, 'done');
    assert.equal(r.row.checked, true);
    assert.ok(r.row.done);
    assert.match(lib.text(a.id), /Done \(1\)/);
    assert.ok(!lib.text(b.id).includes('t001'));
});

test('a failed write of the new place leaves the row where it was', async () => {
    const { lib } = await setup();
    const make = async (title, todo) => {
        const n = await lib.createNote(null, title);
        await lib.saveNote(n.id, FM.join(FM.split(lib.text(n.id)).raw, `# ${title}\n\n${todo}`));
        return n;
    };
    const a = await make('From', '<!-- marknote-todo -->\n- [ ] Task ^t001\n');
    const b = await make('To', '<!-- marknote-todo -->\n');
    const idA = FM.parse(FM.split(lib.text(a.id)).raw).id;
    const ctx = ctxFor(lib, a.id);
    const save = lib.saveNote.bind(lib);
    lib.saveNote = (id, t) => (id === b.id ? Promise.reject(new Error('offline')) : save(id, t));
    const dest = Flow.destinationsOf(lib, ctx).entries.find((e) => e.itemId === b.id);
    await assert.rejects(Flow.moveCard(lib, ctx, { id: 't001', to: idA }, dest), /offline/);
    assert.ok(lib.text(a.id).includes('Task ^t001'));
});

test('editing a card edits the row in its list; locked and missing targets say so', async () => {
    const { lib } = await setup();
    const n = await lib.createNote(null, 'Target');
    await lib.saveNote(n.id, FM.join(FM.split(lib.text(n.id)).raw, '# Target\n\n<!-- marknote-todo -->\n- [ ] Task ^t001\n'));
    const to = FM.parse(FM.split(lib.text(n.id)).raw).id;
    const ctx = ctxFor(lib, 'other');
    const card = { id: 't001', to };
    assert.equal(await Flow.editFromCard(lib, ctx, card, { type: 'text', text: 'Renamed' }), true);
    assert.equal(await Flow.editFromCard(lib, ctx, card, { type: 'due', date: '2026-12-24' }), true);
    assert.match(lib.text(n.id), /- \[ \] Renamed 📅 2026-12-24 \^t001\n/);
    await Flow.editFromCard(lib, ctx, card, { type: 'toggle', checked: true });
    assert.equal(Flow.resolveCard(lib, card, ctx).loc.list, 'done');
    assert.equal(await Flow.editFromCard(lib, ctx, { id: 'zzzz', to }, { type: 'toggle', checked: true }), false);
    // Deleting the row in the list leaves the card "not found".
    await lib.saveNote(n.id, FM.join(FM.split(lib.text(n.id)).raw, '# Target\n'));
    assert.equal(Flow.resolveCard(lib, card, ctx).status, 'no-row');
});

test('the destination list is built when asked, cached until the tree changes, and skips what is not loaded', async () => {
    const { lib } = await setup();
    for (let i = 0; i < 3; ++i) {
        const n = await lib.createNote(null, `List ${i}`);
        await lib.saveNote(n.id, FM.join(FM.split(lib.text(n.id)).raw, `# List ${i}\n\n## Part\n\n<!-- marknote-todo -->\n- [ ] x ^x00${i}\n`));
    }
    const first = Flow.destinationsOf(lib);
    assert.equal(first.entries[0].label, 'Inbox');
    assert.equal(first.entries.filter((e) => /^List \d › Part/.test(e.label)).length, 3);
    const total = first.entries.length;
    assert.equal(Flow.destinationsOf(lib), first, 'cached');
    const hidden = [...lib.items.values()].find((i) => i.title === 'List 0');
    lib.texts.delete(hidden.id);
    lib.emit('tree');
    const second = Flow.destinationsOf(lib);
    assert.notEqual(second, first);
    assert.equal(second.entries.length, total - 1);
    assert.equal(second.skipped, 1);
});

test('the destination list of a 500-note notebook is quick, and a rebuild re-parses only changed notes', async () => {
    const notes = Array.from({ length: 500 }, (_, i) => ({
        id: `n${i}`, title: `Note ${i}`, path: `Note ${i}.md`,
        text: i % 5 ? `# Note ${i}\n\nSome text\n`.repeat(20) : `# Note ${i}\n\n## Part\n\n<!-- marknote-todo -->\n- [ ] a ^a${String(i).padStart(3, '0')}\n- [ ] b ^b${String(i).padStart(3, '0')}\n`,
    }));
    A.clearIndexMemo();
    const t0 = performance.now();
    const cold = A.destinations(notes, null);
    const coldMs = performance.now() - t0;
    assert.equal(cold.entries.length, 101);
    const before = A.stats.parses;
    const t1 = performance.now();
    A.destinations(notes, null);
    const warmMs = performance.now() - t1;
    assert.equal(A.stats.parses - before, 0);
    console.log(`# destinations of 500 notes: cold ${coldMs.toFixed(1)} ms, warm ${warmMs.toFixed(1)} ms`);
    assert.ok(coldMs < 250 && warmMs < 50);
});

// ---- merge ---------------------------------------------------------------------

test('merge3: both sides append at the same place in an open list keeps both; other overlaps still conflict', () => {
    const base = '<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n\ntext\n';
    const ours = '<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n- [ ] ours\n\ntext\n';
    const theirs = '<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n- [ ] theirs\n\ntext\n';
    assert.equal(merge3(base, ours, theirs), '<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n- [ ] ours\n- [ ] theirs\n\ntext\n');
    // In the middle of the list, too.
    assert.equal(merge3(base, base.replace('- [ ] a\n', '- [ ] a\n- [ ] o\n'), base.replace('- [ ] a\n', '- [ ] a\n- [ ] t\n')), '<!-- marknote-todo -->\n- [ ] a\n- [ ] o\n- [ ] t\n- [ ] b\n\ntext\n');
    // Several rows from each side.
    const two = base.replace('- [ ] b\n', '- [ ] b\n- [ ] o1\n- [ ] o2\n');
    assert.equal(merge3(base, two, theirs), '<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n- [ ] o1\n- [ ] o2\n- [ ] theirs\n\ntext\n');
    // Not a task line, not a to-do block, one side also deletes: unchanged behaviour.
    assert.equal(merge3(base, base.replace('- [ ] b\n', '- [ ] b\nplain\n'), theirs), null);
    assert.equal(merge3('- [ ] a\n', '- [ ] a\n- [ ] o\n', '- [ ] a\n- [ ] t\n'), null);
    // One side changes the item the other adds after: two items.
    assert.equal(merge3(base, base.replace('- [ ] b\n', '- [ ] ours\n'), theirs), '<!-- marknote-todo -->\n- [ ] a\n- [ ] ours\n- [ ] theirs\n\ntext\n');
    assert.equal(merge3(base, ours.replace('- [ ] a\n', ''), theirs), '<!-- marknote-todo -->\n- [ ] b\n- [ ] ours\n- [ ] theirs\n\ntext\n'); // far enough apart
    // A last line without a line break is not glued to the other side's.
    const bare = '<!-- marknote-todo -->\n- [ ] a\n';
    assert.equal(merge3(bare, bare + '- [ ] o', bare + '- [ ] t\n'), '<!-- marknote-todo -->\n- [ ] a\n- [ ] o\n- [ ] t\n');
});

test('merging keeps both appended rows with their own ids, and nothing is lost on the other side', () => {
    const base = A.newInboxText(new Date(2026, 11, 11, 9, 0, 0));
    const withRow = (t, text, id) => A.appendRow(t, 0, { text, id }).text;
    const merged = mergeNote(base, withRow(base, 'Ours', 'our1'), withRow(base, 'Theirs', 'the1'));
    assert.deepEqual(flat(FM.split(merged).body).map((i) => i.id), ['our1', 'the1']);
});

test('the row-id check also applies to new inboxes: front matter writes inbox as a boolean', () => {
    const raw = FM.setValue('id: X', 'inbox', true);
    assert.equal(raw, 'id: X\ninbox: true');
    assert.equal(FM.parse(raw).inbox, true);
    assert.equal(FM.parse(FM.setValue(raw, 'inbox', '')).inbox, false);
    assert.equal(FM.parse('id: X\ncustom: 1').inbox, false);
});
