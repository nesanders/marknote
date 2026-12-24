// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// A linked note's pictures in its Google Doc (docs/gdocs.md, "Pictures").

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { FakeDocs } from '../src/gdocs/fakedocs.js';
import { FakeDrive } from '../src/fakedrive.js';
import { publish, syncNote, linkOf } from '../src/gdocs/sync.js';
import { PictureFiles, addressesIn, picturesIn } from '../src/gdocs/picturefiles.js';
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

/** Ben adds a picture before a text of the Doc. */
const ben = (t, before, name = 'ben.png', mode = undefined) => {
    t.api.addImage(`https://pics.example/${name}`, name, 200, 200);
    return by(t.api, t.docId, 'Ben', [{ insertInlineImage: { location: { index: t.api.indexOf(t.docId, before) }, uri: `https://pics.example/${name}` } }], mode);
};

test('pictures added in the Doc come into the note', async () => {
    const t = await setup();
    // In a line, and in a paragraph of its own.
    await ben(t, 'words');
    await by(t.api, t.docId, 'Ben', [{ insertText: { location: { index: t.api.indexOf(t.docId, 'Last') }, text: '\n' } }]);
    await ben(t, '\nLast', 'boat.png');
    let r = await t.sync(t.text);
    assert.equal(r.docChanged, false);
    assert.equal(bodyOf(r.text), '# Trip\n\nThe beach:\n\n![](beach.png)\n\n![](boat.png)\n\nLast ![](ben.png)words.\n');
    assert.deepEqual(t.pictures.received, ['boat.png', 'ben.png']);
    const { images, otherImages } = linkOf(r.text);
    assert.deepEqual(Object.values(images).map((e) => [e.src, e.md5, e.fresh]), [['beach.png', ['beach.png'], undefined], ['boat.png', ['boat.png'], undefined], ['ben.png', ['ben.png'], undefined]]);
    assert.equal(otherImages, undefined);
    let text = await settled(t, r.text);
    // From now on they are the note's: moved, and deleted there.
    r = await t.sync(text.replace('![](ben.png)', '').replace('The beach', 'The ![](boat.png)beach').replace('\n\n![](boat.png)\n', '\n'));
    assert.equal(t.doc(), 'Trip\nThe <boat.png>beach:\n<beach.png>\nLast words.\n');
    text = await settled(t, r.text);
    assert.deepEqual(t.pictures.received, ['boat.png', 'ben.png'], 'fetched once');
});

test('a picture from the Doc has its description there as alt text', async () => {
    const t = await setup();
    await ben(t, 'words');
    const api = { ...t.api, batchUpdate: (...a) => t.api.batchUpdate(...a), get: async (id) => {
        const json = await t.api.get(id);
        const objects = json.tabs[0].documentTab.inlineObjects;
        for (const o of Object.values(objects)) if (o.inlineObjectProperties.embeddedObject.size.width.magnitude === 200) o.inlineObjectProperties.embeddedObject.description = ' A [red]\n boat*';
        return json;
    } };
    const r = await syncNote(t.text, api, { now, pictures: t.pictures });
    assert.match(bodyOf(r.text), /Last !\[A red boat\]\(ben\.png\)words/);
});

test('pictures that cannot be fetched stay in the Doc', async () => {
    const t = await setup();
    t.pictures = fakePictures(t.api, { unreadable: ['ben.png'] });
    t.sync = (text) => syncNote(text, t.api, { now, pictures: t.pictures });
    await ben(t, 'words');
    await ben(t, 'Last', 'boat.png');
    const doc = 'Trip\nThe beach:\n<beach.png>\n<boat.png>Last <ben.png>words.\n';
    let r = await t.sync(t.text);
    assert.equal(t.doc(), doc);
    assert.equal(bodyOf(r.text), NOTE.replace('Last', '![](boat.png)Last'));
    assert.equal(linkOf(r.text).otherImages.length, 1);
    let text = await settled(t, r.text);
    // Also when the text around it changes, on either side.
    await by(t.api, t.docId, 'Ben', [{ insertText: { location: { index: t.api.indexOf(t.docId, 'words') }, text: 'few ' } }]);
    r = await t.sync(text.replace('Last words', 'My last words').replace('The beach', 'The sunny beach'));
    text = await settled(t, r.text);
    assert.equal(t.doc(), 'Trip\nThe sunny beach:\n<beach.png>\n<boat.png>My last <ben.png>few words.\n');
    // Without a way to get any (another device), they stay too.
    r = await syncNote(text, t.api, { now });
    assert.equal(r.docChanged, false);
    assert.equal(r.noteChanged, false);
});

