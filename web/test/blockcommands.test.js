import assert from 'node:assert/strict';
import test from 'node:test';
import { EditorState } from '@codemirror/state';
import { markdown, markdownLanguage } from '@codemirror/lang-markdown';
import { deleteBlocks, duplicateBlocks, moveBlockBy, turnBlock } from '../src/ui/blockcommands.js';

/** What a command makes of a note: "|" is the caret, "[" and "]" are around what is selected ("⟦⟧" in text). */
function run(text, command) {
    const marks = text.split(/[‸«»]/);
    const doc = marks.join('');
    const anchor = marks[0].length;
    let state = EditorState.create({ doc, selection: { anchor, head: marks.length > 2 ? anchor + marks[1].length : anchor }, extensions: [markdown({ base: markdownLanguage })] });
    const view = { get state() { return state; }, dispatch: (tr) => (state = state.update(tr).state), focus() {} };
    command(view);
    const { from, to } = state.selection.main;
    const out = state.doc.toString();
    return from === to ? `${out.slice(0, from)}‸${out.slice(from)}` : `${out.slice(0, from)}«${out.slice(from, to)}»${out.slice(to)}`;
}
const all = (command, cases) => {
    for (const [before, after] of cases) assert.equal(run(before, command), after, before);
};

test('Ctrl+K deletes the block, and goes on to the next', () => all(deleteBlocks, [
    ['One\n\nT‸wo\nlines\n\nThree', 'One\n\n‸Three'],
    ['One\n\nTwo‸', 'One‸'],
    ['‸One', '‸'],
    ['O‸ne\n\n# Two', '# ‸Two'],
    // An empty line is one too.
    ['One\n‸\nTwo', 'One\n‸Two'],
    ['One\n\n‸', 'One‸\n'],
    // An item with what is in it, in lists of all kinds.
    ['- one\n- t‸wo\n  - in it\n- three', '- one\n- ‸three'],
    ['- one\n- two\n  - i‸n it\n- three', '- one\n- two\n- ‸three'],
    ['- [ ] one\n- [x] tw‸o\n\nText', '- [ ] one\n\n‸Text'],
    ['1. one\n2. tw‸o', '1. one‸'],
    ['Text\n\n- on‸e\n\nMore', 'Text\n\n‸More'],
    // All that is selected.
    ['One\n\nT«wo\n\n# Three\n\nFo»ur\n\nFive', 'One\n\n‸Five'],
    ['- one\n- t«wo\n  - in it\n- th»ree\n- four', '- one\n- ‸four'],
    ['«One\n\nTwo\n\n»Three', '‸Three'],
    // In a callout or a quote: one of its blocks; the only one of a quote, and a title, are all of it.
    ['> [!NOTE]\n> o‸ne\n>\n> two\n\nEnd', '> [!NOTE]\n> ‸two\n\nEnd'],
    ['> [!NOTE]\n> one\n>\n> t‸wo\n\nEnd', '> [!NOTE]\n> one\n\n‸End'],
    ['> [!NOTE]\n> on‸e\n\nEnd', '> [!NOTE]\n> ‸\n\nEnd'],
    ['> [!toggle]- Ti‸tle\n> one\n\nEnd', '‸End'],
    ['> [!toggle]- Title\n> - one\n> - t‸wo\n> - three', '> [!toggle]- Title\n> - one\n> - ‸three'],
    ['> on‸e\n\nEnd', '‸End'],
    ['> one\n>\n> t‸wo\n>\n> three', '> one\n>\n> ‸three'],
    // Code, tables and to-do lists.
    ['One\n\n```\na\n\nb‸\n```\n\nEnd', 'One\n\n‸End'],
    ['| a | b |\n| - | - |\n| 1‸ | 2 |\n\nEnd', '‸End'],
    ['<!-- marknote-todo -->\n- [ ] on‸e\n- [ ] two', '<!-- marknote-todo -->\n- [ ] ‸two'],
    ['A\n\n<!-- marknote-todo -->\n- [ ] on‸e\n\nEnd', 'A\n\n‸End'],
    // Text does not become one with what is on the other side.
    ['One\n# He‸ad\nTwo', 'One\n\n‸Two'],
]));

