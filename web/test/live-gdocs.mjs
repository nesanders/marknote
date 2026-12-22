// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Runs the Google Docs sync against the real API, with a throwaway Google
// account (docs/gdocs.md, "Testing against Google"). Not part of `npm test`.
//
//   NODE_USE_ENV_PROXY=1 node test/live-gdocs.mjs            the real API
//   node test/live-gdocs.mjs --fake                          the same steps on the fake
//   … --cases 0,1,c2   also replays those of src/autotests/data/gdocs.json (c2: of gdocs-callouts.json)
//   … --only <text>      only the steps with this in their name (a regular expression)
//   … --record <file>   also writes every request and response (no headers, no tokens)
//
// It reads MARKNOTE_TEST_GOOGLE_CLIENT_ID, …_CLIENT_SECRET and …_REFRESH_TOKEN,
// never prints them, refuses a sign-in with more access than drive.file, and
// deletes the Docs it made.

import { readFileSync, writeFileSync } from 'node:fs';
import { DriveApi } from '../src/drive.js';
import { FakeDrive } from '../src/fakedrive.js';
import { DocsApi } from '../src/gdocs/docsapi.js';
import { FakeDocs } from '../src/gdocs/fakedocs.js';
import { PictureFiles, TEMPORARY } from '../src/gdocs/picturefiles.js';
import { publish, syncNote, linkOf } from '../src/gdocs/sync.js';
import * as Review from '../src/review.js';
import { replay } from './gdocs-cases.js';
import { png } from './png.js';

const SCOPE = 'https://www.googleapis.com/auth/drive.file';
const fake = process.argv.includes('--fake');
const recordTo = process.argv.includes('--record') ? process.argv[process.argv.indexOf('--record') + 1] : null;

async function signIn() {
    const names = ['CLIENT_ID', 'CLIENT_SECRET', 'REFRESH_TOKEN'].map((n) => `MARKNOTE_TEST_GOOGLE_${n}`);
    const missing = names.filter((n) => !process.env[n]);
    if (missing.length) throw new Error(`Not set: ${missing.join(', ')} (docs/gdocs.md, "Testing against Google")`);
    const [client_id, client_secret, refresh_token] = names.map((n) => process.env[n].trim());
    const res = await fetch('https://oauth2.googleapis.com/token', {
        method: 'POST', body: new URLSearchParams({ grant_type: 'refresh_token', client_id, client_secret, refresh_token }),
    });
    const json = await res.json();
    if (!res.ok) throw new Error(`Sign-in failed: ${json.error} (${json.error_description ?? res.status})`);
    if (json.scope !== SCOPE) throw new Error('This sign-in has other access than drive.file. Make the token again with only that scope.');
    return json.access_token;
}

const token = fake ? null : await signIn();
const real = fake ? new FakeDocs() : new DocsApi(() => token);
const drive = fake ? new FakeDrive() : new DriveApi(() => token);
if (fake) drive.docs = real;
const log = [];
const timed = (name) => async (...args) => {
    const t = performance.now();
    const entry = { call: name, args: structuredClone(args) };
    log.push(entry);
    try {
        // Google allows 60 writes a minute: wait for more (the app itself retries sooner, then gives up).
        for (let tries = 0; ; ++tries) {
            try {
                const t0 = performance.now();
                entry.response = structuredClone(await real[name](...args));
                entry.ms = Math.round(performance.now() - t0);
                return entry.response;
            } catch (e) {
                if (e.status !== 429 || tries >= 8) throw e;
                await new Promise((r) => setTimeout(r, 12000));
            }
        }
    } catch (e) {
        entry.error = { status: e.status, message: e.message };
        throw e;
    } finally {
        entry.ms ??= Math.round(performance.now() - t);
    }
};
const api = { create: timed('create'), get: timed('get'), batchUpdate: timed('batchUpdate') };
const cases = process.argv.includes('--cases') ? process.argv[process.argv.indexOf('--cases') + 1].split(',') : [];

const bodyOf = (text) => Review.split(text).body;
const made = [];
let failed = 0;

