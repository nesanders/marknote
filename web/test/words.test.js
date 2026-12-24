import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { ChangeSet } from '@codemirror/state';
import { caseChanges, countWords, textMask } from '../src/words.js';

const cases = JSON.parse(readFileSync(new URL('../../src/autotests/data/words.json', import.meta.url)));

test('counting words, as on the desktop', () => {
    for (const { name, text, words } of cases.count) {
        const mask = textMask(text);
        assert.equal(mask.length, text.length, name);
        assert.equal(countWords(mask), words, `${name}: ${JSON.stringify(mask)}`);
    }
});

test('changing the case, as on the desktop', () => {
    for (const { name, text, ...made } of cases.case) {
        const from = text.indexOf('«');
        const to = text.indexOf('»') - 1;
        const plain = text.replace(/[«»]/g, '');
        for (const how of ['upper', 'lower', 'capital']) {
            const changes = ChangeSet.of(caseChanges(plain, from, to, how), plain.length);
            let out = '';
            let at = 0;
            for (const c of caseChanges(plain, from, to, how)) {
                out += plain.slice(at, c.from) + c.insert;
                at = c.to;
            }
            out += plain.slice(at);
            // The caret stays among the letters, the selection around them.
            const [a, b] = [to === from ? from : changes.mapPos(from, -1), to === from ? from : changes.mapPos(to, 1)];
            assert.equal(`${out.slice(0, a)}«${out.slice(a, b)}»${out.slice(b)}`, made[how], `${name}: ${how}`);
        }
    }
});
