// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { apply, copyText, parseMarks, overview, renderHtml, split, join, newId, now, suggestEdit, lineBreakAt, directEdit } from '../src/review.js';
import { renderUnsafeForTests } from '../src/markdown.js';

const fixtures = JSON.parse(readFileSync(new URL('../../src/autotests/data/review.json', import.meta.url), 'utf8'));

for (const c of fixtures.cases) {
    test(`shared: ${c.name}`, () => assert.equal(apply(c.input, c.op), c.expected));
}

for (const c of fixtures.edits) {
    test(`shared suggesting: ${c.name}`, () => assert.deepEqual(suggestEdit(c.input, c.from, c.to, c.insert, c.opts), c.expected));
}

for (const c of fixtures.breaks) {
    test(`shared line breaks: ${c.name}`, () => assert.deepEqual(lineBreakAt(c.body, c.pos), c.expected));
}

for (const c of fixtures.direct) {
    test(`shared direct edits: ${c.name}`, () => assert.deepEqual(directEdit(c.input, c.from, c.to, c.insert, c.dir), c.expected));
}

for (const c of fixtures.marks) {
    test(`shared marks: ${c.name}`, () => {
        const got = parseMarks(c.input).map(({ type, id, start, end, from, to, parentStart }) => ({ type, id, start, end, from, to, ...(parentStart !== undefined ? { parentStart } : {}) }));
        assert.deepEqual(got, c.marks);
    });
}

test('split and join round-trip, and leave notes without data alone', () => {
    const t = 'Hello\n\n<!-- marknote-review {"comments":{"c1":{"posts":[],"quote":"x","status":"open"}}} -->\n';
    const { body, data } = split(t);
    assert.equal(body, 'Hello\n');
    assert.equal(join(body, data), t);
    assert.equal(join('Plain\n\n\n', {}), 'Plain\n\n\n');
});

test('overview lists threads in note order, orphans last', () => {
    const t = 'a {++x++}{#s1} {==b==}{#c1} {--y--}{#s2}{++z++}{#s2}\n\n<!-- marknote-review '
        + '{"comments":{"c0":{"posts":[{"author":"A","text":"gone","time":"t"}],"quote":"old","status":"resolved"},"c1":{"posts":[],"quote":"b","status":"open"}},"suggestions":{"s1":{"author":"Ann","time":"t"}}} -->\n';
    const o = overview(t);
    assert.deepEqual(o.comments.map((c) => [c.ref, c.anchored, c.status]), [['c1', true, 'open'], ['c0', false, 'resolved']]);
    assert.deepEqual(o.suggestions.map((s) => [s.ref, s.author, s.deleted, s.inserted]), [['s1', 'Ann', '', 'x'], ['s2', '', 'y', 'z']]);
});

test('copyText leaves out half of a marker or of a color', () => {
    const t = 'a <span style="color:red">bc</span> {++d++}{#s1} e';
    assert.equal(copyText(t, 27, t.length), 'c {++d++}{#s1} e');
    assert.equal(copyText(t, 0, 27), 'a b');
    assert.equal(copyText(t, 0, 40), t.slice(0, 35) + ' d');
    assert.equal(copyText(t, 2, 35), t.slice(2, 35));
});

test('renderHtml turns markers into elements, skipping code and strays', () => {
    const data = { comments: { c1: { status: 'resolved' } } };
    assert.equal(renderHtml('<p>a {++b++}{#s1} {==c==}{#c1} <code>{++d++}</code> e ++} {--f</p><p>g--}</p>', data),
        '<p>a <ins class="rv-ins" data-rv="s1">b</ins> <mark class="rv-anchor rv-resolved" data-rv="c1">c</mark> <code>{++d++}</code> e ++} {--f</p><p>g--}</p>');
    assert.equal(renderHtml('<p>{==x <strong>{--y--}{#s2}</strong>==}</p>'),
        '<p><mark class="rv-anchor">x <strong><del class="rv-del" data-rv="s2">y</del></strong></mark></p>');
});

test('rendered notes show markers as elements and hide the data line', () => {
    const html = renderUnsafeForTests('Hi {++there++}{#s1}\n\n<!-- marknote-review {"suggestions":{"s1":{"author":"A","time":"t"}}} -->\n');
    assert.match(html, /<ins class="rv-ins" data-rv="s1">there<\/ins>/);
    assert.doesNotMatch(html, /marknote-review/);
});

test('ids and times', () => {
    assert.match(newId('c'), /^c[a-z0-9]{8}$/);
    assert.equal(now(new Date(Date.UTC(2026, 10, 30, 17, 2, 3, 456))), '2026-11-30T17:02:03Z');
});

test('editing around markers never cuts one, and what was there can be got back', async () => {
    const { edits } = await import('./review-edits.js');
    const wrong = [];
    let n = 0;
    for (const _ of edits((...a) => wrong.push(a))) ++n;
    assert.ok(n > 5000);
    assert.deepEqual(wrong.slice(0, 5), []);
});

test('editing around markers: the cases recorded for the desktop', () => {
    const rec = JSON.parse(readFileSync(new URL('../../src/autotests/data/review-edits.json', import.meta.url), 'utf8'));
    for (const [mode, i, from, to, insert, dir, text, cursor] of rec.cases) {
        const input = rec.texts[i] + rec.data;
        const r = mode === 'suggest' ? suggestEdit(input, from, to, insert, { author: 'Ann', time: 't', id: 'sN', dir }) : directEdit(input, from, to, insert, dir);
        assert.deepEqual([r.text, r.cursor], [text, cursor], JSON.stringify([mode, rec.texts[i], from, to, insert, dir]));
    }
});
