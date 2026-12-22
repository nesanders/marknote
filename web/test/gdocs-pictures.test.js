// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// A linked note's pictures in its Google Doc (docs/gdocs.md, "Pictures").

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { FakeDocs } from '../src/gdocs/fakedocs.js';
import { FakeDrive } from '../src/fakedrive.js';
import { publish, syncNote, linkOf } from '../src/gdocs/sync.js';
import { PictureFiles, addressesIn } from '../src/gdocs/picturefiles.js';
import { readFileSync } from 'node:fs';
import { fakePictures, described, pictureCase, replay } from './gdocs-cases.js';
import * as Review from '../src/review.js';

let time = Date.UTC(2026, 10, 30, 12);
const now = () => new Date((time += 1000)).toISOString();
const bodyOf = (text) => Review.split(text).body;
const NOTE = '# Trip\n\nThe beach:\n\n![](beach.png)\n\nLast words.\n';

async function setup(note = NOTE) {
    const api = new FakeDocs();
    const pictures = fakePictures(api);
    const r = await publish(note, 'Trip', api, { now, pictures });
    const { docId } = linkOf(r.text);
    const sync = (text, opts = {}) => syncNote(text, api, { now, pictures, ...opts });
    return { api, docId, pictures, sync, text: r.text, r, doc: () => described(api, docId) };
}
/** Nothing more to do: another sync changes nothing. */
async function settled({ sync, api }, text) {
    const from = api.calls.length;
    const r = await sync(text);
    assert.equal(r.status, 'synced');
    assert.ok(!r.docChanged && !r.noteChanged, 'settled');
    assert.ok(!api.calls.slice(from).some((c) => c.batchUpdate), 'and nothing was sent');
    return r.text;
}
const by = (api, docId, who, requests, writeControl) => api.as(who, () => api.batchUpdate(docId, requests, writeControl));

test('publishing a note puts its pictures in the Doc', async () => {
    const t = await setup();
    assert.equal(t.r.status, 'synced');
    assert.equal(t.doc(), 'Trip\nThe beach:\n<beach.png>\nLast words.\n');
    assert.equal(bodyOf(t.text), NOTE, 'the note is as it was');
    const { images } = linkOf(t.text);
    assert.deepEqual(Object.values(images).map((e) => e.src), ['beach.png']);
    await settled(t, t.text);
    assert.deepEqual(t.pictures.uploads, ['beach.png'], 'sent once');
});

test('pictures between words, in lists, in links and in headings; the same one twice', async () => {
    const note = '# A ![](a.png) title\n\n- one ![x](b.png) two\n- ![](a.png)\n\n[![logo](c.png)](https://example.com) and ![d](<my pic.png> "Title") end\n';
    const t = await setup(note);
    assert.equal(t.doc(), 'A <a.png> title\none <b.png> two\n<a.png>\n<c.png> and <my pic.png> end\n');
    assert.equal(bodyOf(await settled(t, t.text)), note);
});

test('a picture added to, moved in and deleted from the note', async () => {
    const t = await setup();
    let text = t.text.replace('Last words.', 'Last words.\n\n![](sunset.png)');
    text = (await t.sync(text)).text;
    assert.equal(t.doc(), 'Trip\nThe beach:\n<beach.png>\nLast words.\n<sunset.png>\n');
    text = await settled(t, text);
    text = text.replace('\n\n![](beach.png)', '').replace('Last words.', '![](beach.png)\n\nLast words.').replace('The beach:', 'The sea:');
    text = (await t.sync(text)).text;
    assert.equal(t.doc(), 'Trip\nThe sea:\n<beach.png>\nLast words.\n<sunset.png>\n');
    text = await settled(t, text);
    text = (await t.sync(text.replace('![](beach.png)\n\n', ''))).text;
    assert.equal(t.doc(), 'Trip\nThe sea:\nLast words.\n<sunset.png>\n');
    text = await settled(t, text);
    assert.deepEqual(Object.values(linkOf(text).images).map((e) => e.src), ['sunset.png'], 'forgotten');
});

