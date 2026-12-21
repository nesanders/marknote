// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Runs the Google Docs sync against the real API, with a throwaway Google
// account (docs/gdocs.md, "Testing against Google"). Not part of `npm test`.
//
//   NODE_USE_ENV_PROXY=1 node test/live-gdocs.mjs            the real API
//   node test/live-gdocs.mjs --fake                          the same steps on the fake
//   … --record <file>   also writes every request and response (no headers, no tokens)
//
// It reads MARKNOTE_TEST_GOOGLE_CLIENT_ID, …_CLIENT_SECRET and …_REFRESH_TOKEN,
// never prints them, refuses a sign-in with more access than drive.file, and
// deletes the Docs it made.

import { writeFileSync } from 'node:fs';
import { DocsApi } from '../src/gdocs/docsapi.js';
import { FakeDocs } from '../src/gdocs/fakedocs.js';
import { publish, syncNote, linkOf } from '../src/gdocs/sync.js';
import * as Review from '../src/review.js';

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
const log = [];
const timed = (name) => async (...args) => {
    const t = performance.now();
    const entry = { call: name, args: structuredClone(args) };
    log.push(entry);
    try {
        entry.response = structuredClone(await real[name](...args));
        return entry.response;
    } catch (e) {
        entry.error = { status: e.status, message: e.message };
        throw e;
    } finally {
        entry.ms = Math.round(performance.now() - t);
    }
};
const api = { create: timed('create'), get: timed('get'), batchUpdate: timed('batchUpdate') };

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
async function start(note) {
    const r = await publish(note, 'Marknote live test (safe to delete)', api);
    made.push(linkOf(r.text).docId);
    return { text: r.text, docId: linkOf(r.text).docId };
}
async function step(name, run) {
    const from = log.length;
    const t = performance.now();
    try {
        await run();
        console.log(`ok      ${name}`);
    } catch (e) {
        ++failed;
        console.log(`FAILED  ${name}\n        ${e.message.replaceAll('\n', '\n        ')}`);
    }
    console.log(`        ${log.length - from} calls, ${Math.round(performance.now() - t)} ms`);
}
function same(got, want, what) {
    const [g, w] = [got, want].map((x) => JSON.stringify(x));
    if (g !== w) throw new Error(`${what}\ngot:  ${g}\nwant: ${w}`);
}

const NOTE = '# Plan\n\nFirst paragraph.\n\n- one\n- two\n\nLast paragraph.\n';

try {
    await step('publishing, then syncing again, changes nothing', async () => {
        const { text } = await start(NOTE);
        same(bodyOf(text), NOTE, 'the note after publishing');
        const r = await syncNote(text, api);
        same([r.status, r.noteChanged, r.docChanged], ['synced', false, false], '[status, note changed, Doc changed]');
    });
    await step('typing in the note reaches the Doc once', async () => {
        let { text, docId } = await start(NOTE);
        for (const typed of ['Hello', 'Hello world', 'Hello world again']) {
            const { body, data } = Review.split(text);
            text = (await syncNote(Review.join(body.replace(/First paragraph\..*/, `First paragraph. ${typed}`), data), api)).text;
        }
        same((await paragraphs(docId))[1], 'First paragraph. Hello world again', 'the paragraph in the Doc');
    });
    await step('new paragraphs typed in the Doc stay separate in the note', async () => {
        const { text, docId } = await start(NOTE);
        await api.batchUpdate(docId, [{ insertText: { location: { index: await endOf(docId) }, text: '\nFrom the Doc.\nAnd another.' } }]);
        const r = await syncNote(text, api);
        same(bodyOf(r.text), `${NOTE}\nFrom the Doc.\n\nAnd another.\n`, 'the note');
    });
    await step('a paragraph suggested in the Doc stays separate in the note', async () => {
        const { text, docId } = await start(NOTE);
        await api.batchUpdate(docId, [{ insertText: { location: { index: await endOf(docId) }, text: '\nSuggested one.\nSuggested two.' } }], { writeMode: 'SUGGEST' });
        const r = await syncNote(text, api);
        const line = (t) => bodyOf(r.text).split('\n').findIndex((l) => l.includes(t));
        const at = [line('Last paragraph.'), line('Suggested one.'), line('Suggested two.')];
        if (at.includes(-1) || new Set(at).size !== 3) throw new Error(`they share a line in the note:\n${bodyOf(r.text).trimEnd().split('\n').pop()}`);
    });
} finally {
    if (recordTo) writeFileSync(recordTo, JSON.stringify(log, null, 1));
    for (const id of fake ? [] : made) {
        const res = await fetch(`https://www.googleapis.com/drive/v3/files/${encodeURIComponent(id)}`, { method: 'DELETE', headers: { Authorization: `Bearer ${token}` } });
        if (!res.ok) console.log(`Could not delete a test Doc (${res.status}): enable the Google Drive API, or delete it by hand.`);
    }
}
const ms = log.map((l) => l.ms).sort((a, b) => a - b);
console.log(`\n${failed ? `${failed} failed` : 'All passed'}. ${log.length} calls, median ${ms[ms.length >> 1]} ms, slowest ${ms.at(-1)} ms.`);
process.exitCode = failed ? 1 : 0;