/** The Doc's paragraphs as a reader sees them, suggestions included. */
async function paragraphs(docId) {
    const { content } = (await api.get(docId)).tabs[0].documentTab.body;
    return content.filter((c) => c.paragraph)
        .map((c) => c.paragraph.elements.map((e) => e.textRun?.content ?? '').join('').replace(/\n$/, ''));
}
async function endOf(docId) {
    const { content } = (await api.get(docId)).tabs[0].documentTab.body;
    return content[content.length - 1].endIndex - 1;
}
async function start(note, pictures = undefined) {
    const r = await publish(note, 'Marknote live test (safe to delete)', api, { pictures });
    made.push(linkOf(r.text).docId);
    return { text: r.text, docId: linkOf(r.text).docId };
}
const steps = [];
const only = process.argv.includes('--only') ? new RegExp(process.argv[process.argv.indexOf('--only') + 1]) : /./;
const step = (name, run) => only.test(name) && steps.push([name, run]);
async function runStep([name, run]) {
    const t = performance.now();
    try {
        await run();
        console.log(`ok      ${name}`);
    } catch (e) {
        ++failed;
        console.log(`FAILED  ${name}\n        ${e.message.replaceAll('\n', '\n        ')}`);
    }
    console.log(`        ${Math.round(performance.now() - t)} ms`);
}
function same(got, want, what) {
    const [g, w] = [got, want].map((x) => JSON.stringify(x));
    if (g !== w) throw new Error(`${what}\ngot:  ${g}\nwant: ${w}`);
}

const NOTE = '# Plan\n\nFirst paragraph.\n\n- one\n- two\n\nLast paragraph.\n';

