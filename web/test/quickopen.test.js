import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { find } from '../src/quickopen.js';

test('quick open finds notes, as on the desktop', () => {
    const { notes, find: cases } = JSON.parse(readFileSync(new URL('../../src/autotests/data/quickopen.json', import.meta.url)));
    const all = notes.map(([title, folder, elsewhere]) => ({ title, folder, elsewhere, key: title }));
    for (const { query, recent, found, folders } of cases) {
        const got = find(all, query, recent);
        assert.deepEqual(got.map((n) => n.title), found, `“${query}”`);
        if (folders) assert.deepEqual(got.map((n) => n.folder), folders, `“${query}”`);
    }
});