test('a picture deleted in the Doc goes from the note', async () => {
    const t = await setup();
    const at = t.api.indexOf(t.docId, '\ufffc');
    await by(t.api, t.docId, 'Ben', [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 2 } } }]);
    const r = await t.sync(t.text);
    assert.equal(bodyOf(r.text), '# Trip\n\nThe beach:\n\nLast words.\n');
    assert.equal(t.doc(), 'Trip\nThe beach:\nLast words.\n');
    const text = await settled(t, r.text);
    // Undone in the note: it is there again.
    const back = await t.sync(text.replace('The beach:', 'The beach:\n\n![](beach.png)'));
    assert.equal(t.doc(), 'Trip\nThe beach:\n<beach.png>\nLast words.\n');
    await settled(t, back.text);
});

test('what others put in the Doc and a note cannot hold stays there', async () => {
    const t = await setup();
    t.api.addImage('https://pics.example/ben', 'ben.png', 200, 200);
    const add = (index) => ({ insertInlineImage: { location: { index }, uri: 'https://pics.example/ben' } });
    // In a line, and in a paragraph of its own.
    await by(t.api, t.docId, 'Ben', [add(t.api.indexOf(t.docId, 'words')), { insertText: { location: { index: t.api.indexOf(t.docId, 'Last') }, text: '\n' } }]);
    await by(t.api, t.docId, 'Ben', [add(t.api.indexOf(t.docId, '\nLast'))]);
    const doc = 'Trip\nThe beach:\n<beach.png>\n<ben.png>\nLast <ben.png>words.\n';
    assert.equal(t.doc(), doc);
    let r = await t.sync(t.text);
    assert.equal(t.doc(), doc);
    assert.equal(bodyOf(r.text), NOTE);
    let text = await settled(t, r.text);
    // Also when the text around it changes, on either side.
    await by(t.api, t.docId, 'Ben', [{ insertText: { location: { index: t.api.indexOf(t.docId, 'words') }, text: 'few ' } }]);
    r = await t.sync(text.replace('Last words', 'My last words').replace('The beach', 'The sunny beach'));
    assert.equal(t.doc(), 'Trip\nThe sunny beach:\n<beach.png>\n<ben.png>\nMy last <ben.png>few words.\n');
    text = await settled(t, r.text);
    assert.match(bodyOf(text), /My last few words/);
});

test('a picture moved in the Doc moves in the note, also when pasted later', async () => {
    const t = await setup(NOTE.replace('Last', '![The *sea*](sea.png)\n\nLast'));
    const [beach] = t.api.pictures(t.docId);
    t.api.movePicture(t.docId, beach, 'words.');
    let r = await t.sync(t.text);
    assert.equal(bodyOf(r.text), '# Trip\n\nThe beach:\n\n![The *sea*](sea.png)\n\nLast ![](beach.png)words.\n');
    let text = await settled(t, r.text);
    assert.deepEqual(t.pictures.uploads, ['beach.png', 'sea.png'], 'not sent again');
    // Cut, a sync, then pasted.
    const at = t.api.indexOf(t.docId, '\ufffc');
    const id = t.api.pictures(t.docId)[0];
    const { uri } = t.api.docs.get(t.docId).objects[id];
    await by(t.api, t.docId, 'Ben', [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 1 } } }]);
    r = await t.sync(text);
    assert.doesNotMatch(bodyOf(r.text), /sea\.png/);
    text = await settled(t, r.text);
    await by(t.api, t.docId, 'Ben', [{ insertInlineImage: { location: { index: t.api.indexOf(t.docId, 'Trip') + 4 }, uri } }]);
    r = await t.sync(text);
    assert.equal(r.docChanged, false);
    assert.match(bodyOf(r.text), /^# Trip!\[The \*sea\*\]\(sea\.png\)\n/);
    await settled(t, r.text);
});

test('a picture with the text wrapped around it stays in the note', async () => {
    const t = await setup();
    t.api.wrapText(t.docId, t.api.pictures(t.docId)[0]);
    let r = await t.sync(t.text);
    assert.equal(bodyOf(r.text), NOTE);
    assert.equal(t.api.pictures(t.docId).length, 0, 'and is not put in a second time');
    let text = await settled(t, r.text);
    r = await t.sync(text.replace('Last', 'Very last'));
    assert.equal(t.doc(), 'Trip\nThe beach:\n\nVery last words.\n');
    text = await settled(t, r.text);
    assert.match(bodyOf(text), /!\[\]\(beach\.png\)/);
});

