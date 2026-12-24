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
//
// `node test/gdocs-cases.js callouts > ../src/autotests/data/gdocs-callouts.json`
// records those with callouts and toggles (docs/callouts.md).
//
// `node test/gdocs-cases.js colors > ../src/autotests/data/gdocs-colors.json`
// records those with colored text (docs/colors.md), and one with suggestions in a comment.
//
// `node test/gdocs-cases.js pictures > ../src/autotests/data/gdocs-pictures.json`
// records those with pictures ({pictures: true, …}; sync has the note's pictures
// as its third part). Their steps: {drop: line} deletes a line of the note,
// {file: [src, sum]} changes a picture's file; in the Doc, {picture: [index, src]}
// adds one of someone else's, {cut: [from, to], suggest} deletes text,
// {move: [n, text]} cuts the n-th picture and pastes it before a text, {copy: [n, index]}
// copies it, {wrap: n} wraps text around it.

import { pathToFileURL } from 'node:url';
import { project } from '../src/gdocs/project.js';
import { FakeDocs } from '../src/gdocs/fakedocs.js';
import { publish, syncNote, linkOf } from '../src/gdocs/sync.js';
import * as Review from '../src/review.js';

const now = () => '2026-11-30T12:00:00Z';

/**
 * Pictures for a sync on the fake Docs API. Every "*.png" is a file, with its
 * name for a checksum unless `files` has another; its shape follows from its name.
 */
export function fakePictures(api, { bad = [], missing = [], stale = [], unreadable = [] } = {}) {
    const files = new Map();
    const gone = new Set(missing);
    const refused = new Set();
    const uploads = [];
    const received = [];
    const closed = new Set();
    const inDoc = (docId, id) => api.images.get(api.docs.get(docId).objects[id].uri).src;
    return {
        files,
        received,
        unreadable: (docId, id) => closed.has(id),
        same: (docId, json, id, src) => inDoc(docId, id) === src,
        receive: async (docId, json, ids, known) => {
            const out = new Map();
            const seen = new Map(known.map((id) => [inDoc(docId, id), id]).reverse());
            for (const id of ids) {
                const src = inDoc(docId, id);
                if (unreadable.includes(src)) closed.add(id);
                else if (seen.has(src)) out.set(id, { same: seen.get(src) });
                else {
                    seen.set(src, id);
                    received.push(src);
                    out.set(id, { src, md5: files.get(src) ?? src });
                }
            }
            return out;
        },
        missing: gone,
        uploads,
        info: (src) => (gone.has(src) || refused.has(src) || (files.has(src) && files.get(src) === undefined) ? null : { md5: files.get(src) ?? src }),
        refused: (src) => refused.add(src),
        upload: async (srcs) => {
            const out = new Map();
            for (const src of srcs) {
                if (refused.has(src)) continue;
                uploads.push(src);
                if (bad.includes(src)) refused.add(src);
                else out.set(src, { uri: stale.includes(src) ? 'https://pics.example/stale' : api.addImage(`https://pics.example/${uploads.length}`, src, 40 + 20 * src.length, 60), width: 40 + 20 * src.length, height: 60 });
            }
            return out;
        },
    };
}

/** The Doc's text, with its pictures as <file>. */
export function described(api, docId) {
    const d = api.docs.get(docId);
    return d.chars.map((c) => (c.object ? `<${api.images.get(d.objects[c.object].uri).src}>` : c.ch)).join('');
}

/** Marker ids numbered by first appearance. */
export function numbered(body) {
    const ids = [];
    return body.replace(/\{#([\w-]+)\}/g, (_, id) => {
        if (!ids.includes(id)) ids.push(id);
        return `{#${ids.indexOf(id) + 1}}`;
    });
}

