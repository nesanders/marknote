// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Random work on shared notes: devices with several tabs each type, create
// notes, go offline, lose answers of requests, switch notebooks and close tabs
// in the middle of anything, while others edit and delete the same notes. In
// the end everyone is online again, and then
//   - everything typed is in a note on Drive (unless someone removed it),
//   - nothing waits any more, and all tabs show what Drive has,
//   - no note is doubled, and none has a conflict copy if no one else was there,
//   - of an encrypted notebook, nothing readable was ever stored anywhere.
//
//   node test/random-sync.mjs [first seed] [last seed] [steps] [options as JSON]
//
// Options: devices (2), tabs (2, per device), others (true: edits from outside),
// trash (true: deletions from outside), enc (false: an encrypted notebook),
// trace (false: what the library does goes into the log).
// Timing differs from run to run, so a seed need not fail again: LOG=<prefix>
// writes what happened in each failed round to <prefix>_<seed>.txt.

import { FakeDrive } from '../src/fakedrive.js';
import { FOLDER, OfflineError } from '../src/drive.js';
import { Library } from '../src/library.js';
import { MemoryStore } from '../src/store.js';
import * as Vault from '../src/vault.js';
import { FakeLocks } from './fakelocks.js';

const REQUESTS = new Set(['listChildren', 'findFolder', 'resolvePath', 'listTree', 'getText', 'getBlob', 'getMeta', 'createFile', 'updateFile', 'createFolder', 'rename', 'move', 'trash', 'generateIds']);
const TOKEN = /<\d+>/g;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const never = () => new Promise(() => {});