test('a picture changed or renamed', async () => {
    const t = await setup();
    const [first] = t.api.pictures(t.docId);
    t.pictures.files.set('beach.png', 'version 2');
    let r = await t.sync(t.text);
    assert.equal(t.doc(), 'Trip\nThe beach:\n<beach.png>\nLast words.\n');
    assert.notEqual(t.api.pictures(t.docId)[0], first, 'the new one');
    assert.equal(bodyOf(r.text), NOTE);
    let text = await settled(t, r.text);
    // Another device that has the old file still does not put it back.
    t.pictures.files.set('beach.png', 'beach.png');
    text = await settled(t, text);
    // Renamed: nothing to send.
    t.pictures.files.set('beach.png', undefined);
    t.pictures.files.set('coast.png', 'version 2');
    const n = t.pictures.uploads.length;
    r = await t.sync(text.replace('beach.png', 'coast.png'));
    assert.equal(t.pictures.uploads.length, n);
    assert.equal(r.docChanged, false);
    await settled(t, r.text);
});

test('pictures that cannot be sent go as their descriptions, once', async () => {
    const note = 'One ![a lamp](lamp.svg) two ![a hat](missing.png) three ![](beach.png).\n';
    const api = new FakeDocs();
    const pictures = fakePictures(api, { bad: ['lamp.svg'], missing: ['missing.png'] });
    const r = await publish(note, 'T', api, { now, pictures });
    const { docId } = linkOf(r.text);
    assert.equal(described(api, docId), 'One a lamp two a hat three <beach.png>.\n');
    assert.equal(bodyOf(r.text), note);
    const n = pictures.uploads.length;
    const t = { api, sync: (text) => syncNote(text, api, { now, pictures }) };
    let text = await settled(t, r.text);
    assert.equal(pictures.uploads.length, n, 'not tried again');
    // The file arrives: the picture takes the place of its description.
    pictures.missing.delete('missing.png');
    text = (await t.sync(text)).text;
    assert.equal(described(api, docId), 'One a lamp two <missing.png> three <beach.png>.\n');
    await settled(t, text);
});

test('refused by the Docs API: the text goes anyway', async () => {
    const api = new FakeDocs();
    const pictures = fakePictures(api, { stale: ['beach.png'] });
    const r = await publish(NOTE.replace('![]', '![the beach]'), 'T', api, { now, pictures });
    const { docId } = linkOf(r.text);
    assert.equal(r.status, 'synced');
    assert.equal(described(api, docId), 'Trip\nThe beach:\nthe beach\nLast words.\n');
    await settled({ api, sync: (text) => syncNote(text, api, { now, pictures }) }, r.text);
});

test('on a device without the files, what is in the Doc stays', async () => {
    const t = await setup();
    let r = await t.sync(t.text.replace('Last', 'Very last'), { pictures: undefined });
    assert.equal(t.doc(), 'Trip\nThe beach:\n<beach.png>\nVery last words.\n');
    r = await t.sync(r.text, { pictures: undefined });
    assert.equal(r.docChanged, false);
    assert.equal(bodyOf(r.text), NOTE.replace('Last', 'Very last'));
});

test('a note linked before pictures were sent: they replace their descriptions', async () => {
    const api = new FakeDocs();
    const old = await publish('A ![pier](pier.png) here.\n\n![](x.png)\n', 'T', api, { now });
    const { docId } = linkOf(old.text);
    assert.equal(described(api, docId), 'A pier here.\n\n');
    const pictures = fakePictures(api);
    const r = await syncNote(old.text, api, { now, pictures });
    assert.equal(described(api, docId), 'A <pier.png> here.\n<x.png>\n');
    await settled({ api, sync: (text) => syncNote(text, api, { now, pictures }) }, r.text);
});

test('suggested pictures: made in the note, accepted or rejected on either side', async () => {
    for (const [where, type] of [['doc', 'accept'], ['doc', 'reject'], ['note', 'accept'], ['note', 'reject']]) {
        const t = await setup();
        const { body, data } = Review.split(t.text);
        let text = Review.join(body.replace('Last', '{++See ![](map.png) here. ++}{#s1}Last'), { ...data, suggestions: { s1: { author: 'Me', time: now() } } });
        text = (await t.sync(text)).text;
        assert.equal(t.doc(), 'Trip\nThe beach:\n<beach.png>\nSee <map.png> here. Last words.\n');
        text = await settled(t, text);
        assert.match(text, /\{\+\+See !\[\]\(map\.png\) here\. \+\+\}/);
        if (where === 'note') text = Review.apply(text, { type, id: 's1' });
        else await by(t.api, t.docId, 'Ben', [{ [`${type}Suggestion`]: { suggestionId: linkOf(text) && Review.readData(text).data.suggestions.s1.google[0] } }]);
        text = (await t.sync(text)).text;
        const doc = type === 'accept' ? 'Trip\nThe beach:\n<beach.png>\nSee <map.png> here. Last words.\n' : 'Trip\nThe beach:\n<beach.png>\nLast words.\n';
        assert.equal(t.doc(), doc, `${type} in the ${where}`);
        assert.equal(bodyOf(text), type === 'accept' ? NOTE.replace('Last', 'See ![](map.png) here. Last') : NOTE);
        await settled(t, text);
    }
});

