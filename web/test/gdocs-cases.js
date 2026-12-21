// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Sequences of edits and syncs that both apps replay with the same results
// (src/autotests/data/gdocs.json). `node test/gdocs-cases.js > ../src/autotests/data/gdocs.json`
// records them again after a deliberate change of the sync.
//
// A case is {note, steps}. Steps: {doc: [index, text], suggest} types in the
// Doc; {line, append} and {line, suggest} edit the note (a line of its body);
// {accept|reject: n} resolves the note's n-th suggestion in the note;
// {sync: [note, doc]} syncs and gives both sides (ids numbered as they come).

import { pathToFileURL } from 'node:url';
import { FakeDocs } from '../src/gdocs/fakedocs.js';
import { publish, syncNote, linkOf } from '../src/gdocs/sync.js';
import * as Review from '../src/review.js';

const now = () => '2026-11-30T12:00:00Z';

/** Marker ids numbered by first appearance. */
export function numbered(body) {
    const ids = [];
    return body.replace(/\{#([\w-]+)\}/g, (_, id) => {
        if (!ids.includes(id)) ids.push(id);
        return `{#${ids.indexOf(id) + 1}}`;
    });
}

/** Runs a case; calls onSync(step, note, doc) at each sync, and returns {note, doc} as they are at the end. */
export async function replay({ note, steps }, onSync, api = new FakeDocs()) {
    let text = (await publish(note, 'Case', api, { now })).text;
    const { docId } = linkOf(text);
    let n = 0;
    for (const step of steps) {
        const { body, data } = Review.split(text);
        const lines = body.split('\n');
        if (step.doc) {
            await api.as('Ben', () => api.batchUpdate(docId, [{ insertText: { location: { index: step.doc[0] }, text: step.doc[1] } }], step.suggest ? { writeMode: 'SUGGEST' } : {}));
        } else if (step.append !== undefined) {
            lines[step.line] += step.append;
            text = Review.join(lines.join('\n'), data);
        } else if (step.suggest !== undefined) {
            const id = `mine${++n}`;
            lines.splice(step.line + 1, 0, '', `{++${step.suggest}++}{#${id}}`, '');
            text = Review.join(lines.join('\n'), { ...data, suggestions: { ...data.suggestions, [id]: { author: 'Me', time: now() } } });
        } else if (step.accept !== undefined || step.reject !== undefined) {
            const ids = [...new Set([...body.matchAll(/\{#([\w-]+)\}/g)].map((m) => m[1]))];
            const type = step.accept !== undefined ? 'accept' : 'reject';
            text = Review.apply(text, { type, id: ids[step[type]] }) ?? text;
        } else {
            text = (await syncNote(text, api, { now })).text;
            onSync(step, numbered(Review.split(text).body), await api.text(docId));
        }
    }
    return { note: Review.split(text).body, doc: await api.text(docId) };
}

async function record() {
    const cases = [];
    for (let round = 1; round <= 60; ++round) {
        let seed = round * 7919;
        const rnd = (n) => {
            let x = (seed = (seed + 0x6d2b79f5) | 0);
            x = Math.imul(x ^ (x >>> 15), x | 1);
            x ^= x + Math.imul(x ^ (x >>> 7), x | 61);
            return ((x ^ (x >>> 14)) >>> 0) % n;
        };
        const c = { note: '# Top\n\nAlpha beta.\n\n- item\n- other\n\nOmega.\n', steps: [] };
        let state = { note: c.note, doc: 'Top\nAlpha beta.\nitem\nother\nOmega.\n' };
        const again = async () => (state = await replay(c, (step, note, doc) => (step.sync = [note, doc])));
        for (let i = 0; i < 7; ++i) {
            const w = `w${i}`;
            const kind = rnd(10);
            if (kind < 6) {
                const bit = ['\n', `\n${w}`, `\n\n${w}`, `${w}\n`, ` ${w}`, `\n${w}\n${w}b`][rnd(6)];
                const at = 1 + rnd(state.doc.length);
                c.steps.push(rnd(2) ? { doc: [at, bit], suggest: true } : { doc: [at, bit] });
            } else if (kind < 9) {
                const at = state.note.split('\n').reduce((a, l, k) => (l && !l.includes('{') ? [...a, k] : a), []);
                c.steps.push(rnd(2) ? { line: at[rnd(at.length)], append: ` ${w}` } : { line: at[rnd(at.length)], suggest: w });
            } else {
                c.steps.push(rnd(2) ? { accept: 0 } : { reject: 0 });
            }
            if (rnd(2)) c.steps.push({ sync: [] });
            await again();
        }
        for (let i = 0; i < 2; ++i) {
            c.steps.push({ sync: [] });
        }
        await again();
        cases.push(c);
    }
    console.log(`[\n${cases.map((c) => JSON.stringify(c)).join(',\n')}\n]`);
}

if (import.meta.url === pathToFileURL(process.argv[1] ?? '').href) await record();