/** The same random numbers for the same seed (mulberry32). */
function random(seed) {
    return () => {
        seed = (seed + 0x6d2b79f5) | 0;
        let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
        t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

let made; // one vault for all rounds: making one is slow on purpose

export async function round(seed, steps = 60, { devices: deviceCount = 2, tabs: tabCount = 2, others = true, trash = true, enc = false, trace = false } = {}) {
    const rand = random(seed);
    const pick = (list) => list[Math.floor(rand() * list.length)];
    const log = [];
    const say = (...words) => log.push(words.join(' '));

    if (enc) made ??= await Vault.createVault('password');
    const seal = async (text) => (enc ? Vault.encryptNote(text, made.key) : text);
    const read = async (text) => (Vault.isEncryptedNote(text) ? Vault.decryptNote(text, made.key) : text);

    const drive = new FakeDrive();
    const root = drive.add('root', 'Marknote', FOLDER);
    const book = drive.add(root.id, 'Book', FOLDER);
    const plain = drive.add(root.id, 'Plain', FOLDER);
    for (let n = 0; n < 3; ++n) drive.add(book.id, `N${n}.md`, 'text/markdown', await seal(Array.from({ length: 8 }, (_, k) => `note ${n} line ${k}`).join('\n') + '\n'));
    drive.add(plain.id, 'Other.md', 'text/markdown', 'other\nnote\n');
    if (enc) drive.add(drive.add(book.id, '.marknote', FOLDER).id, 'vault.json', 'application/json', JSON.stringify(made.vault));

    const typed = new Map(); // token -> who typed it where
    const removed = new Set(); // tokens someone removed on purpose
    let next = 0;
    const devices = Array.from({ length: deviceCount }, (_, i) => ({ name: `D${i}`, store: new MemoryStore(), locks: new FakeLocks(), offline: false, lossy: 0, tabs: [] }));
    const allTabs = () => devices.flatMap((d) => d.tabs);

    // The shared Drive over a device's connection. Between looking at a note's
    // version and writing it, no one else writes: Drive offers no way to be safe
    // from that, so it is not what is tested here.
    const connection = (dev, at) => new Proxy(drive, {
        get(target, name) {
            const value = target[name];
            if (!REQUESTS.has(name)) return typeof value === 'function' ? value.bind(target) : value;
            return async (...args) => {
                if (!at.writing) await sleep(rand() * 3);
                if (dev.offline || rand() < dev.lossy) throw new OfflineError('offline');
                const answer = await value.apply(target, args);
                if (!at.writing) await sleep(rand() * 3);
                if (dev.offline || rand() < dev.lossy) {
                    say(`  ${dev.name}: the answer of ${name} ${args[0]} is lost`);
                    throw new OfflineError('answer lost');
                }
                return answer;
            };
        },
    });

    // ---- A tab, with one note in the editor (as ui/NoteView.jsx does it) ----
    const takeText = (tab) => {
        const e = tab.editor;
        const text = e && !e.pending ? tab.lib.text(e.id) : undefined;
        if (text !== undefined) e.doc = e.base = text;
    };
    const save = async (tab) => {
        const e = tab.editor;
        if (!e?.pending || tab.gone) return;
        const { doc, base } = e;
        e.pending = false;
        e.base = doc;
        try {
            const saving = tab.lib.saveNote(e.id, doc, { from: base });
            if (!e.pending) tab.lib.typing.delete(e.id);
            const result = await saving;
            if (tab.gone) return;
            say(`  ${tab.name} saved ${e.id} ${JSON.stringify(Object.keys(result))}`);
            if (tab.editor === e && result.merged) takeText(tab);
        } catch (error) {
            if (tab.gone) return;
            say(`  ${tab.name} could not save ${e.id}: ${error.message}`);
            if (tab.editor === e) [e.pending, e.base] = [true, tab.lib.text(e.id) === doc ? doc : base];
        }
    };
    const openTab = async (dev) => {
        const at = { writing: 0 };
        const lib = new Library({ drive: connection(dev, at), store: dev.store, locks: dev.locks.tab() });
        const tab = { dev, lib, name: `${dev.name}/${lib.session.slice(0, 3)}`, editor: null, gone: false };
        const upload = lib.upload.bind(lib);
        lib.upload = async (...args) => {
            await sleep(rand() * 3);
            ++at.writing;
            return upload(...args).finally(() => --at.writing);
        };
        if (trace) {
            const tokens = (x) => (typeof x === 'string' ? x.match(TOKEN)?.join('') ?? x.slice(0, 60) : JSON.stringify(x?.id ?? x)?.slice(0, 90));
            for (const name of ['saveNote', 'upload', 'reconcile', 'put', 'settle', 'recreate', 'becomes', 'queueSave', 'dropQueued', 'flushSave', 'flushCreate', 'takeDrafts', 'keepCopy', 'setVersion']) {
                const run = lib[name].bind(lib);
                lib[name] = (...args) => {
                    say(`    ${tab.name} ${name}(${args.map(tokens).join(', ')})`);
                    return run(...args);
                };
            }
        }
        lib.flushLater = () => {}; // (the rounds decide when)
        if (enc) lib.keys.set(book.id, made.key);
        lib.addEventListener('flush', () => save(tab));
        lib.addEventListener('replaced', ({ detail }) => {
            if (tab.editor?.id === detail.from) tab.editor.id = detail.to;
        });
        dev.tabs.push(tab);
        say(`${tab.name} opens`);
        try {
            await lib.loadNotebooks();
            const nb = lib.notebooks.find((n) => n.name === 'Book');
            if (nb) await lib.openNotebook(nb);
        } catch (error) {
            say(`  ${tab.name}: ${error.message}`);
        }
        return tab;
    };
    const closeTab = async (tab) => {
        const { lib, editor: e } = tab;
        say(`${tab.name} is closed`);
        if (e?.pending) lib.keepDraft(e.id, e.doc, { from: e.base }); // the last thing a page does
        await lib.draftTurn;
        tab.gone = true;
        tab.dev.tabs = tab.dev.tabs.filter((t) => t !== tab);
        // Whatever it was doing ends here.
        lib.drive = lib.store = new Proxy({}, { get: () => never });
        lib.locks.close();
    };

    // ---- What can happen ----
    const type = async (tab) => {
        const { lib } = tab;
        const notes = [...lib.items.values()].filter((i) => !i.isFolder && lib.text(i.id) !== undefined);
        if (!notes.length) return;
        if (!tab.editor || rand() < 0.2 || !lib.items.has(tab.editor.id)) {
            save(tab);
            await sleep(0);
            tab.editor = { id: pick(notes).id, pending: false };
        }
        takeText(tab);
        const e = tab.editor;
        if (e.doc === undefined || !lib.items.has(e.id)) return; // (gone meanwhile: the app closes it)
        const token = `<${next++}>`;
        const lines = e.doc.split('\n');
        const at = Math.floor(rand() * lines.length);
        if (rand() < 0.15) for (const t of lines.splice(at, 1)[0].match(TOKEN) ?? []) removed.add(t);
        if (rand() < 0.3 || at >= lines.length) lines.splice(at, 0, `new ${token}`);
        else lines[at] += token;
        e.doc = lines.join('\n');
        e.pending = true;
        lib.typing.add(e.id);
        typed.set(token, `${tab.name} in ${e.id}`);
        say(`${tab.name} types ${token} in ${e.id}`);
        const how = rand();
        if (how < 0.4 || how >= 0.75) lib.keepDraft(e.id, e.doc, { from: e.base });
        if (how < 0.75) save(tab); // (not waited for)
    };
    const create = (tab) => {
        const token = `<${next++}>`;
        const title = `New ${token.slice(1, -1)}`;
        say(`${tab.name} creates ${title}`);
        tab.lib.createNote(null, title, `# ${title}\n${token}\nline\nline\nline\n`).then(() => typed.set(token, `${tab.name}, creating`), (error) => say(`  ${error.message}`));
    };
    const elsewhere = async (deletes) => {
        const note = pick([...drive.nodes.values()].filter((n) => !n.trashed && n.parents.includes(book.id) && n.name.endsWith('.md')));
        if (!note) return;
        const before = note.content;
        const text = await read(before);
        if (deletes) {
            for (const t of text.match(TOKEN) ?? []) removed.add(t);
            say(`Elsewhere, ${note.id} is deleted`);
            await drive.trash(note.id);
            return;
        }
        const token = `<${next++}>`;
        const lines = text.split('\n');
        lines[Math.floor(rand() * lines.length)] += token;
        const after = await seal(lines.join('\n'));
        if (note.content !== before || note.trashed) return;
        typed.set(token, `elsewhere, in ${note.id}`);
        say(`Elsewhere, ${token} is typed in ${note.id}`);
        drive.externalEdit(note.id, after);
    };
    const refresh = (tab) => tab.lib.refresh().catch((error) => say(`  ${tab.name}: ${error.message}`));
    const step = async () => {
        const dev = pick(devices);
        const tab = pick(dev.tabs) ?? (await openTab(dev));
        const x = rand();
        if (x < 0.5) {
            await type(tab);
        } else if (x < 0.6) {
            say(`${tab.name} refreshes`);
            const done = refresh(tab);
            if (rand() < 0.5) await done;
        } else if (x < 0.68) {
            dev.offline = !dev.offline;
            say(`${dev.name} is ${dev.offline ? 'offline' : 'online'}`);
            if (!dev.offline) dev.tabs.forEach(refresh);
        } else if (x < 0.72) {
            dev.lossy = dev.lossy ? 0 : 0.25;
            say(`${dev.name} has a ${dev.lossy ? 'bad' : 'good'} connection`);
        } else if (x < 0.8) {
            await closeTab(tab);
        } else if (x < 0.86) {
            if (dev.tabs.length < tabCount) await openTab(dev);
        } else if (x < 0.9) {
            create(tab);
        } else if (x < 0.93) {
            if (trash) await elsewhere(true);
        } else if (x < 0.97) {
            if (others) await elsewhere(false);
        } else {
            const nb = tab.lib.notebooks.find((n) => n.name === (tab.lib.notebook?.name === 'Book' ? 'Plain' : 'Book'));
            if (!nb) return;
            say(`${tab.name} opens ${nb.name}`);
            const e = tab.editor;
            await Promise.race([tab.lib.openNotebook(nb).catch((error) => say(`  ${tab.name}: ${error.message}`)), sleep(4)]);
            if (tab.editor === e) tab.editor = null;
        }
    };
    for (let i = 0; i < steps; ++i) {
        await step();
        if (rand() < 0.5) await sleep(rand() * 12);
        allTabs().forEach(takeText);
    }

    // ---- The end: all online, everything saved, everyone looks again ----
    say('The end');
    for (const dev of devices) {
        Object.assign(dev, { offline: false, lossy: 0 });
        if (!dev.tabs.length) await openTab(dev);
    }
    for (let i = 0; i < 4; ++i) {
        for (const tab of allTabs()) {
            tab.lib.created.clear(); // (a new note may be missing in a listing for a minute)
            await save(tab);
            await Promise.allSettled([...tab.lib.saveChains.values()]);
            await refresh(tab);
            takeText(tab);
        }
    }
    const problems = [];
    const notes = await Promise.all([...drive.nodes.values()].filter((n) => !n.trashed && n.name.endsWith('.md')).map(async ({ id, name, content }) => ({ id, name, text: await read(content) })));
    const everything = notes.map((n) => n.text).join('\n');
    for (const [token, who] of typed) if (!everything.includes(token) && !removed.has(token)) problems.push(`lost: ${token}, typed by ${who}`);
    for (const { name, store } of devices) {
        for (const { key } of await store.all('outbox')) problems.push(`${name} still has to upload ${key}`);
        for (const key of await store.keys('listings')) if (key.startsWith('draft:')) problems.push(`${name} still has ${key}`);
    }
    for (const { name, lib } of allTabs()) {
        for (const item of lib.items.values()) {
            const note = notes.find((n) => n.id === item.id);
            if (!note) problems.push(`${name} shows ${item.id}, which is not on Drive`);
            else if (note.text !== lib.text(item.id)) problems.push(`${name} shows another text of ${item.id}`);
        }
    }
    const copies = notes.filter((n) => n.name.includes('(conflict'));
    const own = notes.filter((n) => !copies.includes(n));
    for (const n of own) for (const t of new Set(n.text.match(TOKEN))) if (n.text.split(t).length > 2) problems.push(`${t} is more than once in ${n.id}`);
    if (!trash) for (const n of own) if (own.some((o) => o.name === n.name && o.id < n.id)) problems.push(`two notes are called ${n.name}`); // (one deleted elsewhere can come back from two devices)
    if (deviceCount === 1 && tabCount === 1 && !others && !trash) for (const n of copies) problems.push(`${n.name}, but no one else was there`);
    if (enc) {
        const readable = (value) => /<\d+>/.test(JSON.stringify(value));
        const inPlain = (id) => drive.nodes.get(id)?.parents.includes(plain.id);
        for (const n of drive.nodes.values()) if (n.parents.includes(book.id) && readable([n.content, n.revisions])) problems.push(`readable on Drive: ${n.id}`);
        for (const { name, store } of devices) {
            for (const place of ['content', 'outbox', 'history', 'listings']) {
                for (const { key, value } of await store.all(place)) if (readable(value) && value.notebookId !== plain.id && !inPlain(key)) problems.push(`readable on ${name}: ${place} ${key}`);
            }
        }
    }
    return { problems, log, edits: typed.size, copies: copies.length };
}

if (import.meta.url === `file://${process.argv[1]}`) {
    const [first = 1, last = 20, steps = 60] = process.argv.slice(2, 5).map(Number);
    const options = JSON.parse(process.argv[5] ?? '{}');
    const sum = { edits: 0, copies: 0, failed: 0 };
    for (let seed = first; seed <= last; ++seed) {
        const { problems, log, edits, copies } = await round(seed, steps, options);
        sum.edits += edits;
        sum.copies += copies;
        if (!problems.length) continue;
        ++sum.failed;
        console.log(`Seed ${seed}:\n  ${problems.slice(0, 8).join('\n  ')}`);
        if (process.env.LOG) (await import('node:fs')).writeFileSync(`${process.env.LOG}_${seed}.txt`, [...problems, ...log].join('\n') + '\n');
    }
    console.log(`${last - first + 1} rounds, ${sum.edits} edits, ${sum.copies} conflict copies, ${sum.failed} failed`);
    process.exitCode = sum.failed ? 1 : 0;
}
