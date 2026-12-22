// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import test from 'node:test';
import assert from 'node:assert/strict';
import { EditorState } from '@codemirror/state';
import { markdown, markdownLanguage } from '@codemirror/lang-markdown';
import { paragraphBreak, lineBreak } from '../src/ui/enterkey.js';

/** `text` has the caret as "|" (or a selection between two); the result has it too, null for the editor's own key. */
function press(make, text) {
    const parts = text.split('|');
    const state = EditorState.create({ doc: parts.join(''), extensions: [markdown({ base: markdownLanguage })] });
    const from = parts[0].length;
    const spec = make(state, from, parts.length > 2 ? from + parts[1].length : from);
    if (!spec) return null;
    const next = state.update(spec).state;
    const at = next.selection.main.head;
    return `${next.sliceDoc(0, at)}|${next.sliceDoc(at)}`;
}

test('Enter starts a new paragraph', () => {
    const cases = {
        'one|': 'one\n\n|',
        'one| two': 'one\n\n|two',
        'one |\n\ntwo': 'one\n\n|\n\ntwo',
        '|one': '\n\n|one',
        '## Head|': '## Head\n\n|',
        '## Head|\ntext': '## Head\n\n|\n\ntext',
        'one|\ntwo': 'one\n\n|\n\ntwo', // the same paragraph went on
        'on|e tw|o': 'on\n\n|o',
        '> one|': '> one\n>\n> |',
        '> > one|': '> > one\n> >\n> > |',
        'a $$x$$ b|': 'a $$x$$ b\n\n|',
        '[📎 a.pdf](a.pdf)|': '[📎 a.pdf](a.pdf)\n\n|',
        '- a\n\ntext|': '- a\n\ntext\n\n|',
    };
    for (const [before, after] of Object.entries(cases)) assert.equal(press(paragraphBreak, before), after, before);
});

test('Enter is the editor\'s own in lists, code, tables, formulas and on empty lines', () => {
    for (const text of ['- a|', '1. a|', '- [ ] a|', '- a\n  b|', '- a\n\n  second paragraph|', '```\na|\n```', '| a | b |\n| --- | --- |\n| c| | d |'.replace('c| |', 'c¦ |'), '$$\nx|\n$$', '$$|', 'one\n\n|', '|', '> one\n>\n> |', '<!-- a| -->']) {
        assert.equal(press(paragraphBreak, text), null, text);
    }
});

test('Shift+Enter breaks the line within the paragraph', () => {
    const cases = {
        'one|': 'one  \n|',
        'one | two': 'one  \n| two',
        '> one|': '> one  \n> |',
        '- one|': '- one  \n  |',
        '10. one|': '10. one  \n    |',
        '- [ ] one|': '- [ ] one  \n  |',
        '- a\n  - b|': '- a\n  - b  \n    |',
    };
    for (const [before, after] of Object.entries(cases)) assert.equal(press(lineBreak, before), after, before);
    for (const text of ['# Head|', '```\na|\n```', '|']) assert.equal(press(lineBreak, text), null, text);
});
