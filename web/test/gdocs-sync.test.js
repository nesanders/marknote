// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { COLORED, numbered, replay, textCase } from './gdocs-cases.js';
import { withoutColors } from '../src/colors.js';
import { FakeDocs } from '../src/gdocs/fakedocs.js';
import { publish, syncNote, linkOf, unlink, rebaseResult } from '../src/gdocs/sync.js';
import { readDoc } from '../src/gdocs/docmodel.js';
import { project, committed } from '../src/gdocs/project.js';
import * as Review from '../src/review.js';

const NOTE = '# Launch plan\n\nThe launch is on **Friday** and the budget is 40k.\n\n- Book the room\n- Order lunch\n  - vegan option\n\nSee [the brief](https://example.com/brief).\n';
let clock = 0;
const ROUNDS = Number(process.env.GDOCS_ROUNDS ?? 60);
const FROM = Number(process.env.GDOCS_FROM ?? 0);
const opts = { now: () => `2026-11-30T12:${String(clock++ % 60).padStart(2, '0')}:00Z` };

async function setup(note = NOTE) {
    const api = new FakeDocs();
    const r = await publish(note, 'Launch plan', api, opts);
    const docId = linkOf(r.text).docId;
    return { api, docId, text: r.text, r };
}

const bodyOf = (text) => Review.split(text).body;

test('publish: the Doc holds the note, formatted', async () => {
    const { api, docId, text, r } = await setup();
    assert.equal(r.status, 'synced');
    assert.equal(api.committedText(docId), committed(project(bodyOf(text))).text);
    assert.equal(api.text(docId), 'Launch plan\nThe launch is on Friday and the budget is 40k.\nBook the room\nOrder lunch\nvegan option\nSee the brief.\n');
    const json = await api.get(docId);
    const paras = json.tabs[0].documentTab.body.content.filter((x) => x.paragraph).map((x) => x.paragraph);
    assert.equal(paras[0].paragraphStyle.namedStyleType, 'HEADING_1');
    assert.ok(paras[2].bullet && paras[3].bullet && paras[4].bullet);
    assert.equal(paras[2].bullet.listId, paras[4].bullet.listId, 'one list');
    assert.equal(paras[4].bullet.nestingLevel, 1);
    const friday = paras[1].elements.find((e) => e.textRun.content === 'Friday');
    assert.equal(friday.textRun.textStyle.bold, true);
    const link = paras[5].elements.find((e) => e.textRun.content === 'the brief');
    assert.equal(link.textRun.textStyle.link.url, 'https://example.com/brief');
    assert.equal(bodyOf(text), NOTE, 'the note text is unchanged');
    // A second sync changes nothing.
    const again = await syncNote(text, api, opts);
    assert.equal(again.docChanged, false);
    assert.equal(again.noteChanged, false);
});

test('text edits go both ways, and the note wins a clash', async () => {
    const { api, docId, text } = await setup();
    // In Google Docs: an edit in the list.
    await api.as('Ben', () => api.batchUpdate(docId, [{ insertText: { location: { index: api.indexOf(docId, 'lunch') + 5 }, text: ' for 12' } }]));
    // In Marknote: an edit in the first paragraph.
    let t = text.replace('budget is 40k', 'budget is 45k');
    let r = await syncNote(t, api, opts);
    assert.equal(r.status, 'synced');
    assert.match(bodyOf(r.text), /- Order lunch for 12\n/);
    assert.match(bodyOf(r.text), /budget is 45k/);
    assert.match(api.text(docId), /budget is 45k\.\nBook the room\nOrder lunch for 12\n/);
    // A clash: both change "45k".
    await api.batchUpdate(docId, [{ deleteContentRange: { range: { startIndex: api.indexOf(docId, '45k'), endIndex: api.indexOf(docId, '45k') + 3 } } }, { insertText: { location: { index: api.indexOf(docId, '45k') }, text: '50k' } }]);
    t = r.text.replace('45k', '48k');
    r = await syncNote(t, api, opts);
    assert.match(bodyOf(r.text), /budget is 48k/);
    assert.match(api.text(docId), /budget is 48k/);
    // New paragraph typed in the Doc: a list item stays a list item; escaping.
    const at = api.indexOf(docId, 'Book the room') + 'Book the room'.length;
    await api.batchUpdate(docId, [{ insertText: { location: { index: at }, text: '\nBring *pens*' } }]);
    r = await syncNote(r.text, api, opts);
    assert.match(bodyOf(r.text), /- Book the room\n- Bring \\\*pens\\\*\n- Order lunch/);
    assert.equal(api.committedText(docId), committed(project(bodyOf(r.text))).text);
});

test('deleting formatted text in the Doc removes its syntax too', async () => {
    const { api, docId, text } = await setup();
    const at = api.indexOf(docId, 'on Friday');
    await api.batchUpdate(docId, [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 'on Friday '.length } } }]);
    const r = await syncNote(text, api, opts);
    assert.match(bodyOf(r.text), /The launch is and the budget/);
    assert.doesNotMatch(bodyOf(r.text), /\*\*/);
});

