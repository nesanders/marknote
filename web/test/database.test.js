// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { apply, findBlocks, locate, parse, query, newBlock, splitRow, stringify } from '../src/database.js';

const fixtures = JSON.parse(readFileSync(new URL('../../src/autotests/data/database.json', import.meta.url), 'utf8'));

for (const c of fixtures.cases) {
    test(`shared: ${c.name}`, () => {
        let { op } = c;
        if (op.type === 'rewrite') {
            const db = locate(c.input, op.line);
            op = { type: 'view', line: op.line, view: db?.view ?? {} };
        }
        assert.equal(apply(c.input, op), c.expected);
    });
}

for (const q of fixtures.queries) {
    test(`shared query: ${q.name}`, () => {
        const db = findBlocks(q.input)[0];
        assert.deepEqual(query(db, { filter: null, sort: [], group: [], ...q.view }), q.expected);
    });
}

test('a new block parses, with one empty row', () => {
    const db = parse(newBlock());
    assert.deepEqual(db.columns.map((c) => c.type), ['text', 'select', 'date']);
    assert.equal(db.rows.length, 1);
});

test('cells split on unescaped pipes only', () => {
    assert.deepEqual(splitRow('| a \\| b | c |'), ['a | b', 'c']);
    assert.deepEqual(splitRow('a|b'), ['a', 'b']);
});

test('JSON keys are sorted and angle brackets escaped', () => {
    assert.equal(stringify({ b: 1, a: ['<', '>'], c: { z: null, y: 'é\n' } }), '{"a":["\\u003c","\\u003e"],"b":1,"c":{"y":"é\\n","z":null}}');
});

test('an op outside a block does nothing', () => {
    assert.equal(apply('text\n' + newBlock(), { type: 'addRow', line: 0 }), null);
});
