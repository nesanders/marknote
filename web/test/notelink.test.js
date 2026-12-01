// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { noteLinkHref } from '../src/notelinks.js';

// Same as the desktop's ImageLinks::relativeLink (src/autotests/imagepathstest.cpp).
test('note links are relative and encode only what breaks Markdown', () => {
    assert.equal(noteLinkHref('Plan.md', 'Recipes.md'), 'Recipes.md');
    assert.equal(noteLinkHref('A/Sub/Note.md', 'A/My pic (1).md'), '../My%20pic%20%281%29.md');
    assert.equal(noteLinkHref('A/Note.md', 'A/Ünïcode.md'), 'Ünïcode.md');
    assert.equal(noteLinkHref('Top.md', 'Deep/Down/Here.md'), 'Deep/Down/Here.md');
    assert.equal(noteLinkHref('X/Y/Z.md', 'Q.md'), '../../Q.md');
});