test('deleting a picture suggested in the Doc', async () => {
    const t = await setup();
    const at = t.api.indexOf(t.docId, '\ufffc');
    await by(t.api, t.docId, 'Ben', [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 1 } } }], { writeMode: 'SUGGEST' });
    const r = await t.sync(t.text);
    assert.match(r.text, /\{--!\[\]\(beach\.png\)--\}\{#/);
    await settled(t, r.text);
});

test('a comment on a picture', async () => {
    const t = await setup();
    const at = t.api.indexOf(t.docId, '\ufffc');
    await by(t.api, t.docId, 'Ben', [{ insertComment: { content: 'Nice!', range: { startIndex: at, endIndex: at + 1 } } }]);
    const r = await t.sync(t.text);
    assert.equal(Object.values(Review.readData(r.text).data.comments)[0].posts[0].text, 'Nice!');
    assert.match(bodyOf(r.text), /!\[\]\(beach\.png\)/);
    await settled(t, r.text);
});

test('a sync that fails halfway puts no picture in twice', async () => {
    for (const failAt of [1, 2, 3, 4, 5]) {
        const t = await setup();
        const text = t.text.replace('Last', '![](sunset.png)\n\nLast');
        let n = 0;
        const api = new Proxy(t.api, { get: (o, k) => (['get', 'batchUpdate'].includes(k) ? (...a) => {
            if (++n === failAt) throw Object.assign(new Error('Google Docs: 503'), { status: 503 });
            return o[k](...a);
        } : o[k]) });
        let r;
        try {
            r = await syncNote(text, api, { now, pictures: t.pictures });
        } catch {
            r = { text };
        }
        r = await t.sync(r.text);
        assert.equal(t.doc(), 'Trip\nThe beach:\n<beach.png>\n<sunset.png>\nLast words.\n', `failed at call ${failAt}`);
        await settled(t, r.text);
    }
});

test('getting pictures to Google: one temporary Doc, deleted afterwards', async () => {
    const docs = new FakeDocs();
    const drive = new FakeDrive();
    drive.docs = docs;
    const files = new PictureFiles(drive, docs);
    const png = 'data:image/png;base64,AAAA';
    const at = files.for((src) => (src === 'gone.png' ? null : { md5: src, blob: async () => src }), async (blob) => (blob === 'broken.png' ? null : blob === 'odd.svg' ? 'data:image/svg+xml,x' : png));
    assert.equal(at.info('gone.png'), null);
    assert.equal(at.info('mailto:x'), null);
    assert.equal(at.info('data:image/png;base64,AAAA'), null);
    assert.deepEqual(at.info('https://example.com/a.png'), { md5: '' });
    const got = await at.upload(['a.png', 'broken.png', 'odd.svg', 'https://example.com/a.png?x="1"&y=2']);
    assert.deepEqual([...got.keys()], ['a.png', 'https://example.com/a.png?x="1"&y=2']);
    assert.equal(docs.images.get(got.get('a.png')).src, png);
    assert.equal(docs.images.get([...got.values()][1]).src, 'https://example.com/a.png?x=&quot;1&quot;&amp;y=2');
    assert.equal(drive.imported.length, 1);
    assert.equal(docs.docs.size, 1);
    await at.done();
    assert.equal(docs.docs.size, 0);
    // Those Google does not take are not tried again.
    assert.equal(at.info('broken.png'), null);
    assert.equal(at.info('odd.svg'), null);
    assert.deepEqual(at.info('a.png'), { md5: 'a.png' });
});

