// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { setEmoji, matchEmoji, emojiFor } from '../src/emoji.js';

setEmoji(JSON.parse(readFileSync(new URL('../../shared/emoji.json', import.meta.url), 'utf8')));

test('shortcodes first, then names and keywords', () => {
    const m = matchEmoji('smil');
    assert.equal(m[0].code, 'smile');
    assert.equal(m[0].emoji, '😄');
    assert.ok(m.length <= 8);
    assert.equal(matchEmoji('tada')[0].emoji, '🎉');
    assert.equal(matchEmoji('+1')[0].emoji, '👍️');
    // A name word: "party" finds the party popper.
    assert.ok(matchEmoji('party').some((x) => x.emoji === '🎉'));
});

test('exact shortcodes, and too-short queries', () => {
    assert.equal(emojiFor('tada'), '🎉');
    assert.equal(emojiFor('TADA'), '🎉');
    assert.equal(emojiFor('nope_not_here'), null);
    assert.deepEqual(matchEmoji('s'), []);
});
