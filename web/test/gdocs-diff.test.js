// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { diff, patch, theirsOnto } from '../src/gdocs/diff.js';

test('diff and patch round-trip', () => {
    const pairs = [['', ''], ['', 'abc'], ['abc', ''], ['the cat sat', 'the bat sat down'], ['abcdef', 'azcdxf'], ['hello world', 'world hello'], ['aaa', 'aaaa'], ['línea\nñ', 'linea\nñü']];
    for (const [a, b] of pairs) {
        const h = diff(a, b);
        assert.equal(patch(a, h), b, `${a} → ${b}`);
        for (let i = 1; i < h.length; ++i) assert.ok(h[i - 1].to < h[i].from, 'hunks do not touch');
    }
    assert.deepEqual(diff('the cat sat', 'the bat sat'), [{ from: 4, to: 5, text: 'b' }]);
});

test('random round-trips', () => {
    let seed = 7;
    const rnd = (n) => ((seed = (seed * 1103515245 + 12345) % 2147483648) % n);
    for (let t = 0; t < 300; ++t) {
        const mk = () => Array.from({ length: rnd(30) }, () => 'ab c\n'[rnd(5)]).join('');
        const a = mk();
        const b = mk();
        assert.equal(patch(a, diff(a, b)), b);
    }
});

test('three-way: separate edits both land', () => {
    const base = 'one two three four';
    const ours = 'one TWO three four';
    const theirs = 'one two three FOUR!';
    const h = theirsOnto(base, ours, theirs);
    assert.equal(patch(ours, h), 'one TWO three FOUR!');
});

test('three-way: clashes keep ours, shared edits apply once', () => {
    assert.deepEqual(theirsOnto('a b c', 'a X c', 'a Y c'), []);
    assert.deepEqual(theirsOnto('a b c', 'a X c', 'a X c'), []);
    assert.equal(patch('abc!', theirsOnto('abc', 'abc!', 'abc?')), 'abc?!'); // both append: theirs first
    assert.equal(patch('X a b c', theirsOnto('a b c', 'X a b c', 'a c')), 'X a c'); // our insert before their deletion
    assert.equal(patch('a b 48k', theirsOnto('a b 45k', 'a b 48k', 'a b 50k')), 'a b 48k'); // whole words, never spliced
    assert.deepEqual(diff('the cat sat', 'the bat sat', { words: true }), [{ from: 4, to: 7, text: 'bat' }]);
});

test('very different long texts: quick, with little memory, and still by parts', () => {
    const para = (n, w) => `Paragraph ${n} ${w} `.repeat(6) + '\n';
    const old = Array.from({ length: 300 }, (_, n) => para(n, 'as it was')).join('\n');
    const kept = Array.from({ length: 300 }, (_, n) => (n % 50 === 0 ? para(n, 'as it was') : para(n * 7, 'written anew, in other words'))).join('\n');
    for (const [a, b] of [[old, kept], [old, 'hello\n'], ['hello\n', old], [old, old.split('').reverse().join('')]]) {
        for (const words of [false, true]) {
            const start = performance.now();
            const h = diff(a, b, { words });
            assert.equal(patch(a, h), b);
            for (let i = 1; i < h.length; ++i) assert.ok(h[i - 1].to < h[i].from, 'hunks do not touch');
            assert.ok(performance.now() - start < 5000);
        }
    }
    // What stayed is not part of any change.
    const at = old.indexOf(para(100, 'as it was'));
    assert.ok(!diff(old, kept).some((h) => h.from < at + 40 && h.to > at + 5));
});