test('many large pictures go in several temporary Docs; a refusal costs only its pictures', async () => {
    const docs = new FakeDocs();
    const drive = new FakeDrive();
    drive.docs = docs;
    const big = 'data:image/png;base64,' + 'A'.repeat(1.8e6);
    const at = new PictureFiles(drive, docs).for((src) => ({ md5: src, blob: async () => src }), async () => big);
    const names = ['1.png', '2.png', '3.png', '4.png', '5.png'];
    assert.deepEqual([...(await at.upload(names)).keys()], names);
    assert.equal(drive.imported.length, 3);
    await at.done();
    const { importDoc } = drive;
    drive.importDoc = async (name, html) => {
        if (html.includes('picture 0')) throw Object.assign(new Error('Google Drive: The user\'s Drive storage quota has been exceeded.'), { status: 403 });
        return importDoc.call(drive, name, html);
    };
    const later = new PictureFiles(drive, docs).for((src) => ({ md5: src, blob: async () => src }), async () => big);
    assert.deepEqual([...(await later.upload(names)).keys()], ['3.png', '4.png', '5.png']);
    drive.importDoc = async () => {
        throw Object.assign(new Error('Google Drive: 503'), { status: 503, temporary: true });
    };
    await assert.rejects(new PictureFiles(drive, docs).for((src) => ({ md5: src, blob: async () => src }), async () => big).upload(names), /503/);
});

test('a picture Google could not read has no size', () => {
    const e = (id, width) => [id, { inlineObjectProperties: { embeddedObject: { imageProperties: { contentUri: `https://x/${id}` }, size: { width: { unit: 'PT', ...(width ? { magnitude: width } : {}) }, height: {} } } } }];
    const p = (...elements) => ({ paragraph: { elements } });
    const json = { body: { content: [p({ textRun: { content: 'picture 0\n' } }), p({ inlineObjectElement: { inlineObjectId: 'a' } }), p({ textRun: { content: 'picture 1\n' } }), p({ inlineObjectElement: { inlineObjectId: 'b' } })] }, inlineObjects: Object.fromEntries([e('a', 0), e('b', 10)]) };
    assert.deepEqual([...addressesIn(json)], [[1, 'https://x/b']]);
});

test('random work with pictures on both sides settles, and loses nobody\'s', async () => {
    const [from, rounds] = [Number(process.env.GDOCS_FROM ?? 1000), Number(process.env.GDOCS_ROUNDS ?? 60)];
    for (let seed = from; seed < from + rounds; ++seed) {
        const { c, end } = await pictureCase(seed);
        const last = c.steps.filter((s) => s.sync).slice(-2).map((s) => s.sync);
        const where = `seed ${seed}\n${JSON.stringify(c)}`;
        assert.deepEqual(last[0], last[1], `settled: ${where}`);
        const pictures = fakePictures(end.api);
        const again = await syncNote(end.text, end.api, { now: () => '2026-11-30T12:00:00Z', pictures: { ...pictures, upload: () => assert.fail(`sent again: ${where}`), info: () => null } });
        assert.ok(!again.docChanged, where);
        // The same pictures in the same order; those of others are still there unless they took them out.
        const { objects } = end.api.docs.get(end.docId);
        const wrapped = Object.entries(objects).filter(([id]) => !end.api.pictures(end.docId).includes(id)).map(([, o]) => end.api.images.get(o.uri).src);
        const inDoc = [...end.doc.matchAll(/<([a-e]+\.png)>/g)].map((m) => m[1]);
        const inNote = [...end.note.matchAll(/!\[[^\]]*\]\(([^)]+)\)/g)].map((m) => m[1]);
        const running = inNote.filter((src) => inDoc.includes(src));
        assert.deepEqual(running, inDoc, `pictures: ${where}\n${end.note}\n${end.doc}`);
        for (const src of inNote) assert.ok(inDoc.includes(src) || wrapped.includes(src), `${src} is in the Doc: ${where}\n${end.note}\n${end.doc}`);
        if (!c.steps.some((s) => s.cut)) for (const s of c.steps) if (s.picture) assert.ok(end.doc.includes(`<${s.picture[1]}>`) || wrapped.includes(s.picture[1]), `${s.picture[1]}: ${where}`);
    }
});

test('recorded cases with pictures, shared with the desktop app', async () => {
    const cases = JSON.parse(readFileSync(new URL('../../src/autotests/data/gdocs-pictures.json', import.meta.url)));
    for (const [i, c] of cases.entries()) {
        let n = 0;
        await replay(c, ({ sync }, ...sides) => assert.deepEqual(sides, sync, `case ${i}, sync ${++n}`));
    }
});
