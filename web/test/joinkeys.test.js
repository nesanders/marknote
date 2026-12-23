// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import test from 'node:test';
import assert from 'node:assert/strict';
import { EditorState } from '@codemirror/state';
import { markdown, markdownLanguage } from '@codemirror/lang-markdown';
import { joinDown, joinUp, STAY, tabStays } from '../src/ui/joinkeys.js';
import { splitItem } from '../src/ui/enterkey.js';

const stateOf = (text) => {
    const parts = text.split('|');
    const from = parts[0].length;
    const anchor = parts.length > 2 ? from + parts[1].length : from;
    return EditorState.create({ doc: parts.join('').replaceAll('¦', '|'), selection: { anchor: from, head: anchor }, extensions: [markdown({ base: markdownLanguage })] });
};

/** `text` has the caret as "|" ("¦" is a bar); the result has it too, 'stay', or null for the editor's own key. */
function press(make, text) {
    const state = stateOf(text);
    const { from, to } = state.selection.main;
    const spec = make(state, from, to);
    if (!spec) return null;
    if (spec === STAY) return 'stay';
    const next = state.update(spec).state;
    const at = next.selection.main.head;
    return `${next.sliceDoc(0, at)}|${next.sliceDoc(at)}`;
}

const all = (make, cases) => {
    for (const [before, after] of Object.entries(cases)) assert.equal(press(make, before), after, before);
};

test('Backspace at the start of a block joins it to the one above', () => all(joinUp, {
    'one\n\n|two': 'one|two',
    'a `b` c\n\n|two': 'a `b` c|two',
    '- one\n- two\n\n|three\n\nend': '- one\n- two|three\n\nend',
    '## one\n\n|two': '## one|two',
    'one  \n\n|two': 'one|two',
    'one\n\n\n|two': null, // the empty line goes first
    'one\n|two': null,
    'one\n\nt|wo': null,
    '|one': null,
    'one\n\n|- two': null,
    'one\n\n|```\ncode\n```': null,
}));

test('Backspace turns a heading into text', () => all(joinUp, {
    'one\n\n## |two': 'one\n\n|two',
    'one\n\n|## two': 'one\n\n|two',
    '# |one': '|one',
    '> ## |one': '> |one',
    'one\n\n## t|wo': null,
    '```\n# |one\n```': null,
}));

test('Backspace and Delete leave tables, code and cards alone, and take a line out', () => {
    const table = '¦ a ¦ b ¦\n¦ --- ¦ --- ¦\n¦ c ¦ d ¦';
    all(joinUp, {
        [`${table}\n\n|two`]: 'stay',
        '```\ncode\n```\n\n|two': 'stay',
        '[📎 a.pdf](a.pdf)\n\n|two': 'stay',
        '![a](a.png)\n\n|two': 'stay',
        '<!-- marknote-todo -->\n- [ ] a\n\n|two': 'stay',
        'one\n\n---\n\n|two': 'one\n\n|two',
    });
    all(joinDown, {
        [`one|\n\n${table}`]: 'stay',
        'one|\n\n```\ncode\n```': 'stay',
        'one|\n\n[📎 a.pdf](a.pdf)': 'stay',
        'one|\n\n---\n\ntwo': 'one|\n\ntwo',
    });
});

test('Delete at the end of a block takes in the text below', () => all(joinDown, {
    'one|\n\ntwo': 'one|two',
    'one|\n\n## two': 'one|two',
    'one|\n## two': 'one|two',
    '- one|\n- two\n- three': '- one|two\n- three',
    '- [ ] one|\n- [x] two': '- [ ] one|two',
    'one|\n\n- two\n- three': 'one|two\n\n- three',
    'one|\n\n> two': 'one|two',
    'one|\ntwo': null,
    'one|\n\n\ntwo': null,
    'on|e\n\ntwo': null,
    'one|': null,
    '```\none|\n\ntwo\n```': null,
}));

test('Enter over a selection in a list item starts the next item', () => all(splitItem, {
    '- one\n- |two|': '- one\n- \n- |',
    '- o|n|e': '- o\n- |e',
    '1. one |two| three': '1. one \n2. |three',
    '- [x] a|b|': '- [x] a\n- [ ] |',
    '- one|': null,
    'o|n|e': null,
}));

test('Tab does nothing to text', () => {
    assert.equal(tabStays(stateOf('one\n\n|two')), true);
    assert.equal(tabStays(stateOf('|one\n\ntwo|')), true);
    assert.equal(tabStays(stateOf('- one\n- t|wo')), false);
    assert.equal(tabStays(stateOf('```\na|\n```')), false);
    assert.equal(tabStays(stateOf('|one\n\n- two|')), false);
});