/** Runs a case; calls onSync(step, note, doc) at each sync, and returns {note, doc} as they are at the end. */
export async function replay({ note, steps, pictures: withPictures }, onSync, api = new FakeDocs()) {
    const pictures = withPictures ? fakePictures(api) : undefined;
    let text = (await publish(note, 'Case', api, { now, pictures })).text;
    const { docId } = linkOf(text);
    const doc = async () => (pictures ? described(api, docId) : api.text(docId));
    const inDoc = (request, suggest) => api.as('Ben', () => api.batchUpdate(docId, [request], suggest ? { writeMode: 'SUGGEST' } : {}));
    let n = 0;
    for (const step of steps) {
        const { body, data } = Review.split(text);
        const lines = body.split('\n');
        if (step.doc) {
            await api.as('Ben', () => api.batchUpdate(docId, [{ insertText: { location: { index: step.doc[0] }, text: step.doc[1] } }], step.suggest ? { writeMode: 'SUGGEST' } : {}));
        } else if (step.picture) {
            const [index, src] = step.picture;
            await inDoc({ insertInlineImage: { location: { index }, uri: api.addImage(`https://pics.example/ben/${src}`, src, 100, 100) } });
        } else if (step.cut) {
            await inDoc({ deleteContentRange: { range: { startIndex: step.cut[0], endIndex: step.cut[1] } } }, step.suggest);
        } else if (step.move) {
            api.movePicture(docId, api.pictures(docId)[step.move[0]], step.move[1]);
        } else if (step.copy) {
            api.copyPicture(docId, api.pictures(docId)[step.copy[0]], step.copy[1]);
        } else if (step.wrap !== undefined) {
            api.wrapText(docId, api.pictures(docId)[step.wrap]);
        } else if (step.file) {
            pictures.files.set(...step.file);
        } else if (step.drop !== undefined) {
            lines.splice(step.drop, 1);
            text = Review.join(lines.join('\n'), data);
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
            text = (await syncNote(text, api, { now, pictures })).text;
            onSync(step, numbered(Review.split(text).body), await doc(), ...(pictures ? [Object.values(linkOf(text).images ?? {}).map((e) => e.src).join(' ')] : []));
        }
    }
    return { note: Review.split(text).body, doc: await doc(), raw: api.text(docId), text, api, docId };
}

/** Random numbers below n, the same for the same seed. */
export function random(seed) {
    return (n) => {
        let x = (seed = (seed + 0x6d2b79f5) | 0);
        x = Math.imul(x ^ (x >>> 15), x | 1);
        x ^= x + Math.imul(x ^ (x >>> 7), x | 61);
        return ((x ^ (x >>> 14)) >>> 0) % n;
    };
}

/** A random case with pictures: steps on both sides, then three syncs. */
export async function pictureCase(seed, length = 8) {
    const rnd = random(seed * 104729);
    const table = rnd(2) ? '| What | Look |\n| --- | --- |\n| x | ![](dddd.png) |\n\n' : '';
    // (Every other one with widths and captions, docs/images.md.)
    const [b, c3] = seed % 2 ? ['![b](bb.png)', '![](ccc.png)'] : ['![b|300](bb.png "A (b) \\"caption\\"")', '![|120](ccc.png "One")'];
    const c = { pictures: true, note: `# Top\n\nAlpha ![](a.png) beta.\n\n- item\n- ${b}\n\n${table}${c3}\n\nOmega.\n`, steps: [] };
    const srcs = ['a.png', 'bb.png', 'ccc.png', 'dddd.png', 'eeeee.png'];
    let state = await replay(c, () => {});
    let ben = 0;
    for (let i = 0; i < length; ++i) {
        const w = `w${i}`;
        const at = 1 + rnd(state.raw.length);
        const lines = state.note.split('\n').reduce((a, l, k) => (l && !l.includes('{') ? [...a, k] : a), []);
        const line = lines[rnd(lines.length)];
        const src = srcs[rnd(srcs.length)];
        const shown = state.api.pictures(state.docId).length;
        const had = c.steps.length;
        const kind = rnd(15);
        if (kind < 3) c.steps.push({ doc: [at, [` ${w}`, `\n${w}`, `${w}\n`][rnd(3)]], ...(rnd(3) ? {} : { suggest: true }) });
        else if (kind < 5) c.steps.push({ line, append: ` ![${rnd(2) ? w : ''}](${src})` });
        else if (kind < 6) c.steps.push({ line, append: ` ${w}` });
        else if (kind < 7) c.steps.push({ line, suggest: rnd(2) ? `${w} ![](${src})` : `![](${src})` });
        else if (kind < 8) c.steps.push(line ? { drop: line } : { line, append: ` ${w}` });
        else if (kind < 9) c.steps.push({ picture: [at, `ben${++ben}.png`] });
        else if (kind < 10 && shown) {
            const i = [...state.raw].reduce((a, ch, k) => (ch === '\ufffc' ? [...a, k + 1] : a), [])[rnd(shown)];
            c.steps.push({ cut: [i, i + 1], ...(rnd(2) ? { suggest: true } : {}) });
        } else if (kind < 11 && shown) c.steps.push({ move: [rnd(shown), ['Top', 'Omega', 'Alpha'][rnd(3)]] });
        else if (kind < 12 && shown) c.steps.push({ wrap: rnd(shown) });
        else if (kind < 13) c.steps.push({ file: [src, `${src} ${w}`] });
        else if (kind < 14 && shown) c.steps.push({ copy: [rnd(shown), at] });
        else c.steps.push(rnd(2) ? { accept: 0 } : { reject: 0 });
        if (rnd(2)) c.steps.push({ sync: [] });
        try {
            state = await replay(c, () => {});
        } catch (e) {
            if (!/not in the document|Cannot read properties of undefined \(reading '(chars|positioned|para)'\)/.test(e.message)) throw Object.assign(e, { message: `${e.message}\n${JSON.stringify(c)}` });
            c.steps.length = had; // (its place is gone)
        }
    }
    for (let i = 0; i < 3; ++i) c.steps.push({ sync: [] });
    const end = await replay(c, (step, ...sides) => (step.sync = sides));
    return { c, end };
}

