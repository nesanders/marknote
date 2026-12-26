// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import assert from 'node:assert/strict';
import test from 'node:test';
import { markdown, markdownLanguage } from '@codemirror/lang-markdown';
import { ensureSyntaxTree } from '@codemirror/language';
import { EditorState } from '@codemirror/state';
import { spotAt, spotChange } from '../src/ui/filedrop.js';

/** Drops at the "‸" of a note (in the upper half of its block, or not): the note after that. */
function drop(marked, upper = false, texts = ['FILE']) {
    let state = EditorState.create({ doc: marked.replace('‸', ''), extensions: [markdown({ base: markdownLanguage })] });
    ensureSyntaxTree(state, state.doc.length, 5000);
    let spot = spotAt(state, marked.indexOf('‸'), () => upper);
    for (const text of texts) {
        const { changes, end } = spotChange(state, spot, text);
        state = state.update({ changes }).state;
        assert.equal(state.doc.sliceString(end - text.length, end), text);
        spot = { place: 'below', pos: end };
    }
    return state.doc.toString();
}

test('a file dropped on a block goes above or below it', () => {
    assert.equal(drop('# One\n\nTw‸o\n\nThree'), '# One\n\nTwo\n\nFILE\n\nThree');
    assert.equal(drop('# One\n\nTw‸o\n\nThree', true), '# One\n\nFILE\n\nTwo\n\nThree');
    assert.equal(drop('# On‸e\n\nTwo', true), '# One\n\nFILE\n\nTwo'); // not above the title
    assert.equal(drop('One\nTw‸o\nThree'), 'One\nTwo\nThree\n\nFILE'); // a paragraph is not split
    assert.equal(drop('- a\n- b‸\n  - c\n\nEnd'), '- a\n- b\n  - c\n\nFILE\n\nEnd');
    assert.equal(drop('| a |\n| - |\n| b‸ |\nx\n\nEnd'), '| a |\n| - |\n| b |\nx\n\nFILE\n\nEnd');
    assert.equal(drop('# One\nTw‸o'), '# One\nTwo\n\nFILE');
    assert.equal(drop('> [!note]\n> ‸\n> x\n\nEnd'), '> [!note]\n> \n> x\n\nFILE\n\nEnd');
    assert.equal(drop('<!-- marknote-todo -->\n- [ ] a‸\n\nEnd', true), '<!-- marknote-todo -->\n- [ ] a\n\nFILE\n\nEnd');
});

test('a new block with nothing in it becomes the file', () => {
    assert.equal(drop('One\n\n‸'), 'One\n\nFILE');
    assert.equal(drop('‸'), 'FILE');
    assert.equal(drop('One\n\n‸\n\nTwo'), 'One\n\nFILE\n\nTwo');
    assert.equal(drop('One\n‸\nTwo'), 'One\n\nFILE\n\nTwo'); // (nothing next to it that would join its line)
    assert.equal(drop('One\n\n[📎‸]()\n\nTwo'), 'One\n\nFILE\n\nTwo');
});

test('several files: one block each, in order', () => {
    assert.equal(drop('One\n\n‸\n\nTwo', false, ['A', 'B', 'C']), 'One\n\nA\n\nB\n\nC\n\nTwo');
    assert.equal(drop('One\n\nTw‸o', true, ['A', 'B']), 'One\n\nA\n\nB\n\nTwo');
});
