// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { EditorState, EditorSelection } from '@codemirror/state';
import { suggestingMode } from '../src/ui/reviewedit.js';

const DATA = '\n\n<!-- marknote-review {"suggestions":{"s1":{"author":"Ann","time":"t"}}} -->\n';

/** Enter as CodeMirror makes it (userEvent "input"), in suggesting mode. */
function enter(doc, at, insert = '\n') {
    const state = EditorState.create({ doc, selection: { anchor: at }, extensions: suggestingMode(() => 'Ann') });
    const tr = state.update({ changes: { from: at, insert }, selection: EditorSelection.cursor(at + insert.length), userEvent: 'input' });
    return { text: tr.state.doc.toString(), cursor: tr.state.selection.main.head };
}

test('suggesting: Enter inside a suggested insertion splits the marker in two', () => {
    const r = enter('Test{++ Test sugge++}{#s1}' + DATA, 12);
    assert.equal(r.text, 'Test{++ Test++}{#s1}\n{++ sugge++}{#s1}' + DATA);
    assert.equal(r.cursor, 21);
});

test('suggesting: Enter at the end of a suggested insertion goes after it', () => {
    const doc = 'Test{++ Test sugge++}{#s1}' + DATA;
    const r = enter(doc, doc.indexOf('++}'));
    assert.equal(r.text, 'Test{++ Test sugge++}{#s1}\n' + DATA);
    assert.equal(r.cursor, 'Test{++ Test sugge++}{#s1}\n'.length);
});

test('suggesting: list continuation inside a marker keeps its markup outside the marker', () => {
    const doc = '- a{++bc++}{#s1}' + DATA;
    const r = enter(doc, 7, '\n- ');
    assert.equal(r.text, '- a{++b++}{#s1}\n- {++c++}{#s1}' + DATA);
});

test('suggesting: Enter outside markers is left alone', () => {
    const r = enter('Hello world.\n', 5);
    assert.equal(r.text, 'Hello\n world.\n');
    assert.equal(r.cursor, 6);
});

test('suggesting: Enter over a selection suggests deleting it, and does not delete it', () => {
    const over = (doc, from, to, insert = '\n') => {
        const state = EditorState.create({ doc, selection: { anchor: from, head: to }, extensions: suggestingMode(() => 'Ann') });
        return state.update({ changes: { from, to, insert }, selection: EditorSelection.cursor(from + insert.length), userEvent: 'input' }).state.doc.toString();
    };
    assert.match(over('Hello big world.\n', 6, 9), /^Hello \{--big--\}\{#s\w+\}\n world\.\n/);
    const all = over('# Title\n\nOne.\n\n- two\n', 0, 21);
    for (const words of ['Title', 'One.', 'two']) assert.ok(all.includes(`${words}--}`), all);
    assert.match(over('- a bc\n', 4, 6, '\n- '), /^- a \{--bc--\}\{#s\w+\}\n- \n/);
    // The spaces Enter trims at the caret are not a suggestion.
    assert.equal(over('Hello world.\n', 5, 6), 'Hello\nworld.\n');
});
