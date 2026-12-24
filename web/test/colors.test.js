// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { COLORS, colorMarks, colorsOf, cssOf, nameOf, paint, withoutColors, withoutEmpty } from '../src/colors.js';

const cases = JSON.parse(readFileSync(new URL('../../src/autotests/data/colors.json', import.meta.url)));

for (const c of cases.marks) {
    test(`shared colour marks: ${c.name}`, () => {
        assert.deepEqual(colorMarks(c.text).map((m) => [c.text.slice(m.from, m.to), m.color, m.back]), c.expected);
        for (const m of colorMarks(c.text)) assert.match(c.text.slice(m.start, m.from) + c.text.slice(m.to, m.end), /^<span[^<>]*><\/span *>$/i);
    });
}

for (const c of cases.paint) {
    test(`shared colouring: ${c.name}`, () => {
        const { changes, ...got } = paint(c.text, c.from, c.to, c.how);
        assert.deepEqual(got, c.expected);
        // Once more: nothing changes.
        assert.equal(paint(got.text, got.from, got.to, c.how).text, got.text);
        assert.equal(withoutColors(got.text), withoutColors(c.text));
        // (Each change is made on its own in the editor.)
        for (let i = 1; i < changes.length; ++i) assert.ok(changes[i].from >= changes[i - 1].to);
    });
}

for (const c of cases.colors) {
    test(`shared colours of a text: ${c.name}`, () => assert.deepEqual(colorsOf(c.text, c.from, c.to), c.expected));
}

test('what is written for a colour is read as that colour', () => {
    const all = COLORS.flatMap(([, text, back, also]) => [text, back, ...also.split(' ')]);
    assert.equal(new Set(all).size, all.length);
    for (const [name] of COLORS) {
        assert.equal(nameOf(cssOf(name)), name);
        assert.equal(nameOf(cssOf(name, true)), name);
    }
});

test('withoutEmpty takes out spans that have nothing in them', () => {
    assert.equal(withoutEmpty('a <span style="color:red"><span style="color:blue"></span></span>b <span style="color:red">c</span>'), 'a b <span style="color:red">c</span>');
});