test('those that only the Doc had before come into the note now', async () => {
    const t = await setup();
    await ben(t, 'words');
    const old = { ...t.pictures, receive: undefined };
    let r = await t.sync(t.text, { pictures: old });
    assert.equal(bodyOf(r.text), NOTE);
    assert.equal(linkOf(r.text).otherImages.length, 1);
    r = await t.sync(r.text);
    assert.match(bodyOf(r.text), /Last !\[\]\(ben\.png\)words/);
    assert.equal(linkOf(r.text).otherImages, undefined);
    await settled(t, r.text);
});

test('a suggested picture comes into the note once it is accepted', async () => {
    const t = await setup();
    const r1 = await ben(t, 'words', 'ben.png', { writeMode: 'SUGGEST' });
    let r = await t.sync(t.text);
    assert.equal(bodyOf(r.text), NOTE);
    const text = await settled(t, r.text);
    await by(t.api, t.docId, 'Ben', [{ acceptSuggestion: { suggestionId: r1.suggestionResponses[0].createdSuggestionIds[0] } }]);
    r = await t.sync(text);
    assert.match(bodyOf(r.text), /Last !\[\]\(ben\.png\)words/);
    await settled(t, r.text);
});

test('another picture of the same shape is not the one that was deleted', async () => {
    const t = await setup();
    await ben(t, 'words');
    let text = await settled(t, (await t.sync(t.text)).text);
    // Ben replaces his picture with a newer one, as large.
    const at = t.api.indexOf(t.docId, '\ufffcwords');
    await by(t.api, t.docId, 'Ben', [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 1 } } }]);
    await ben(t, 'words', 'newer.png');
    const r = await t.sync(text);
    assert.equal(bodyOf(r.text), NOTE.replace('words', '![](newer.png)words'));
    text = await settled(t, r.text);
    // When it cannot be told, one of the same shape is the same.
    await by(t.api, t.docId, 'Ben', [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 1 } } }]);
    await ben(t, 'words', 'newest.png');
    assert.equal((await t.sync(text, { pictures: { ...t.pictures, same: () => null } })).text.match(/Last !\[\]\((.*?)\)/)[1], 'newer.png');
});

test('a copy made in the Doc is the same picture', async () => {
    const t = await setup();
    t.api.copyPicture(t.docId, t.api.pictures(t.docId)[0], t.api.indexOf(t.docId, 'words'));
    let r = await t.sync(t.text);
    assert.equal(bodyOf(r.text), NOTE.replace('words', '![](beach.png)words'));
    assert.deepEqual(t.pictures.received, []);
    assert.equal(Object.values(linkOf(r.text).images)[0].objects.length, 2);
    let text = await settled(t, r.text);
    // Two copies of a new one: one file.
    await ben(t, 'Trip');
    t.api.copyPicture(t.docId, t.api.pictures(t.docId)[0], t.api.indexOf(t.docId, 'Last'));
    r = await t.sync(text);
    assert.equal(bodyOf(r.text), '# ![](ben.png)Trip\n\nThe beach:\n\n![](beach.png)\n\n![](ben.png)Last ![](beach.png)words.\n');
    assert.deepEqual(t.pictures.received, ['ben.png']);
    await settled(t, r.text);
});

test('pictures in rows of a table', async () => {
    const note = 'Before.\n\n| What | Look |\n| --- | --- |\n| Sea | ![the sea](sea.png) |\n| Code | `![](a.png)` |\n| Gone | ![x](gone.png) |\n\nAfter.\n';
    const t = await setup(note);
    t.pictures.missing.add('gone.png');
    let r = await t.sync(t.text);
    const rows = (sea) => `Before.\n| What | Look |\n| --- | --- |\n| Sea | ${sea} |\n| Code | \`![](a.png)\` |\n`;
    assert.ok(t.doc().startsWith(rows('<sea.png>')), t.doc());
    assert.equal(bodyOf(r.text), note);
    let text = await settled(t, r.text);
    // Small enough for a row; in the text it has its own size.
    const size = (id) => {
        const { width, height } = t.api.docs.get(t.docId).objects[id];
        return [width, height];
    };
    assert.deepEqual(size(t.api.pictures(t.docId)[0]), [150, 50]);
    r = await t.sync(text.replace('After.', 'After ![](sunset.png).'));
    assert.deepEqual(size(t.api.pictures(t.docId).at(-1)), [240, 60]);
    text = await settled(t, r.text);
    // Taken out in the Doc, and one put in there.
    const at = t.api.indexOf(t.docId, '\ufffc');
    await by(t.api, t.docId, 'Ben', [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 1 } } }]);
    r = await t.sync(text);
    assert.match(bodyOf(r.text), /\n\| Sea \| {2}\|\n/);
    text = await settled(t, r.text);
    await ben(t, ' |\n| Code');
    r = await t.sync(text);
    assert.match(bodyOf(r.text), /\n\| Sea \| !\[\]\(ben\.png\) \|\n/);
    await settled(t, r.text);
});

