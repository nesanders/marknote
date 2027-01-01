// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { hasStyle, toggleStyle } from '../src/styles.js';

const { cases } = JSON.parse(readFileSync(new URL('../../src/autotests/data/styles.json', import.meta.url), 'utf8'));
const read = (marked) => {
    const text = marked.replace(/[«»‸]/g, '');
    const at = marked.replace(/[«»]/g, '').indexOf('‸');
    return at >= 0 ? [text, at, at] : [text, marked.indexOf('«'), marked.indexOf('»') - 1];
};
const write = (text, r) => {
    let out = '';
    let at = 0;
    for (const c of r.changes) {
        assert.ok(c.from >= at, 'in order');
        out += text.slice(at, c.from) + c.insert;
        at = c.to;
    }
    out += text.slice(at);
    return r.from === r.to ? `${out.slice(0, r.from)}‸${out.slice(r.from)}` : `${out.slice(0, r.from)}«${out.slice(r.from, r.to)}»${out.slice(r.to)}`;
};

for (const { style, before, after } of cases) {
    test(`${style}: ${JSON.stringify(before)}`, () => {
        const [text, from, to] = read(before);
        const r = toggleStyle(text, from, to, style, 'text');
        assert.equal(r && write(text, r), after);
        if (!after || !after.includes('«') || after.includes('«text»')) return;
        // What it is on is a text with the style, or not any more.
        const [next, a, b] = read(after);
        assert.equal(hasStyle(next, a, b, style), !hasStyle(text, from, to, style));
    });
}
