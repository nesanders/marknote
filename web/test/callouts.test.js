// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { EditorState } from '@codemirror/state';
import { markdown, markdownLanguage } from '@codemirror/lang-markdown';
import { findCallouts, foldKeys, foldsOf, foldsToRemember, parseMarker, rememberFolds } from '../src/callouts.js';
import { renderUnsafeForTests as render } from '../src/markdown.js';
import { project } from '../src/gdocs/project.js';
import { callouts, calloutBlocks, setFoldable, setType, unwrap, wrapIn } from '../src/ui/calloutedit.js';

const shared = JSON.parse(readFileSync(new URL('../../src/autotests/data/callouts.json', import.meta.url)));

test('marker lines and notes, shared with the desktop app', () => {
    for (const [text, marker] of shared.markers) assert.deepEqual(parseMarker(text), marker, text);
    for (const { body, callouts: want } of shared.notes) {
        const found = findCallouts(body);
        const keys = foldKeys(found);
        assert.deepEqual(found.map((c, i) => ({ line: c.line, end: c.end, depth: c.depth, at: c.at, kind: c.kind, key: keys[i] })), want, body);
    }
});

test('a shown callout is a box with an icon, a toggle folds', () => {
    const note = render('> [!NOTE]\n> Text **b**\n>\n> - a\n\nAfter');
    assert.match(note, /^<div class="callout callout-note" role="note" aria-label="Note"><span class="callout-icon"/);
    assert.match(note, /<p data-sl="1,2">Text <strong>b<\/strong><\/p>\n<ul>/);
    assert.doesNotMatch(note, /\[!NOTE\]|blockquote/);

    const toggle = render('Before\n\n> [!toggle]- ## What *if*?\n> - a list\n>\n> > [!TIP] T\n> > x');
    assert.match(toggle, /<details class="toggle-block" data-callout-line="2"><summary class="callout-title callout-h2"><span class="callout-text" data-sl="2,3">What <em>if<\/em>\?<\/span><\/summary>/);
    assert.match(toggle, /<li>a list<\/li>/);
    assert.match(toggle, /<div class="callout callout-tip"[\s\S]*<div class="callout-title"><span class="callout-text" data-sl="5,6">T<\/span><\/div>/);
    assert.match(render('> [!toggle]+ Open'), /<details [^>]*data-callout-line="0" open>[\s\S]*callout-empty/);
    // One that can be folded has something to see: its type.
    assert.match(render('> [!warning]-\n> x'), /<details class="callout callout-warning" data-callout-line="0"><summary[\s\S]*>Warning<\/span>/);
    // Not a marker: a quote as ever.
    assert.match(render('> text\n> [!NOTE]'), /^<blockquote>/);
    assert.match(render('> [!NOTE](x.md)'), /^<blockquote>/);
    assert.match(render('    > [!NOTE]'), /<pre>/);
});

test('what is folded is remembered for a note, not for a secret one on the disk', () => {
    const store = new Map();
    globalThis.localStorage = { getItem: (k) => store.get(k) ?? null, setItem: (k, v) => store.set(k, v) };
    try {
        rememberFolds('a', { k1: true });
        rememberFolds('b', { k2: false }, true);
        assert.deepEqual([foldsOf('a'), foldsOf('b', true), foldsOf('b')], [{ k1: true }, { k2: false }, {}]);
        assert.doesNotMatch(store.get('marknote.folds'), /k2/);
        rememberFolds('a', {});
        assert.equal(store.get('marknote.folds'), '{}');
        for (let i = 0; i < 310; ++i) rememberFolds(`n${i}`, { k: true });
        assert.equal(Object.keys(JSON.parse(store.get('marknote.folds'))).length, 300);
        assert.deepEqual([foldsOf('n0'), foldsOf('n309')], [{}, { k: true }]);
    } finally {
        delete globalThis.localStorage;
    }
    // Only what is not as the file says.
    const [one, two] = findCallouts('> [!toggle]- a\n\n> [!toggle]+ b');
    assert.deepEqual(foldsToRemember([[one, 'x', true], [two, 'y', true]]), { y: true });
});

/** An editor of `text` ("‸": the caret), enough of one to run commands in. */
function editor(text) {
    const at = text.indexOf('‸');
    const doc = text.replace('‸', '');
    const view = {
        state: EditorState.create({ doc, selection: { anchor: Math.max(0, at) }, extensions: [markdown({ base: markdownLanguage }), calloutBlocks()] }),
        dispatch(spec) { this.state = this.state.update(spec).state; },
        get items() { return this.state.field(callouts).items; },
        get text() { const h = this.state.selection.main.head; return `${this.state.sliceDoc(0, h)}‸${this.state.sliceDoc(h)}`; },
    };
    return view;
}

test('changing a callout from its menu', () => {
    const v = editor('> [!note] T\n> a‸');
    setType(v, v.items[0], 'WARNING');
    assert.equal(v.text, '> [!WARNING] T\n> a‸');
    setFoldable(v, v.items[0], true);
    assert.equal(v.text, '> [!WARNING]- T\n> a‸');
    assert.equal(v.items[0].folded, false); // made here: still open
    setFoldable(v, v.items[0], false);
    unwrap(v, v.items[0]);
    assert.equal(v.text, 'T\n\na‸');
});

test('taking a callout or toggle away leaves its content', () => {
    const cases = {
        '> [!NOTE]\n> a‸\n>\n> - b\n\nEnd': 'a‸\n\n- b\n\nEnd',
        '> [!NOTE]‸': '‸',
        'text\n> [!NOTE]\n> a‸': 'text\n\na‸',
        '> [!toggle]- ## T‸\n> a': '## T‸\n\na',
        '> a\n>\n> > [!TIP]\n> > b‸\n>\n> c': '> a\n>\n> b‸\n>\n> c',
    };
    for (const [before, after] of Object.entries(cases)) {
        const v = editor(before);
        unwrap(v, v.items.at(-1));
        assert.equal(v.text, after, before);
    }
});

test('text there is goes in a new callout or toggle', () => {
    const wrap = (text, head) => { const v = editor(text); wrapIn(v, head); return v.text; };
    assert.equal(wrap('a\n\none\ntw‸o\n\nb', '[!NOTE]'), 'a\n\n> [!NOTE]\n> one\n> tw‸o\n\nb');
    assert.equal(wrap('one‸\ntwo', '[!toggle]- '), '> [!toggle]- one‸\n> two');
    assert.equal(wrap('> [!TIP]\n> one‸\n> two\n>\n> three', '[!NOTE]'), '> [!TIP]\n> > [!NOTE]\n> > one‸\n> > two\n>\n> three');
});

test('the marker line is not in a Google Doc, the title is', () => {
    const p = project('> [!NOTE]\n> One\n> two\n>\n> 1. a\n>    - b\n\n> [!toggle]- ## Head\n> text\n>\n> > [!TIP] Inner\n> > ```\n> > code\n> > ```\n\nEnd');
    assert.equal(p.text, 'One\u000btwo\na\nb\nHead\ntext\nInner\ncode\nEnd\n');
    assert.deepEqual(p.paras.map((x) => [x.kind, x.level]), [['quote', 0], ['list', 0], ['list', 1], ['heading', 2], ['quote', 0], ['quote', 0], ['code', 0], ['normal', 0]]);
    // Plain quotes as before.
    assert.equal(project('> a\n>\n> - b').text, 'a\u000b\u000b- b\n');
});
