// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { convert, isCsvName } from '../src/csv.js';
import * as Database from '../src/database.js';

// Shared with the desktop (src/autotests/csvtest.cpp).
const { cases } = JSON.parse(readFileSync(new URL('../../src/autotests/data/csv.json', import.meta.url), 'utf8'));

for (const c of cases) {
    test(`csv: ${c.name}`, () => {
        const data = new Uint8Array(c.base64 ? Buffer.from(c.base64, 'base64') : Buffer.from(c.text + (c.repeat ? c.repeat[0].repeat(c.repeat[1]) : ''), 'utf8'));
        for (const kind of ['table', 'database']) {
            if (typeof c[kind] !== 'string') {
                assert.throws(() => convert(data, c.file, kind), { message: c[kind].error });
                continue;
            }
            const { markdown, rows } = convert(data, c.file, kind);
            assert.equal(markdown, c[kind]);
            if (kind !== 'database') continue;
            // It reads back as it is written.
            const db = Database.parse(markdown);
            assert.equal(db.rows.length, rows);
            assert.equal(Database.serialize(db).join('\n'), markdown);
        }
    });
}

test('csv: names, and text made to take long', () => {
    assert.ok(isCsvName('a.CSV') && isCsvName('b.tsv') && !isCsvName('csv') && !isCsvName('a.csv.txt'));
    for (const piece of ['"', '""', ',', '"a,', ' ', '\n', '"a""\n', '1,']) {
        const start = performance.now();
        try {
            convert(new TextEncoder().encode(piece.repeat(400000 / piece.length)), 'a.csv', 'database');
        } catch { /* too many, or empty */ }
        assert.ok(performance.now() - start < 5000, JSON.stringify(piece));
    }
});