async function record() {
    const cases = [];
    if (process.argv[2] === 'pictures') {
        for (let seed = 1; seed <= 60; ++seed) cases.push((await pictureCase(seed)).c);
        console.log(`[\n${cases.map((c) => JSON.stringify(c)).join(',\n')}\n]`);
        return;
    }
    const boxed = ['callouts', 'colors'].includes(process.argv[2]);
    const note = boxed ? (process.argv[2] === 'colors' ? COLORED : CALLOUTS) : '# Top\n\nAlpha beta.\n\n- item\n- other\n\nOmega.\n';
    for (let round = 1; round <= (boxed ? 40 : 60); ++round) cases.push((await textCase(round, note)).c);
    if (process.argv[2] === 'colors') {
        // A suggestion in the text a comment is on.
        const c = { note: 'One {==two {++new++}{#s1} three {--old--}{#s2}==}{#c1} four.\n', steps: [{ sync: [] }, { doc: [5, 'x'] }, { sync: [] }, { accept: 0 }, { sync: [] }] };
        await replay(c, (step, note, doc) => (step.sync = [note, doc]));
        cases.push(c);
    }
    console.log(`[\n${cases.map((c) => JSON.stringify(c)).join(',\n')}\n]`);
}

const CALLOUTS = '# Top\n\nAlpha beta.\n\n> [!NOTE]\n> Boxed text.\n>\n> - item\n> - other\n\n> [!toggle]- Title\n> Folded.\n>\n> > [!TIP] Inner\n> > deep\n\nOmega.\n';

const RED = '<span style="color:red">';
const MARKED = '<span style="background-color:yellow">';
export const COLORED = `# Top ${RED}red</span>\n\nAlpha ${RED}beta gamma</span> delta **bold ${MARKED}and marked</span>**.\n\n- ${RED}all of it</span>\n- item\n\n| a | ${MARKED}b</span> |\n| - | - |\n| c | d |\n\nOmega.\n`;

/** A random case: typing on both sides and suggestions, with syncs. */
export async function textCase(round, note = CALLOUTS) {
    const rnd = random(round * 7919);
    const c = { note, steps: [] };
    let state = { note: c.note, doc: project(note).text };
    const again = async () => (state = await replay(c, (step, noteNow, doc) => (step.sync = [noteNow, doc])));
    {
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
    }
    return { c, end: state };
}

if (import.meta.url === pathToFileURL(process.argv[1] ?? '').href) await record();
