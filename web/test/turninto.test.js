import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { blockSlug, findSlug, kindOf, turnInto } from '../src/turninto.js';

const cases = JSON.parse(readFileSync(new URL('../../src/autotests/data/turninto.json', import.meta.url)));

test('turning a block into another kind, as on the desktop', () => {
    for (const { name, text, kind, into } of cases) {
        assert.equal(kindOf(text), kind, name);
        for (const [to, made] of Object.entries(into)) assert.equal(turnInto(text, to), made, `${name} into ${to}`);
    }
});

test('a link names a block by its first words', () => {
    assert.equal(blockSlug('## Shopping for the *week*, and more'), 'shopping-for-the-week-and-more');
    assert.equal(blockSlug('- [ ] [One](x.md) two\n  three'), 'one-two');
    assert.equal(blockSlug('> [!NOTE]\n> Größe & naïve'), 'größe-naïve');
    assert.equal(blockSlug('one two three four five six seven eight nine ten'), 'one-two-three-four-five-six-seven-eight');
    assert.equal(blockSlug('---'), '');
    const body = '# Plan\n\nText on plans\n\n- one two\n- one\n\n```\n# Plan b\n```\n\nOne two three four five six seven eight nine ten';
    for (const [slug, line] of [['plan', 0], ['text-on-plans', 2], ['one-two', 4], ['one', 5], ['plan-b', 8], ['one-two-three-four-five-six-seven-eight', 11], ['text', 2], ['gone', -1]]) assert.equal(findSlug(body, slug), line, slug);
});