test('Ctrl+D duplicates the block below it', () => all(duplicateBlocks, [
    ['One\n\nT‸wo\n\nThree', 'One\n\nTwo\n\nT‸wo\n\nThree'],
    ['On‸e', 'One\n\nOn‸e'],
    ['- one\n- tw‸o\n  - in it\n- three', '- one\n- two\n  - in it\n- tw‸o\n  - in it\n- three'],
    ['- one\n  - i‸n it\n- three', '- one\n  - in it\n  - i‸n it\n- three'],
    ['A «word» here', 'A word here\n\nA «word» here'],
    ['O«ne\n\nTw»o\n\nThree', 'One\n\nTwo\n\nO«ne\n\nTw»o\n\nThree'],
    ['> [!NOTE]\n> o‸ne\n\nEnd', '> [!NOTE]\n> one\n>\n> o‸ne\n\nEnd'],
    ['> on‸e\n\nEnd', '> one\n\n> on‸e\n\nEnd'],
    ['‸\nOne', '‸\nOne'],
    // Comments, suggestions and rows with a card elsewhere are not there twice.
    ['‸A {==word==}{#c1} {++new++}{#s1}', 'A {==word==}{#c1} {++new++}{#s1}\n\n‸A word {++new++}'],
    ['<!-- marknote-todo -->\n- [ ] on‸e ^ab12', '<!-- marknote-todo -->\n- [ ] one ^ab12\n- [ ] on‸e'],
]));

test('moving a block, or all that is selected', () => {
    all((v) => moveBlockBy(v, 1), [
        ['O‸ne\n\nTwo\n\nThree', 'Two\n\nO‸ne\n\nThree'],
        ['One\n\nTwo\n\nTh‸ree', 'One\n\nTwo\n\nTh‸ree'],
        ['- on‸e\n- two\n  - in it\n- three', '- two\n  - in it\n- on‸e\n- three'],
        ['O«ne\n\nTw»o\n\nThree\n\nFour', 'Three\n\nO«ne\n\nTw»o\n\nFour'],
        ['- o«ne\n- tw»o\n- three', '- three\n- o«ne\n- tw»o'],
    ]);
    all((v) => moveBlockBy(v, -1), [
        ['One\n\nTwo\n\nTh‸ree', 'One\n\nTh‸ree\n\nTwo'],
        ['One\n\nT«wo\n\nThr»ee', 'T«wo\n\nThr»ee\n\nOne'],
        ['- one\n- t«wo\n  - in it\n- th»ree\n- four', '- t«wo\n  - in it\n- th»ree\n- one\n- four'],
    ]);
});

test('turning a block into another kind, where it is', () => {
    const into = (kind, cases) => all((v) => turnBlock(v, kind), cases);
    into('Text', [
        ['- one\n- t‸wo\n  - in it\n- three', '- one\n\ntwo‸\n\n- in it\n\n- three'],
        ['- one\n  - i‸n it\n- three', '- one\n\n  in it‸\n\n- three'],
        ['One\n\n## He‸ad\n\nTwo', 'One\n\nHead‸\n\nTwo'],
        ['One\n## He‸ad\nTwo', 'One\n\nHead‸\n\nTwo'],
        ['> [!NOTE]\n> - on‸e\n> - two', '> [!NOTE]\n> one‸\n>\n> - two'],
    ]);
    into('Checklist', [
        ['- one\n- t‸wo\n- three', '- one\n- [ ] two‸\n- three'],
        ['One\nt‸wo\n\nThree', '- [ ] One‸\n  two\n\nThree'],
    ]);
    into('Callout', [['One\n\nTw‸o', 'One\n\n> [!NOTE]\n> Two‸']]);
    into('Toggle', [['- on‸e\n  - in it\n- two', '> [!toggle]- one‸\n> - in it\n\n- two']]);
    into('Code block', [['One‸\n\nTwo', '```\nOne‸\n```\n\nTwo']]);
    into('Heading 2', [['## He‸ad', '## He‸ad'], ['| a |\n| - |\n| 1‸ |', '| a |\n| - |\n| 1‸ |'], ['t‸wo\nlines', '## two lines‸']]);
});