test('suggestions from the Doc: shown, accepted in Marknote, accepted in the Doc', async () => {
    const { api, docId, text } = await setup();
    const at = api.indexOf(docId, 'Friday');
    const res = await api.as('Ben', () => api.batchUpdate(docId, [
        { deleteContentRange: { range: { startIndex: at, endIndex: at + 6 } } },
    ], { writeMode: 'SUGGEST' }));
    const gid = res.suggestionResponses[0].createdSuggestionIds[0];
    await api.as('Cat', () => api.batchUpdate(docId, [{ insertText: { location: { index: at }, text: 'Monday' } }], { writeMode: 'SUGGEST' }));
    let r = await syncNote(text, api, opts);
    const body = bodyOf(r.text);
    assert.match(body, /on \*\*\{\+\+Monday\+\+\}\{#g[\w-]+\}\{--Friday--\}\{#g[\w-]+\}\*\* and/);
    const o = Review.overview(r.text);
    assert.equal(o.suggestions.length, 2);
    assert.deepEqual(o.suggestions.map((x) => x.author).sort(), ['Ben', 'Cat']);
    // Accept the deletion in Marknote: queued, then done in the Doc.
    const del = o.suggestions.find((s) => s.deleted === 'Friday');
    const t = Review.apply(r.text, { type: 'accept', id: del.id });
    assert.deepEqual(Review.readData(t).data.google.outbox, [{ google: [gid], type: 'accept' }]);
    r = await syncNote(t, api, opts);
    assert.equal(api.committedText(docId).includes('Friday'), false);
    assert.deepEqual(Review.readData(r.text).data.google.outbox, []);
    // Accept the insertion in Google Docs.
    const ins = Review.overview(r.text).suggestions[0];
    await api.batchUpdate(docId, [{ acceptSuggestion: { suggestionId: Review.readData(r.text).data.suggestions[ins.id].google[0] } }]);
    r = await syncNote(r.text, api, opts);
    assert.match(bodyOf(r.text), /The launch is on \*\*Monday\*\* and/);
    assert.equal(Review.overview(r.text).suggestions.length, 0);
    assert.equal(api.committedText(docId), committed(project(bodyOf(r.text))).text);
});

test('suggestions from Marknote go to the Doc; rejected there', async () => {
    const { api, docId, text } = await setup();
    const from = bodyOf(text).indexOf('40k');
    let t = Review.apply(text, { type: 'suggest', from, to: from + 3, insert: '45k', id: 's1', author: 'Ann', time: '2026-11-30T12:00:00Z' });
    let r = await syncNote(t, api, opts);
    const g = Review.readData(r.text).data.suggestions.s1.google;
    assert.equal(g.length, 1, 'a replacement is one suggestion');
    assert.match(api.text(docId), /40k45k|45k40k/);
    assert.equal(api.committedText(docId).includes('45k'), false);
    for (const id of g) await api.batchUpdate(docId, [{ rejectSuggestion: { suggestionId: id } }]);
    r = await syncNote(r.text, api, opts);
    assert.match(bodyOf(r.text), /budget is 40k\./);
    assert.equal(Review.overview(r.text).suggestions.length, 0);
    // Nothing more to do.
    const again = await syncNote(r.text, api, opts);
    assert.equal(again.docChanged, false);
});

test('comments go both ways: threads, replies, resolve, delete', async () => {
    const { api, docId, text } = await setup();
    // A comment in the Doc.
    const at = api.indexOf(docId, '40k');
    await api.as('Ben', () => api.batchUpdate(docId, [{ insertComment: { content: 'Is this confirmed?', range: { startIndex: at, endIndex: at + 3 } } }]));
    let r = await syncNote(text, api, opts);
    let o = Review.overview(r.text);
    assert.equal(o.comments.length, 1);
    const c = o.comments[0];
    assert.equal(c.quote, '40k');
    assert.equal(c.posts[0].author, 'Ben');
    assert.match(bodyOf(r.text), /\{==40k==\}\{#g/);
    // Reply and comment in Marknote.
    let t = Review.apply(r.text, { type: 'reply', id: c.id, author: 'Ann', time: '2026-11-30T13:00:00Z', text: 'Yes.' });
    const from = bodyOf(t).indexOf('Book the room');
    t = Review.apply(t, { type: 'comment', from, to: from + 13, id: 'c1', author: 'Ann', time: '2026-11-30T13:01:00Z', text: 'Which room?' });
    r = await syncNote(t, api, opts);
    let json = await api.get(docId);
    assert.equal(json.comments.length, 2);
    assert.deepEqual(json.comments[0].replies.map((x) => x.content), ['Yes.']);
    const mine = json.comments.find((x) => x.headPost.content === 'Which room?');
    assert.ok(mine);
    const anchor = json.tabs[0].documentTab.commentAnchors[mine.anchorId].ranges[0];
    assert.equal(api.text(docId).slice(anchor.startIndex - 1, anchor.endIndex - 1), 'Book the room');
    // Resolved in the Doc → resolved in the note.
    await api.as('Ben', () => api.batchUpdate(docId, [{ addCommentReply: { commentId: json.comments[0].commentId, post: { content: 'Thanks', commentAction: 'RESOLVE' } } }]));
    r = await syncNote(r.text, api, opts);
    o = Review.overview(r.text);
    const ben = o.comments.find((x) => x.posts[0].author === 'Ben');
    assert.equal(ben.status, 'resolved');
    assert.deepEqual(ben.posts.map((x) => x.text), ['Is this confirmed?', 'Yes.', 'Thanks']);
    // Resolved in the note → resolved in the Doc; deleted in the note → deleted in the Doc.
    t = Review.apply(r.text, { type: 'resolve', id: 'c1' });
    r = await syncNote(t, api, opts);
    json = await api.get(docId);
    assert.equal(json.comments.find((x) => x.headPost.content === 'Which room?').status, 'RESOLVED');
    t = Review.apply(r.text, { type: 'deleteComment', id: 'c1' });
    r = await syncNote(t, api, opts);
    json = await api.get(docId);
    assert.equal(json.comments.length, 1);
    // Deleted in the Doc (Ben's thread; deleted by Ben) → gone from the note.
    await api.as('Ben', () => api.batchUpdate(docId, [{ deleteComment: { commentId: json.comments[0].commentId } }]));
    r = await syncNote(r.text, api, opts);
    assert.equal(Review.overview(r.text).comments.length, 0);
    assert.doesNotMatch(bodyOf(r.text), /\{==/);
});

test('deleting someone else\'s thread in Marknote resolves it in the Doc', async () => {
    const { api, docId, text } = await setup();
    const at = api.indexOf(docId, 'Launch');
    await api.as('Ben', () => api.batchUpdate(docId, [{ insertComment: { content: 'Title?', range: { startIndex: at, endIndex: at + 6 } } }]));
    let r = await syncNote(text, api, opts);
    const id = Review.overview(r.text).comments[0].id;
    r = await syncNote(Review.apply(r.text, { type: 'deleteComment', id }), api, opts);
    const json = await api.get(docId);
    assert.equal(json.comments[0].status, 'RESOLVED');
});

test('unlink removes Google ids and the link', async () => {
    const { text } = await setup();
    const u = unlink(text);
    assert.equal(linkOf(u), null);
    assert.equal(u, NOTE);
});

test('a note published with comments and suggestions takes them along', async () => {
    let note = NOTE;
    const from = note.indexOf('budget');
    note = Review.apply(note, { type: 'comment', from, to: from + 6, id: 'c1', author: 'Ann', time: 't', text: 'Check' });
    const f2 = Review.split(note).body.indexOf('Book');
    note = Review.apply(note, { type: 'suggest', from: f2, to: f2 + 4, insert: 'Reserve', id: 's1', author: 'Ann', time: 't' });
    const { api, docId, text } = await setup(note);
    const json = await api.get(docId);
    assert.equal(json.comments.length, 1);
    assert.equal(json.suggestions.length, 1);
    assert.equal(api.committedText(docId), committed(project(bodyOf(text))).text);
    const again = await syncNote(text, api, opts);
    assert.equal(again.docChanged, false);
});

test('random edits on both sides converge', async () => {
    let seed = 11;
    const rnd = (n) => ((seed = (seed * 1103515245 + 12345) % 2147483648) % n);
    const words = ['alpha', 'beta', 'gamma', 'delta', '**bold**', '*it*', 'x', 'yes', 'no'];
    const { api, docId, text } = await setup();
    let t = text;
    for (let round = 0; round < ROUNDS; ++round) {
        // Marknote: replace or insert a word in a random text line.
        if (rnd(2)) {
            const { body, data } = Review.split(t);
            const lines = body.split('\n');
            const candidates = lines.map((l, i) => i).filter((i) => /^(The |- |See )/.test(lines[i]));
            const li = candidates[rnd(candidates.length)];
            const parts = lines[li].split(' ');
            const k = 1 + rnd(Math.max(1, parts.length - 1));
            if (rnd(3) === 0 && parts.length > 3) parts.splice(k, 1);
            else parts.splice(k, 0, words[rnd(words.length)]);
            lines[li] = parts.join(' ');
            t = Review.join(lines.join('\n'), data);
        }
        // Google Docs: insert or delete a word somewhere in the body (not the last newline).
        if (rnd(2)) {
            const doc = api.text(docId);
            const spaces = [...doc.matchAll(/ /g)].map((m) => m.index);
            if (spaces.length) {
                const at = spaces[rnd(spaces.length)];
                if (rnd(3) === 0) {
                    const end = doc.indexOf(' ', at + 1);
                    if (end > at && !doc.slice(at, end).includes('\n')) await api.as('Ben', () => api.batchUpdate(docId, [{ deleteContentRange: { range: { startIndex: at + 1, endIndex: end + 1 } } }]));
                } else {
                    await api.as('Ben', () => api.batchUpdate(docId, [{ insertText: { location: { index: at + 1 }, text: ' ' + ['red', 'green', 'blue'][rnd(3)] } }]));
                }
            }
        }
        const r = await syncNote(t, api, opts);
        assert.equal(r.status, 'synced', `round ${round}`);
        t = r.text;
        assert.equal(api.committedText(docId), committed(project(Review.split(t).body)).text, `round ${round}`);
    }
});

test('a deleted Doc gives a clear error and leaves the note alone', async () => {
    const { api, docId, text } = await setup();
    api.docs.delete(docId);
    await assert.rejects(syncNote(text, api, opts), /linked Google Doc was not found.*Stop syncing/);
});

test('an API that is not enabled stops the sync during the outbox (not skipped)', async () => {
    const { api, text } = await setup();
    // A linked suggestion accepted in Marknote: queued.
    let t = text.replace('budget is 40k', 'budget is {++big ++}{#s1}40k');
    t = Review.join(Review.split(t).body, { ...Review.readData(text).data, suggestions: { s1: { author: 'A', google: ['g1'], time: 't' } } });
    t = Review.apply(t, { type: 'accept', id: 's1' });
    assert.equal(Review.readData(t).data.google.outbox.length, 1);
    const orig = api.batchUpdate.bind(api);
    api.batchUpdate = async () => {
        throw Object.assign(new Error('Google Docs: the Google Docs API is not enabled in your Google Cloud project.'), { status: 403 });
    };
    await assert.rejects(syncNote(t, api, opts), /not enabled/);
    api.batchUpdate = orig;
});

test('deleting a thread one may not delete resolves it, whatever the 403 says', async () => {
    const { api, docId, text } = await setup();
    const at = api.indexOf(docId, 'Launch');
    await api.as('Ben', () => api.batchUpdate(docId, [{ insertComment: { content: 'Title?', range: { startIndex: at, endIndex: at + 6 } } }]));
    let r = await syncNote(text, api, opts);
    const id = Review.overview(r.text).comments[0].id;
    const orig = api.batchUpdate.bind(api);
    api.batchUpdate = async (doc, reqs, wc) => {
        if (reqs[0]?.deleteComment) throw Object.assign(new Error('Google Docs: The caller does not have permission'), { status: 403 });
        return orig(doc, reqs, wc);
    };
    r = await syncNote(Review.apply(r.text, { type: 'deleteComment', id }), api, opts);
    api.batchUpdate = orig;
    assert.equal(r.status, 'synced');
    assert.equal((await api.get(docId)).comments[0].status, 'RESOLVED');
});

// Suggesting mode, syncing between keystrokes (as both apps do while you type).
async function typeAndSync(start, keys, at) {
    const { api, docId, text } = await setup(start);
    let t = text;
    let cur = at(Review.split(t).body);
    for (let i = 0; i < keys.length; ++i) {
        const k = keys[i];
        const del = k === '\b';
        const r = Review.suggestEdit(t, del ? cur - 1 : cur, cur, del ? '' : k, { author: 'Me', time: opts.now(), id: Review.newId('s'), dir: 'backward' });
        if (r) ({ text: t, cursor: cur } = r);
        if (i % 2 === 1) {
            const fromEnd = Review.split(t).body.length - cur;
            const s = await syncNote(t, api, opts);
            assert.notEqual(s.status, 'error');
            t = s.text;
            cur = Review.split(t).body.length - fromEnd;
        }
    }
    t = (await syncNote(t, api, opts)).text;
    t = (await syncNote(t, api, opts)).text;
    return { api, docId, t };
}

test('suggesting: typing on in a synced insertion updates the Doc suggestion', async () => {
    const { api, docId, t } = await typeAndSync('Test\n\nTest\n\nTest\n', ' more words here', (b) => b.length - 1);
    const { body, data } = Review.split(t);
    assert.match(body, /^Test\n\nTest\n\nTest\{\+\+ more words here\+\+\}\{#s\w+\}\n$/);
    const doc = await api.get(docId);
    assert.equal(api.text(docId), 'Test\nTest\nTest more words here\n');
    const ids = Object.keys(data.suggestions);
    assert.equal(ids.length, 1);
    assert.equal(data.suggestions[ids[0]].google.length, 1);
    assert.ok(data.suggestions[ids[0]].sig);
    assert.ok(doc, 'the Doc is readable');
    // Accepting it in the Doc commits all of it.
    await api.as('Ben', () => api.batchUpdate(docId, [{ acceptSuggestion: { suggestionId: data.suggestions[ids[0]].google[0] } }]));
    const r = await syncNote(t, api, opts);
    assert.equal(Review.split(r.text).body, 'Test\n\nTest\n\nTest more words here\n');
});

test('suggesting: deleting a word key by key, then typing over it', async () => {
    const { api, docId, t } = await typeAndSync('Alpha beta gamma\n', '\b\b\b\bdelta', (b) => b.indexOf(' gamma'));
    const { body, data } = Review.split(t);
    // Deleting then typing: an insertion before a deletion (one each, however often it synced).
    assert.match(body, /^Alpha \{\+\+delta\+\+\}\{#s\w+\}\{--beta--\}\{#s\w+\} gamma\n$/);
    assert.equal(api.text(docId), 'Alpha deltabeta gamma\n');
    assert.equal(Object.keys(data.suggestions).length, 1);
    await api.as('Ben', async () => {
        for (const e of Object.values(data.suggestions)) for (const g of e.google) await api.batchUpdate(docId, [{ acceptSuggestion: { suggestionId: g } }]);
    });
    const r = await syncNote(t, api, opts);
    assert.equal(Review.split(r.text).body, 'Alpha delta gamma\n');
});

test("the Doc's last newline is never deleted", async () => {
    const { api, docId, text } = await setup('One\n\nTwo\n');
    let r = await syncNote(text.replace('One\n\nTwo\n', 'One\n'), api, opts);
    assert.equal(r.status, 'synced');
    assert.equal(api.text(docId), 'One\n');
    r = await syncNote(r.text.replace('One\n', 'One\n\nTwo\n\nThree\n'), api, opts);
    assert.equal(api.text(docId), 'One\nTwo\nThree\n');
    r = await syncNote(r.text.replace('One\n\nTwo\n\nThree\n', 'Three\n'), api, opts);
    assert.equal(api.text(docId), 'Three\n');
});

test('typing on while a sync runs does not double the text (the result is rebased, not dropped)', async () => {
    const { api, text } = await setup('# Plan\n\nFirst paragraph here.\n\nSecond paragraph here.\n');
    const typed1 = text.replace('First paragraph here.', 'First paragraph here. Hello');
    const r1 = await syncNote(typed1, api, opts); // "Hello" goes to the Doc
    // The user kept typing while that ran: the result goes on top of the current text.
    const typed2 = typed1.replace('Hello', 'Hello world');
    const merged = rebaseResult(typed1, r1.text, typed2);
    assert.equal(bodyOf(merged), '# Plan\n\nFirst paragraph here. Hello world\n\nSecond paragraph here.\n');
    assert.equal(linkOf(merged).base, linkOf(r1.text).base, 'the new link state is kept');
    let t = merged;
    for (let i = 0; i < 3; ++i) t = (await syncNote(t, api, opts)).text;
    assert.equal(bodyOf(t), '# Plan\n\nFirst paragraph here. Hello world\n\nSecond paragraph here.\n');
    assert.equal(api.text(linkOf(t).docId), 'Plan\nFirst paragraph here. Hello world\nSecond paragraph here.\n');
});

test("the Doc's edits that arrive while the user types on are kept too", async () => {
    const { api, docId, text } = await setup('# Plan\n\nFirst paragraph here.\n\nSecond paragraph here.\n');
    await api.as('Ben', () => api.batchUpdate(docId, [{ insertText: { location: { index: api.indexOf(docId, 'Second') }, text: 'Ben says: ' } }]));
    const r = await syncNote(text, api, opts); // takes Ben's edit into the note
    const typed = text.replace('First paragraph here.', 'First paragraph here, typed meanwhile.');
    const merged = rebaseResult(text, r.text, typed);
    assert.match(bodyOf(merged), /First paragraph here, typed meanwhile\./);
    assert.match(bodyOf(merged), /Ben says: Second/);
});

test('a sync leaves new paragraphs at the end that are still empty', () => {
    const data = (rev) => `<!-- marknote-review {"google":{"docId":"d","revision":"${rev}"}} -->\n`;
    const input = `One\n\nTwo\n\n${data('r1')}`;
    const result = `One more\n\nTwo\n\n${data('r2')}`;
    assert.equal(rebaseResult(input, result, input), result);
    const typed = `One\n\nTwo\n\n\n\n${data('r1')}`;
    assert.equal(rebaseResult(input, result, typed), `One more\n\nTwo\n\n\n\n${data('r2')}`);
    assert.equal(rebaseResult(typed, result, typed), `One more\n\nTwo\n\n\n\n${data('r2')}`);
});

test('a sync that finds the Doc changed meanwhile keeps the base at what it sent', async () => {
    const { api, docId, text } = await setup('# Plan\n\nFirst paragraph here.\n\nSecond paragraph here.\n');
    const orig = api.batchUpdate.bind(api);
    let once = true;
    // Ben types in the Doc just as our edit goes in.
    api.batchUpdate = async (id, reqs, wc) => {
        const out = await orig(id, reqs, wc);
        if (once && reqs.some((q) => q.insertText)) {
            once = false;
            await api.as('Ben', () => orig(id, [{ insertText: { location: { index: api.indexOf(docId, 'Mine') + 4 }, text: ' and Ben' } }]));
        }
        return out;
    };
    const typed = text.replace('First paragraph here.', 'First paragraph here. Mine');
    const r = await syncNote(typed, api, opts);
    assert.equal(r.status, 'pending');
    let t = r.text;
    for (let i = 0; i < 3; ++i) t = (await syncNote(t, api, opts)).text;
    assert.equal(bodyOf(t), '# Plan\n\nFirst paragraph here. Mine and Ben\n\nSecond paragraph here.\n');
    assert.equal(api.text(docId), 'Plan\nFirst paragraph here. Mine and Ben\nSecond paragraph here.\n');
});

// Line breaks and paragraphs (docs/gdocs.md, "Paragraphs and blank lines").

const insertAfter = (api, docId, where, text, wc) => api.as('Ben', () => api.batchUpdate(docId, [{ insertText: { location: { index: api.indexOf(docId, where) + where.length }, text } }], wc));
const SUGGEST = { writeMode: 'SUGGEST' };
async function settle(text, api, times = 3) {
    let r;
    for (let i = 0; i < times; ++i) {
        r = await syncNote(text, api, opts);
        text = r.text;
    }
    assert.deepEqual([r.status, r.noteChanged, r.docChanged], ['synced', false, false], 'settled');
    return text;
}

test('paragraphs typed in the Doc are paragraphs in the note, wherever they are typed', async () => {
    const note = '# Title\n\nOne.\n\n- a\n- b\n\nLast.\n';
    for (const [where, want] of [
        ['Title', '# Title\n\nNew\n\nOne.\n\n- a\n- b\n\nLast.\n'],
        ['One.', '# Title\n\nOne.\n\nNew\n\n- a\n- b\n\nLast.\n'],
        ['a', '# Title\n\nOne.\n\n- a\n- New\n- b\n\nLast.\n'],
        ['Last.', '# Title\n\nOne.\n\n- a\n- b\n\nLast.\n\nNew\n'],
    ]) {
        const { api, docId, text } = await setup(note);
        await insertAfter(api, docId, where, '\nNew');
        const doc = api.text(docId);
        assert.equal(bodyOf(await settle(text, api)), want);
        assert.equal(api.text(docId), doc, 'the Doc keeps what was typed');
    }
});

test('blank lines typed in the Doc stay there and do not reach the note', async () => {
    const { api, docId, text } = await setup('One.\n\nTwo.\n');
    await insertAfter(api, docId, 'One.', '\n');
    await insertAfter(api, docId, 'Two.', '\n\n');
    let t = await settle(text, api);
    assert.equal(bodyOf(t), 'One.\n\nTwo.\n');
    assert.equal(api.text(docId), 'One.\n\nTwo.\n\n\n');
    // Then text on the last of them, and an edit in the note.
    await api.as('Ben', () => api.batchUpdate(docId, [{ insertText: { location: { index: api.text(docId).length }, text: 'Three.' } }]));
    t = await settle(t.replace('One.', 'One more.'), api);
    assert.equal(bodyOf(t), 'One more.\n\nTwo.\n\nThree.\n');
    assert.equal(api.text(docId), 'One more.\n\nTwo.\n\nThree.\n');
});

test('suggested paragraphs of the Doc are paragraphs in the note; accepted or rejected on either side', async () => {
    for (const how of ['accept in the note', 'reject in the note', 'accept in the Doc', 'reject in the Doc']) {
        const { api, docId, text } = await setup('One.\n\nTwo.\n');
        await insertAfter(api, docId, 'One.', ' more\n\nNew one.\nNew two.', SUGGEST);
        let t = await settle(text, api);
        const [id, entry] = Object.entries(Review.readData(t).data.suggestions)[0];
        assert.equal(bodyOf(t), `One.{++ more++}{#${id}}\n\n{++New one.++}{#${id}}\n\n{++New two.++}{#${id}}\n\nTwo.\n`);
        const type = how.split(' ')[0];
        if (how.endsWith('note')) t = Review.apply(t, { type, id });
        else await api.batchUpdate(docId, [{ [`${type}Suggestion`]: { suggestionId: entry.google[0] } }]);
        t = await settle(t, api);
        const want = type === 'accept' ? ['One. more', 'New one.', 'New two.', 'Two.'] : ['One.', 'Two.'];
        assert.deepEqual(bodyOf(t).split('\n').filter(Boolean), want, how);
        assert.deepEqual(api.text(docId).split('\n').filter(Boolean), want, how);
    }
});

test('a suggested paragraph of the note is a suggested paragraph in the Doc', async () => {
    const { api, docId, text } = await setup('One.\n\nTwo.\n');
    const { body, data } = Review.split(text);
    const t = await settle(Review.join(body.replace('One.\n', 'One.\n\n{++Mine++}{#s1}\n'), { ...data, suggestions: { s1: { author: 'Me', time: opts.now() } } }), api);
    assert.equal(api.text(docId), 'One.\nMine\nTwo.\n');
    assert.equal(api.committedText(docId), 'One.\nTwo.\n', 'no blank line is left behind');
    // Text typed at the end of the line above, on either side, stays on that line.
    await insertAfter(api, docId, 'One.', ' Doc');
    let t2 = await settle(t, api);
    assert.equal(bodyOf(t2), 'One. Doc\n\n{++Mine++}{#s1}\n\nTwo.\n');
    t2 = await settle(t2.replace('One. Doc', 'One. Doc note'), api);
    assert.equal(api.text(docId), 'One. Doc note\nMine\nTwo.\n');
    // Accepted, it gets the formatting it has in the note.
    await settle(Review.apply(t2, { type: 'accept', id: 's1' }), api);
    assert.equal(api.text(docId), 'One. Doc note\nMine\nTwo.\n');
});

test('suggesting in Marknote, then suggesting and editing in the Doc, line by line', async () => {
    const { api, docId, text } = await setup('Start.\n');
    const { body, data } = Review.split(text);
    let t = await settle(Review.join(`${body}\n{++suggest mode on marknote++}{#s1}\n`, { ...data, suggestions: { s1: { author: 'Me', time: opts.now() } } }), api);
    await insertAfter(api, docId, 'marknote', '\n\nNow suggesting in google doc', SUGGEST);
    t = await settle(t, api);
    await insertAfter(api, docId, 'in google doc', '\n\nNow editing in google doc');
    t = await settle(t, api);
    assert.deepEqual(Review.split(t).body.replace(/\{#\w+\}/g, '').split('\n').filter(Boolean),
        ['Start.', '{++suggest mode on marknote++}', '{++Now suggesting in google doc++}', 'Now editing in google doc']);
});

test('a suggestion the note already had with a space gets its paragraph break', async () => {
    const { api, docId, text } = await setup('One.\n');
    await insertAfter(api, docId, 'One.', '\nNew.', SUGGEST);
    const t = await settle(text, api);
    const id = Object.keys(Review.readData(t).data.suggestions)[0];
    const { data } = Review.split(t);
    const old = Review.join(`One.{++ New.++}{#${id}}\n`, { ...data, suggestions: { [id]: { ...data.suggestions[id], sig: '[[" New."],0]' } } });
    assert.equal(bodyOf(await settle(old, api)), `One.\n\n{++New.++}{#${id}}\n`);
});

test('random paragraphs, blank lines and suggestions on both sides converge', async () => {
    for (let round = FROM; round < FROM + ROUNDS; ++round) {
        let seed = round + 1; // mulberry32
        const rnd = (n) => {
            let x = (seed = (seed + 0x6d2b79f5) | 0);
            x = Math.imul(x ^ (x >>> 15), x | 1);
            x ^= x + Math.imul(x ^ (x >>> 7), x | 61);
            return ((x ^ (x >>> 14)) >>> 0) % n;
        };
        const { api, docId, text } = await setup('# Top\n\nAlpha beta.\n\n- item\n- other\n\nOmega.\n');
        let t = text;
        for (let i = 0; i < 6; ++i) {
            const word = `w${round}x${i}`;
            if (rnd(3)) {
                const bit = ['\n', `\n${word}`, `\n\n${word}`, `${word}\n`, ` ${word}`, `\n${word}\n${word}b`][rnd(6)];
                // Not inside or against a word (words are merged whole) or a suggestion, and no break in front of one on its line; a space not at the start of a paragraph (Markdown drops it).
                const doc = readDoc(await api.get(docId));
                // Plain text not right beside a suggestion either: which side of it the text is on cannot be told.
                const suggest = Boolean(rnd(2));
                const spots = [...doc.text].map((_, k) => k).filter((k) => ![(doc.text[k - 1] ?? '') + doc.text[k], (doc.text[k - 1] ?? '') + bit[0], bit.at(-1) + doc.text[k]].some((x) => /^\w\w$/.test(x)) && !(doc.ins[k] && doc.ins[k - 1]) && !(doc.ins[k] && doc.text[k] !== '\n' && doc.text[k - 1] !== '\n' && bit.includes('\n')) && (suggest || !(doc.ins[k] || doc.ins[k - 1]))
                    && !(bit[0] === ' ' && (!k || doc.text[k - 1] === '\n' || doc.ins[k - 1])));
                await api.batchUpdate(docId, [{ insertText: { location: { index: doc.idx[spots[rnd(spots.length)] ?? doc.idx.length - 1] }, text: bit } }], suggest ? SUGGEST : {});
            } else {
                const { body, data } = Review.split(t);
                const lines = body.split('\n');
                const at = lines.reduce((a, l, k) => (l && !l.includes('{') ? [...a, k] : a), []);
                const k = at[rnd(at.length)];
                if (k === undefined) continue;
                if (rnd(2)) {
                    lines.splice(k + 1, 0, '', `{++${word}++}{#s${word}}`, '');
                    data.suggestions = { ...data.suggestions, [`s${word}`]: { author: 'Me', time: opts.now() } };
                } else {
                    lines[k] += ` ${word}`;
                }
                t = Review.join(lines.join('\n'), data);
            }
            if (rnd(2)) t = (await syncNote(t, api, opts)).text;
        }
        try {
            t = await settle(t, api, 5);
        } catch (e) {
            throw new Error(`round ${round}: ${e.message}\n${JSON.stringify(bodyOf(t))}\n${JSON.stringify(api.text(docId))}`);
        }
        // Nothing lost or doubled, suggestions included, and the same paragraphs without them.
        const seen = (x) => (x.match(/w\d+x\d+/g) ?? []).sort().join(' ');
        assert.equal(seen(project(bodyOf(t)).text), seen(api.text(docId)), `round ${round}`);
        assert.equal(committed(project(bodyOf(t))).text, api.committedText(docId).replace(/^\s*\n/gm, ''), `round ${round}`);
    }
});

test('recorded cases, shared with the desktop app', async () => {
    for (const file of ['gdocs.json', 'gdocs-callouts.json', 'gdocs-colors.json']) {
        const cases = JSON.parse(readFileSync(new URL(`../../src/autotests/data/${file}`, import.meta.url)));
        for (const [i, c] of cases.entries()) {
            let n = 0;
            await replay(c, ({ sync }, note, doc) => assert.deepEqual([note, doc], sync, `${file}, case ${i}, sync ${++n}`));
        }
    }
});

test('colors stay in the note, and their tags are never in the Doc', async () => {
    for (let round = 101; round <= 160; ++round) {
        const { end } = await textCase(round, COLORED);
        assert.doesNotMatch(end.doc, /[<>]|span/, `round ${round}`);
        assert.doesNotMatch(withoutColors(end.note), /<\/?span/, `round ${round}`);
    }
});

test('replacing all of a colored text in the Doc, and a line break in one', async () => {
    const { api, docId, text } = await setup('a <span style="color:red">red</span> b <span style="color:blue">one two</span> c\n');
    await api.as('Ben', () => api.batchUpdate(docId, [
        { insertText: { location: { index: api.indexOf(docId, ' two') }, text: '\n' } },
        { deleteContentRange: { range: { startIndex: 3, endIndex: 6 } } },
        { insertText: { location: { index: 3 }, text: 'new' } },
    ]));
    const t = await settle(text, api);
    assert.equal(bodyOf(t), 'a new b <span style="color:blue">one</span>\n\n<span style="color:blue"> two</span> c\n');
    assert.equal(api.text(docId), 'a new b one\n two c\n');
});

test('a paragraph typed under a heading or a title in the Doc is not one with the text below it', async () => {
    for (const [note, after] of [
        ['## Head\ntext\n', '## Head\n\nnew\n\ntext\n'],
        ['> [!toggle]- Head\n> text\n', '> [!toggle]- Head\n>\n> new\n>\n> text\n'],
    ]) {
        const { api, docId, text } = await setup(note);
        await api.as('Ben', () => api.batchUpdate(docId, [{ insertText: { location: { index: 5 }, text: '\nnew' } }]));
        const t = await settle(text, api);
        assert.equal(bodyOf(t), after);
        assert.equal(api.text(docId), 'Head\nnew\ntext\n');
    }
});

test('one person replacing a word in the Doc: both parts in the note, in either order', async () => {
    for (const before of [true, false]) {
        const { api, docId, text } = await setup('On Friday then.\n');
        const at = api.indexOf(docId, 'Friday');
        await api.as('Ben', () => api.batchUpdate(docId, [
            { deleteContentRange: { range: { startIndex: at, endIndex: at + 6 } } },
            { insertText: { location: { index: before ? at : at + 6 }, text: 'Monday' } },
        ], SUGGEST));
        const t = await settle(text, api);
        assert.equal(numbered(bodyOf(t)), before ? 'On {++Monday++}{#1}{--Friday--}{#1} then.\n' : 'On {--Friday--}{#1}{++Monday++}{#1} then.\n');
    }
});

test('two suggestions Google makes one are one in the note', async () => {
    const { api, docId, text } = await setup('Start.\n');
    let t = text;
    for (const n of [1, 2]) {
        const { body, data } = Review.split(t);
        t = await settle(Review.join(`${body}\n{++Line ${n}++}{#s${n}}\n`, { ...data, suggestions: { ...data.suggestions, [`s${n}`]: { author: 'Me', time: opts.now() } } }), api);
    }
    assert.equal(bodyOf(t), 'Start.\n\n{++Line 1++}{#s1}\n\n{++Line 2++}{#s1}\n');
    assert.deepEqual(Object.keys(Review.readData(t).data.suggestions), ['s1']);
    assert.equal(api.text(docId), 'Start.\nLine 1\nLine 2\n');
});

test('a sync refused at any call loses and doubles nothing', async () => {
    const note = '# Plan\n\nOne.\n\nTwo.\n';
    for (let refused = 1; refused < 40; ++refused) {
        const { api, docId, text } = await setup(note);
        await insertAfter(api, docId, 'Two.', '\nBen.', SUGGEST);
        // The note: new text (with formatting), a suggestion, and a comment with a reply.
        const { body, data } = Review.split(text);
        let t = Review.join(body.replace('One.', 'One. **Hello**\n\n## New\n\n{++Mine++}{#s1}'), { ...data, suggestions: { s1: { author: 'Me', time: opts.now() } } });
        const at = t.indexOf('Two.');
        t = Review.apply(t, { type: 'comment', from: at, to: at + 4, id: 'c1', author: 'Me', time: opts.now(), text: 'First?' });
        t = Review.apply(t, { type: 'reply', id: 'c1', author: 'Me', time: opts.now(), text: 'Second.' });
        let n = 0;
        const real = { get: api.get.bind(api), batchUpdate: api.batchUpdate.bind(api) };
        const limited = Object.fromEntries(Object.entries(real).map(([k, f]) => [k, async (...a) => {
            if (++n === refused) throw Object.assign(new Error('Google Docs: Quota exceeded'), { status: 429 });
            return f(...a);
        }]));
        const r = await syncNote(t, limited, opts).catch((error) => ({ text: t, error }));
        if (n < refused) {
            assert.ok(refused > 8, 'several calls were refused in turn');
            return;
        }
        assert.equal(r.error?.status, 429);
        // Typed on, then synced again.
        t = await settle(r.text.replace('**Hello**', '**Hello** world'), api);
        assert.equal(numbered(bodyOf(t)), '# Plan\n\nOne. **Hello** world\n\n## New\n\n{++Mine++}{#1}\n\n{==Two.==}{#2}\n\n{++Ben.++}{#3}\n', `call ${refused}`);
        assert.equal(api.text(docId), 'Plan\nOne. Hello world\nNew\nMine\nTwo.\nBen.\n', `call ${refused}`);
        const doc = await api.get(docId);
        assert.deepEqual(doc.comments.map((c) => [c.headPost.content, ...(c.replies ?? []).map((x) => x.content)]), [['First?', 'Second.']], `call ${refused}`);
        const heading = doc.tabs[0].documentTab.body.content.find((c) => c.paragraph?.elements[0].textRun.content.startsWith('New'));
        assert.equal(heading.paragraph.paragraphStyle.namedStyleType, 'HEADING_2', `formatted after call ${refused}`);
    }
    assert.fail('never got through a whole sync');
});

test('text sent by a sync whose result was lost is not taken for the Doc\'s, typed on or not', async () => {
    const { api, docId, text } = await setup('One.\n');
    const typed = text.replace('One.', 'One. Hello');
    await syncNote(typed, api, opts); // the editor closed: its result is gone
    const t = await settle(typed.replace('One. Hello', 'One. Hello world'), api);
    assert.equal(bodyOf(t), 'One. Hello world\n');
    assert.equal(api.text(docId), 'One. Hello world\n');
});