try {
    step('publishing, then syncing again, changes nothing', async () => {
        const { text } = await start(NOTE);
        same(bodyOf(text), NOTE, 'the note after publishing');
        const r = await syncNote(text, api);
        same([r.status, r.noteChanged, r.docChanged], ['synced', false, false], '[status, note changed, Doc changed]');
    });
    step('typing in the note reaches the Doc once', async () => {
        let { text, docId } = await start(NOTE);
        for (const typed of ['Hello', 'Hello world', 'Hello world again']) {
            const { body, data } = Review.split(text);
            text = (await syncNote(Review.join(body.replace(/First paragraph\..*/, `First paragraph. ${typed}`), data), api)).text;
        }
        same((await paragraphs(docId))[1], 'First paragraph. Hello world again', 'the paragraph in the Doc');
    });
    step('new paragraphs typed in the Doc stay separate in the note', async () => {
        const { text, docId } = await start(NOTE);
        await api.batchUpdate(docId, [{ insertText: { location: { index: await endOf(docId) }, text: '\nFrom the Doc.\nAnd another.' } }]);
        const r = await syncNote(text, api);
        same(bodyOf(r.text), `${NOTE}\nFrom the Doc.\n\nAnd another.\n`, 'the note');
    });
    step('callouts and toggles: their text, lists and headings, edited on both sides', async () => {
        const { text, docId } = await start('# Plan\n\n> [!NOTE]\n> Boxed **text**.\n>\n> - one\n\n> [!toggle]- ## Head\n> Folded.\n\nEnd.\n');
        same(await paragraphs(docId), ['Plan', 'Boxed text.', 'one', 'Head', 'Folded.', 'End.'], 'the Doc');
        const at = async (t) => (await api.get(docId)).tabs[0].documentTab.body.content.find((c) => c.paragraph?.elements?.some((e) => e.textRun?.content.includes(t)));
        const styles = await Promise.all(['Boxed', 'Head', 'Folded', 'End'].map(async (t) => { const { paragraphStyle: s } = (await at(t)).paragraph; return [s.namedStyleType, s.indentStart?.magnitude ?? 0]; }));
        same(styles, [['NORMAL_TEXT', 36], ['HEADING_2', 0], ['NORMAL_TEXT', 36], ['NORMAL_TEXT', 0]], 'the styles');
        same(Boolean((await at('one')).paragraph.bullet), true, 'the list');
        await api.batchUpdate(docId, [{ insertText: { location: { index: (await at('Head')).endIndex - 1 }, text: '\nTyped in the Doc' } }]);
        const { body, data } = Review.split(text);
        let r = await syncNote(Review.join(body.replace('- one', '- one\n> - two'), data), api);
        r = await syncNote(r.text, api);
        same(bodyOf(r.text), '# Plan\n\n> [!NOTE]\n> Boxed **text**.\n>\n> - one\n> - two\n\n> [!toggle]- ## Head\n>\n> Typed in the Doc\n>\n> Folded.\n\nEnd.\n', 'the note');
        same(await paragraphs(docId), ['Plan', 'Boxed text.', 'one', 'two', 'Head', 'Typed in the Doc', 'Folded.', 'End.'], 'the Doc afterwards');
    });
    step('a paragraph suggested in the Doc stays separate in the note', async () => {
        const { text, docId } = await start(NOTE);
        await api.batchUpdate(docId, [{ insertText: { location: { index: await endOf(docId) }, text: '\nSuggested one.\nSuggested two.' } }], { writeMode: 'SUGGEST' });
        const r = await syncNote(text, api);
        const line = (t) => bodyOf(r.text).split('\n').findIndex((l) => l.includes(t));
        const at = [line('Last paragraph.'), line('Suggested one.'), line('Suggested two.')];
        if (at.includes(-1) || new Set(at).size !== 3) throw new Error(`they share a line in the note:\n${bodyOf(r.text).trimEnd().split('\n').pop()}`);
    });
    const insertAfter = async (docId, where, text, suggest) => {
        const { content } = (await api.get(docId)).tabs[0].documentTab.body;
        for (const e of content.flatMap((c) => c.paragraph?.elements ?? [])) {
            const at = e.textRun?.content.indexOf(where) ?? -1;
            if (at >= 0) return api.batchUpdate(docId, [{ insertText: { location: { index: e.startIndex + at + where.length }, text } }], suggest ? { writeMode: 'SUGGEST' } : {});
        }
        throw new Error(`"${where}" is not in the Doc`);
    };
    const settle = async (text) => {
        let r;
        for (let i = 0; i < 3; ++i) text = (r = await syncNote(text, api)).text;
        same([r.status, r.noteChanged, r.docChanged], ['synced', false, false], 'the third sync: [status, note changed, Doc changed]');
        return text;
    };
    const visible = (t) => t.replace(/\{#[\w-]+\}/g, '').split('\n').filter((l) => l.trim());
    const docLines = async (docId) => (await paragraphs(docId)).filter((l) => l.trim());
    for (const side of ['note', 'Doc']) {
        for (const type of ['accept', 'reject']) {
            step(`suggested paragraphs, ${type}ed in the ${side}`, async () => {
                const { text, docId } = await start('One.\n\nTwo.\n');
                await insertAfter(docId, 'One.', ' more\n\nNew one.\nNew two.', true);
                let t = await settle(text);
                same(visible(bodyOf(t)), ['One.{++ more++}', '{++New one.++}', '{++New two.++}', 'Two.'], 'the note');
                const [id, entry] = Object.entries(Review.readData(t).data.suggestions)[0];
                if (side === 'note') t = Review.apply(t, { type, id });
                else for (const g of entry.google) await api.batchUpdate(docId, [{ [`${type}Suggestion`]: { suggestionId: g } }]);
                t = await settle(t);
                const want = type === 'accept' ? ['One. more', 'New one.', 'New two.', 'Two.'] : ['One.', 'Two.'];
                same([visible(bodyOf(t)), await docLines(docId)], [want, want], '[note, Doc]');
            });
        }
    }
    step('suggesting in Marknote, then suggesting and editing in the Doc', async () => {
        const { text, docId } = await start('Start.\n');
        const { body, data } = Review.split(text);
        let t = await settle(Review.join(`${body}\n{++suggest mode on marknote++}{#s1}\n`, { ...data, suggestions: { s1: { author: 'Me', time: Review.now() } } }));
        same(await paragraphs(docId), ['Start.', 'suggest mode on marknote'], 'the Doc');
        await insertAfter(docId, 'marknote', '\n\nNow suggesting in google doc', true);
        t = await settle(t);
        await insertAfter(docId, 'in google doc', '\n\nNow editing in google doc');
        t = await settle(t);
        same(visible(bodyOf(t)).map((l) => l.replace(/^\{\+\+|\+\+\}$/g, '')), ['Start.', 'suggest mode on marknote', 'Now suggesting in google doc', 'Now editing in google doc'], 'the note');
    });
    step('two lines suggested in Marknote one after the other', async () => {
        const { text, docId } = await start('Start.\n');
        let t = text;
        for (const n of [1, 2]) {
            const { body, data } = Review.split(t);
            t = await settle(Review.join(`${body}\n{++Line ${n}++}{#s${n}}\n`, { ...data, suggestions: { ...data.suggestions, [`s${n}`]: { author: 'Me', time: Review.now() } } }));
        }
        same([visible(bodyOf(t)), await paragraphs(docId)], [['Start.', '{++Line 1++}', '{++Line 2++}'], ['Start.', 'Line 1', 'Line 2']], '[note, Doc]');
        t = await settle(Review.apply(t, { type: 'reject', id: 's1' }) ?? t);
        same([visible(bodyOf(t)), await paragraphs(docId)], [['Start.'], ['Start.']], 'after rejecting them, one suggestion to Google: [note, Doc]');
    });
    step('blank lines typed in the Doc stay there', async () => {
        const { text, docId } = await start('One.\n\nTwo.\n');
        await insertAfter(docId, 'One.', '\n\n');
        const before = await paragraphs(docId);
        const t = await settle(text);
        same([bodyOf(t), await paragraphs(docId)], ['One.\n\nTwo.\n', before], '[note, Doc]');
    });
    // Pictures: each file has its own shape, by which it is known in the Doc.
    const SHAPES = { 'wide.png': [1600, 400], 'tall.png': [100, 200], 'square.png': [64, 64], 'other.png': [90, 60] };
    const files = new PictureFiles(drive, api);
    /** The note's files; those made of pictures from the Doc are called after their size: "from-90x60.png". */
    const album = (sums = {}) => {
        const saved = new Map();
        const find = (src) => (saved.has(src) ? { md5: src, blob: async () => saved.get(src) } : SHAPES[src] ? { md5: sums[src] ?? src, blob: async () => png(...SHAPES[src]) } : null);
        const save = async (name, ext, blob) => {
            const bytes = Buffer.from(await blob.arrayBuffer());
            const src = ext === 'png' ? `from-${bytes.readUInt32BE(16)}x${bytes.readUInt32BE(20)}.png` : `${name}.${ext}`;
            saved.set(src, bytes);
            return { src, md5: src };
        };
        return files.for(find, async (b) => `data:image/png;base64,${b.toString('base64')}`, save, async () => null);
    };
    /** Someone puts one of the SHAPES into the Doc. */
    const other = async (docId, index, name = 'other.png', mode = undefined) => {
        const others = album();
        const { uri } = (await others.upload([name])).get(name);
        const r = await api.batchUpdate(docId, [{ insertInlineImage: { location: { index }, uri } }], mode);
        await others.done();
        return r;
    };
    const indexIn = async (docId, find) => {
        for (const c of (await api.get(docId)).tabs[0].documentTab.body.content) {
            for (const e of c.paragraph?.elements ?? []) if (e.textRun?.content.includes(find)) return e.startIndex + e.textRun.content.indexOf(find);
        }
        throw new Error(`"${find}" is not in the Doc`);
    };
    const inDoc = async (docId) => {
        const tab = (await api.get(docId)).tabs[0].documentTab;
        const name = (id) => {
            const { width, height } = tab.inlineObjects[id].inlineObjectProperties.embeddedObject.size;
            return Object.entries(SHAPES).find(([, [w, h]]) => Math.abs((width.magnitude / height.magnitude) / (w / h) - 1) < 0.03)?.[0] ?? '?';
        };
        return tab.body.content.filter((c) => c.paragraph).map((c) => c.paragraph.elements.map((e) => (e.inlineObjectElement ? `<${name(e.inlineObjectElement.inlineObjectId)}>` : e.textRun?.content ?? '')).join('')).join('');
    };
    const settled = async (text, pictures, what = '') => {
        let r;
        for (let i = 0; i < 3; ++i) text = (r = await syncNote(text, api, { pictures })).text;
        same([r.status, r.noteChanged, r.docChanged], ['synced', false, false], `the third sync${what}: [status, note changed, Doc changed]`);
        return text;
    };
    const onFake = (text) => (fake ? text.replace(/<[a-z?]+(\.png)?>/g, '<>') : text); // (the fake does not measure pictures)
    const shows = async (docId, want, what) => same(onFake(await inDoc(docId)), onFake(want), what);
    step('pictures: publishing, adding, moving and deleting them in the note', async () => {
        const pictures = album();
        const note = '# Trip\n\nThe beach:\n\n![](wide.png)\n\n- one ![x](square.png) two\n\nLast words.\n';
        let { text, docId } = await start(note, pictures);
        await shows(docId, 'Trip\nThe beach:\n<wide.png>\none <square.png> two\nLast words.\n', 'the Doc');
        text = await settled(text, pictures);
        same(bodyOf(text), note, 'the note');
        text = await settled(text.replace('![](wide.png)\n\n', '').replace('Last words.', 'Last ![](tall.png) words.\n\n![](wide.png)'), pictures, ' after editing');
        await shows(docId, 'Trip\nThe beach:\none <square.png> two\nLast <tall.png> words.\n<wide.png>\n', 'the Doc after editing');
        text = await settled(text.replace(' ![x](square.png)', ''), pictures, ' after deleting');
        await shows(docId, 'Trip\nThe beach:\none two\nLast <tall.png> words.\n<wide.png>\n', 'the Doc after deleting');
        text = await settled(text, album({ 'wide.png': 'changed' }), ' after changing the file');
        await shows(docId, 'Trip\nThe beach:\none two\nLast <tall.png> words.\n<wide.png>\n', 'the Doc after changing the file');
    });
    step('pictures: deleted in the Doc, cut and pasted there, and added by others', async () => {
        const pictures = album();
        let { text, docId } = await start('One.\n\n![](wide.png)\n\n![](tall.png)\n\nLast words.\n', pictures);
        text = await settled(text, pictures);
        const objects = async () => (await api.get(docId)).tabs[0].documentTab;
        const first = async () => (await objects()).body.content.flatMap((c) => c.paragraph?.elements ?? []).find((e) => e.inlineObjectElement);
        let e = await first();
        const address = (await objects()).inlineObjects[e.inlineObjectElement.inlineObjectId].inlineObjectProperties.embeddedObject.imageProperties.contentUri;
        await api.batchUpdate(docId, [{ deleteContentRange: { range: { startIndex: e.startIndex, endIndex: e.startIndex + 2 } } }]);
        text = await settled(text, pictures, ' after cutting');
        same(bodyOf(text), 'One.\n\n![](tall.png)\n\nLast words.\n', 'the note after cutting');
        await api.batchUpdate(docId, [{ insertInlineImage: { location: { index: await endOf(docId) }, uri: address } }]);
        text = await settled(text, pictures, ' after pasting');
        same(bodyOf(text), 'One.\n\n![](tall.png)\n\nLast words.![](wide.png)\n', 'the note after pasting');
        // Someone else's.
        await other(docId, 2);
        text = await settled(text.replace('Last words', 'Very last words'), pictures, ' with a picture of someone else');
        await shows(docId, 'O<other.png>ne.\n<tall.png>\nVery last words.<wide.png>\n', 'the Doc');
        same(bodyOf(text), 'O![](from-90x60.png)ne.\n\n![](tall.png)\n\nVery last words.![](wide.png)\n', 'the note');
    });
    if (!fake) step('pictures: added in the Doc, several of one size, next to a table', async () => {
        const pictures = album();
        let { text, docId } = await start('One.\n\nTwo.\n\nThree.\n', pictures);
        await api.batchUpdate(docId, [{ insertTable: { rows: 1, columns: 1, location: { index: await indexIn(docId, 'Three') } } }]);
        const cell = (await api.get(docId)).tabs[0].documentTab.body.content.find((c) => c.table).table.tableRows[0].tableCells[0].content[0].startIndex;
        await other(docId, cell, 'square.png');
        await other(docId, await indexIn(docId, 'wo.'), 'square.png');
        await other(docId, await indexIn(docId, 'ne.'), 'tall.png');
        await other(docId, await indexIn(docId, 'hree.'), 'wide.png');
        text = await settled(text, pictures);
        same(bodyOf(text), 'O![](from-100x200.png)ne.\n\nT![](from-64x64.png)wo.\n\nT![](from-1600x400.png)hree.\n', 'the note');
        // The note's from now on.
        text = await settled(text.replace('![](from-100x200.png)', ''), pictures, ' after deleting one');
        await shows(docId, 'One.\nT<square.png>wo.\n\nT<wide.png>hree.\n', 'the Doc after deleting one'); // (a blank line above a table)
    });
    step('pictures: suggested in the Doc, and accepted there later', async () => {
        const pictures = album();
        let { text, docId } = await start('One.\n\nTwo.\n', pictures);
        const r = await other(docId, await indexIn(docId, 'wo.'), 'other.png', { writeMode: 'SUGGEST' });
        text = await settled(text, pictures);
        same(bodyOf(text), 'One.\n\nTwo.\n', 'the note before');
        await api.batchUpdate(docId, [{ acceptSuggestion: { suggestionId: r.suggestionResponses[0].createdSuggestionIds[0] } }]);
        text = await settled(text, pictures, ' after accepting');
        same(bodyOf(text), 'One.\n\nT![](from-90x60.png)wo.\n', 'the note');
    });
    step('pictures: in rows of a table', async () => {
        const pictures = album();
        const note = 'One.\n\n| What | Look |\n| --- | --- |\n| Sea | ![the sea](wide.png) |\n| Tree |  |\n\nTwo.\n';
        let { text, docId } = await start(note, pictures);
        text = await settled(text, pictures);
        same(bodyOf(text), note, 'the note');
        await shows(docId, 'One.\n| What | Look |\n| --- | --- |\n| Sea | <wide.png> |\n| Tree |  |\nTwo.\n', 'the Doc');
        const [o] = Object.values((await api.get(docId)).tabs[0].documentTab.inlineObjects);
        same(Math.round(o.inlineObjectProperties.embeddedObject.size.width.magnitude), 150, 'its width in points');
        await other(docId, (await indexIn(docId, '| Tree |')) + 9, 'tall.png');
        text = await settled(text, pictures, ' after adding one in the Doc');
        same(bodyOf(text), note.replace('| Tree |  |', '| Tree | ![](from-100x200.png) |'), 'the note after adding one in the Doc');
    });
    for (const type of ['accept', 'reject']) {
        step(`pictures: suggested in Marknote, ${type}ed in the Doc`, async () => {
            const pictures = album();
            const { text, docId } = await start('One.\n\nTwo.\n', pictures);
            const { body, data } = Review.split(text);
            let t = await settled(Review.join(body.replace('Two.', '{++See ![](square.png) here.++}{#s1}\n\nTwo.'), { ...data, suggestions: { s1: { author: 'Me', time: Review.now() } } }), pictures);
            await shows(docId, 'One.\nSee <square.png> here.\nTwo.\n', 'the Doc');
            for (const g of Object.values(Review.readData(t).data.suggestions)[0].google) await api.batchUpdate(docId, [{ [`${type}Suggestion`]: { suggestionId: g } }]);
            t = await settled(t, pictures, ` after ${type}ing`);
            const [note, doc] = type === 'accept' ? ['One.\n\nSee ![](square.png) here.\n\nTwo.\n', 'One.\nSee <square.png> here.\nTwo.\n'] : ['One.\n\nTwo.\n', 'One.\nTwo.\n'];
            same(bodyOf(t), note, 'the note');
            await shows(docId, doc, 'the Doc afterwards');
        });
    }
    const recorded = Object.fromEntries(['gdocs.json', 'gdocs-callouts.json'].flatMap((file, i) => JSON.parse(readFileSync(new URL(`../../src/autotests/data/${file}`, import.meta.url))).map((c, n) => [`${i ? 'c' : ''}${n}`, c])));
    for (const n of cases) {
        // Google makes one suggestion of two touching ones by the same person: compare without the markers' edges.
        const plain = ([note, doc]) => [note.replace(/\+\+\}\{#\d+\}\{\+\+/g, '').replace(/\{#\d+\}/g, ''), doc];
        step(`recorded case ${n}`, () => replay(recorded[n], ({ sync }, note, doc) => same(plain([note, doc]), plain(sync), '[note, Doc]'), {
            create: async (title) => {
                const d = await api.create(title);
                made.push(d.documentId);
                return d;
            },
            get: api.get,
            batchUpdate: api.batchUpdate,
            as: (_, run) => run(),
            text: async (id) => `${(await paragraphs(id)).join('\n')}\n`,
        }));
    }
    await Promise.all(steps.map(runStep));
} finally {
    const left = fake ? [] : await drive.oldFiles(TEMPORARY, 0); // (this account is only for this test)
    if (left.length) {
        ++failed;
        console.log(`FAILED  ${left.length} temporary Docs with pictures were left behind`);
        for (const id of left) await drive.deleteForever(id).catch(() => {});
    }
    if (recordTo) writeFileSync(recordTo, JSON.stringify(log, null, 1));
    for (const id of fake ? [] : made) {
        const res = await fetch(`https://www.googleapis.com/drive/v3/files/${encodeURIComponent(id)}`, { method: 'DELETE', headers: { Authorization: `Bearer ${token}` } });
        if (!res.ok) console.log(`Could not delete a test Doc (${res.status}): enable the Google Drive API, or delete it by hand.`);
    }
}
const ms = log.map((l) => l.ms).sort((a, b) => a - b);
console.log(`\n${failed ? `${failed} failed` : 'All passed'}. ${log.length} calls, median ${ms[ms.length >> 1]} ms, slowest ${ms.at(-1)} ms.`);
process.exitCode = failed ? 1 : 0;
