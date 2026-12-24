import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { markdown, markdownLanguage } from '@codemirror/lang-markdown';
import { ChangeSet, EditorSelection, EditorState } from '@codemirror/state';
import { joinChanges } from '../src/joinlines.js';
import { linesToJoin } from '../src/ui/joinlines.js';

test('joining lines, as on the desktop', () => {
    const cases = JSON.parse(readFileSync(new URL('../../src/autotests/data/joinlines.json', import.meta.url)));
    for (const { name, text, joined } of cases) {
        const from = text.indexOf('«');
        const to = text.indexOf('»') - 1;
        const plain = text.replace(/[«»]/g, '');
        const changes = ChangeSet.of(joinChanges(plain, ...(from >= 0 && from !== to ? [from, to] : [])), plain.length);
        let out = plain;
        changes.iterChanges((a, b, c, d, inserted) => (out = out.slice(0, c) + inserted.toString() + out.slice(c + b - a)));
        if (from >= 0) {
            const s = EditorSelection.range(from, to).map(changes);
            const at = from === to ? [changes.mapPos(from, -1), changes.mapPos(from, -1)] : [s.from, s.to];
            out = out.slice(0, at[0]) + '«' + out.slice(at[0], at[1]) + '»' + out.slice(at[1]);
        }
        assert.equal(out, joined, name);
    }
});

/** What Ctrl+J makes of a note, with the caret as "|" or a selection between two. */
function press(text) {
    const parts = text.split('|');
    const from = parts[0].length;
    const state = EditorState.create({
        doc: parts.join(''),
        selection: { anchor: from, head: parts.length > 2 ? from + parts[1].length : from },
        extensions: [markdown({ base: markdownLanguage })],
    });
    return state.update({ changes: linesToJoin(state) }).state.doc.toString();
}

test('Ctrl+J in a note', () => {
    const cases = {
        // The paragraph with the caret, wherever it is in it.
        'one\ntw|o\nthree\n\nfour\nfive': 'one two three\n\nfour\nfive',
        '|one\ntwo\n\nthree': 'one two\n\nthree',
        'one\ntwo|\n\nthree': 'one two\n\nthree',
        'one\ntwo\n|\nthree\nfour': 'one\ntwo\n\nthree\nfour',
        // Several paragraphs: each its lines.
        '|one\ntwo\n\nthree\nfour|\n\nfive\nsix': 'one two\n\nthree four\n\nfive\nsix',
        'one\nt|wo\nthree\n\nfour\nfi|ve\nsix': 'one\ntwo three\n\nfour five\nsix',
        // Lists, quotes and callouts keep their marks.
        '- one\n  tw|o\n- three\n  four': '- one two\n- three\n  four',
        '- [ ] one\n  tw|o': '- [ ] one two',
        '|- one\n  two\n- three\n  four|': '- one two\n- three four',
        '> one\n> tw|o\n>\n> three': '> one two\n>\n> three',
        '> [!NOTE]\n> one\n> tw|o': '> [!NOTE]\n> one two',
        '> [!toggle]+ title\n> one\n> tw|o': '> [!toggle]+ title\n> one two',
        '> [!NO|TE]\n> one': '> [!NOTE]\n> one',
        // What is no text stays.
        '```\na\nb|\n```': '```\na\nb\n```',
        '|# Head\none\ntwo\n\n```\na\nb\n```\nthree\nfour|': '# Head\none two\n\n```\na\nb\n```\nthree four',
    };
    for (const [before, after] of Object.entries(cases)) assert.equal(press(before), after, before);
});