test('a picture put into a code block of the Doc stays there', async () => {
    const t = await setup('Before.\n\n```\nlet a;\nlet b;\n```\n\nAfter.\n');
    await ben(t, 'b;');
    let r = await t.sync(t.text);
    assert.equal(t.doc(), 'Before.\nlet a;\nlet <ben.png>b;\nAfter.\n');
    assert.equal(bodyOf(r.text), 'Before.\n\n```\nlet a;\nlet b;\n```\n\nAfter.\n');
    assert.deepEqual(t.pictures.received, [], 'no file is made of it');
    await settled(t, r.text);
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

test('the width and the caption of a picture stay in the note (docs/images.md)', async () => {
    const note = '# Trip\n\n![The beach|300](beach.png "At (or near) \\"the\\" beach")\n\nAnd on.\n\nLast words.\n';
    const t = await setup(note);
    assert.equal(t.doc(), 'Trip\n<beach.png>\nAnd on.\nLast words.\n');
    let text = await settled(t, t.text);
    assert.equal(bodyOf(text), note);
    // Another width is nothing to the Doc.
    const calls = t.api.calls.length;
    text = await settled(t, (await t.sync(text.replace('|300', '|200'))).text);
    assert.ok(!t.api.calls.slice(calls).some((c) => c.batchUpdate));
    assert.equal(bodyOf(text), note.replace('|300', '|200'));
    // Moved in the Doc, it comes back as it was.
    t.api.movePicture(t.docId, t.api.pictures(t.docId)[0], 'words.');
    const r = await t.sync(text);
    assert.equal(bodyOf(r.text), '# Trip\n\nAnd on.\n\nLast ![The beach|200](beach.png "At (or near) \\"the\\" beach")words.\n');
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
    assert.equal(docs.images.get(got.get('a.png').uri).src, png);
    assert.deepEqual([got.get('a.png').width, got.get('a.png').height], [90, 60]);
    assert.equal(docs.images.get([...got.values()][1].uri).src, 'https://example.com/a.png?x=&quot;1&quot;&amp;y=2');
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
    assert.deepEqual([...addressesIn(json)], [[1, { uri: 'https://x/b', width: 10, height: 0 }]]);
});

test('making files of a Doc\'s pictures', async () => {
    const docs = new FakeDocs();
    const drive = new FakeDrive();
    drive.docs = docs;
    const { documentId: id } = await docs.create('T');
    const add = (index, src, width, height, mode) => docs.batchUpdate(id, [{ insertInlineImage: { location: { index }, uri: docs.addImage(`https://x/${src}-${index}`, `data:${src}`, width, height) } }], mode);
    await add(1, 'image/png;base64,AAAA', 100, 50);
    await add(2, 'image/jpeg;base64,BBBB', 100, 50);
    await add(3, 'image/png;base64,AAAA', 33.3, 7);
    await add(4, 'image/svg+xml;base64,CCCC', 10, 10);
    await add(4, 'image/gif;base64,DDDD', 100, 50, { writeMode: 'SUGGEST' });
    const json = await docs.get(id);
    const ids = docs.pictures(id);
    const html = await drive.exportDoc(id);
    const base = (map) => ids.map((x) => map.get(x)?.data);
    assert.deepEqual(base(picturesIn(json, html)), ['AAAA', 'BBBB', 'AAAA', undefined, 'CCCC'], 'by their size and order; no suggested ones');
    // One of the same size too many (in a header, say): only what is certain.
    const extra = `<img src="data:image/png;base64,EEEE" style="width: 133.33px; height: 66.67px;">`;
    assert.deepEqual(base(picturesIn(json, html.replace('<body>', `<body>${extra}`))), [undefined, undefined, 'AAAA', undefined, 'CCCC']);

    const saved = [];
    const files = new PictureFiles(drive, docs);
    const at = files.for(() => null, undefined, async (name, ext, blob) => {
        saved.push([name, ext, blob.type, blob.size]);
        return { src: `${name}.${ext}`, md5: 'm' };
    });
    const got = await at.receive(id, json, [ids[1], ids[2], ids[4]], [ids[0]]);
    assert.deepEqual(got.get(ids[2]), { same: ids[0] });
    assert.deepEqual(saved.map(([, ...x]) => x), [['jpg', 'image/jpeg', 3]]);
    assert.match(saved[0][0], /^[0-9a-f]{10}$/);
    assert.deepEqual(got.get(ids[1]), { src: `${saved[0][0]}.jpg`, md5: 'm' });
    assert.deepEqual(ids.map((x) => at.unreadable(id, x)), [false, false, false, false, true]);
    // Whether it shows a file of the notebook; the Doc is fetched once.
    const compared = [];
    const { exportDoc } = drive;
    let fetched = 0;
    drive.exportDoc = (x) => (++fetched, exportDoc.call(drive, x));
    const with_ = files.for((src) => (src === 'none.png' ? null : { md5: '', blob: async () => src }), undefined, null, async (a, b) => (compared.push([a, b.type, b.size]), a === 'a.png'));
    assert.equal(with_.receive, null);
    assert.equal(await with_.same(id, json, ids[1], 'a.png'), true);
    assert.equal(await with_.same(id, json, ids[1], 'b.png'), false);
    assert.equal(await with_.same(id, json, ids[1], 'none.png'), null);
    assert.equal(await with_.same(id, json, ids[3], 'a.png'), null, 'a suggested one');
    assert.deepEqual(compared, [['a.png', 'image/jpeg', 3], ['b.png', 'image/jpeg', 3]]);
    assert.equal(fetched, 1);
    // The same name on every device, and in the desktop app (src/autotests/gdocstest.cpp).
    drive.exportDoc = async () => '<img src="data:image/png;base64,AAAA" style="width: 4px; height: 4px">';
    const small = { inlineObjects: { 'kix.é': { inlineObjectProperties: { embeddedObject: { size: { width: { magnitude: 3 }, height: { magnitude: 3 } } } } } }, body: { content: [{ paragraph: { elements: [{ inlineObjectElement: { inlineObjectId: 'kix.é' } }] } }] } };
    await new PictureFiles(drive, docs).for(() => null, undefined, async (name) => (assert.equal(name, '01ec83bc7b'), { src: 'x' })).receive('doc1', small, ['kix.é'], []);
    drive.exportDoc = exportDoc;
    await new PictureFiles(drive, docs).for(() => null, undefined, async (name) => (assert.equal(name, saved[0][0]), { src: 'x' })).receive(id, json, [ids[1]], []);
    // Too large for Drive: they stay in the Doc. No connection: tried again.
    drive.exportDoc = async () => { throw Object.assign(new Error('Google Drive: This file is too large to be exported.'), { status: 403 }); };
    const next = () => files.for(() => null, undefined, async () => ({ src: 'x' }));
    assert.equal((await next().receive(id, json, [ids[2]], [])).size, 0);
    assert.equal(at.unreadable(id, ids[2]), true);
    drive.exportDoc = async () => { throw new Error('offline'); };
    await assert.rejects(next().receive(id, json, [ids[0]], []), /offline/);
    assert.equal(at.unreadable(id, ids[0]), false);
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
        const { objects, chars } = end.api.docs.get(end.docId);
        const wrapped = chars.flatMap((ch) => ch.para?.positioned ?? []).map((id) => end.api.images.get(objects[id].uri).src);
        const srcOf = (c) => end.api.images.get(objects[c.object].uri).src;
        const inDoc = chars.filter((c) => c.object).map(srcOf);
        const sources = (md) => [...md.matchAll(/!\[[^\]]*\]\(([^) ]+)[^\n]*?\)/g)].map((m) => m[1]);
        const inNote = sources(end.note);
        assert.deepEqual(inNote.filter((src) => inDoc.includes(src)).sort(), [...inDoc].sort(), `pictures: ${where}\n${end.note}\n${end.doc}`);
        // (Text typed next to a suggestion can stand on its other side in the note.)
        const agreed = chars.filter((c) => c.object && !c.ins).map(srcOf);
        assert.deepEqual(sources(end.note.replace(/\{\+\+.*?\+\+\}/g, '')).filter((src) => agreed.includes(src)), agreed, `their order: ${where}\n${end.note}\n${end.doc}`);
        for (const src of inNote) assert.ok(inDoc.includes(src) || wrapped.includes(src), `${src} is in the Doc: ${where}\n${end.note}\n${end.doc}`);
        if (!c.steps.some((s) => s.cut || s.drop !== undefined)) for (const s of c.steps) if (s.picture) assert.ok(end.doc.includes(`<${s.picture[1]}>`) || wrapped.includes(s.picture[1]), `${s.picture[1]}: ${where}`);
    }
});

test('recorded cases with pictures, shared with the desktop app', async () => {
    const cases = JSON.parse(readFileSync(new URL('../../src/autotests/data/gdocs-pictures.json', import.meta.url)));
    for (const [i, c] of cases.entries()) {
        let n = 0;
        await replay(c, ({ sync }, ...sides) => assert.deepEqual(sides, sync, `case ${i}, sync ${++n}`));
    }
});
