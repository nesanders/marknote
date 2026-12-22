// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The space between blocks while a note is edited: what it is when the note is
// shown, not a line of text for each blank line of the Markdown.
//
// A blank line between two blocks gets the height of the gap the two have in
// the rendered note, from the same numbers (app.css, "Space between blocks").
// Blocks without a blank line between them ("## Title" right above its text)
// get it as room above the second. The blank line the caret is on is a line to
// type in, so it is as high as any other.

import { ensureSyntaxTree, syntaxTree } from '@codemirror/language';
import { StateField } from '@codemirror/state';
import { Decoration, EditorView } from '@codemirror/view';
import { findBlocks } from '../todo.js';
import { callouts } from './calloutedit.js';

const LISTS = new Set(['BulletList', 'OrderedList']);
/** Of a quote or a list item: not blocks. */
const MARKS = new Set(['QuoteMark', 'ListMark', 'TaskMarker']);
/** The kinds that are lines of text here (the others are drawn, or may be). */
const TEXT = new Set(['p', 'h1', 'h2', 'h3', 'h4', 'title', 'list', 'item', 'quote', 'toggle']);

/** A line with nothing on it, a quote's ("> ") too. */
export const isBlank = (text) => !/[^\s>]/.test(text);

/** The callout or toggle a quote is, if it is one. */
const calloutOf = (state, node) => {
    const at = state.doc.lineAt(node.from).number;
    return state.field(callouts, false)?.quotes.find((q) => q.first === at && q.item?.lineFrom + q.item?.outer.length === node.from)?.item;
};

/** What a block is, for the space around it: the names in app.css. */
function kindOf(state, node, first) {
    const { name } = node;
    const heading = /^(?:ATX|Setext)Heading(\d)$/.exec(name);
    if (heading) return first && heading[1] === '1' ? 'title' : `h${Math.min(4, +heading[1])}`;
    if (LISTS.has(name)) return 'list';
    switch (name) {
    case 'ListItem': return 'item';
    case 'Blockquote': {
        const item = calloutOf(state, node);
        return !item ? 'quote' : item.kind === 'toggle' ? 'toggle' : 'callout';
    }
    case 'HorizontalRule': return 'hr';
    case 'Table': return 'table';
    case 'CodeBlock': return 'code';
    case 'FencedCode': {
        const info = node.getChild('CodeInfo');
        return info && state.sliceDoc(info.from, info.to).trim() === 'mermaid' ? 'diagram' : 'code';
    }
    case 'HTMLBlock':
    case 'CommentBlock': {
        const text = state.sliceDoc(node.from, Math.min(node.to, node.from + 40));
        const block = /^<!--\s*marknote-(todo|db|action)/.exec(text);
        return block ? block[1] : 'html';
    }
    default: {
        const text = state.sliceDoc(node.from, Math.min(node.to, node.from + 4)) + state.sliceDoc(Math.max(node.from, node.to - 2), node.to);
        if (/^\[📎/u.test(text)) return 'card';
        if (/^!\[/.test(text) && node.firstChild?.name === 'Image' && node.firstChild.to >= node.to) return 'image';
        if (/^\$\$/.test(text) && /\$\$$/.test(text)) return 'math';
        return 'p';
    }
    }
}

function build(state) {
    const doc = state.doc;
    const decos = [];
    const lines = (cls, n) => decos.push(Decoration.line({ class: cls }).range(doc.line(n).from));
    // (Selecting: the lines keep their heights while the selection moves over them.)
    const typing = new Set(state.selection.ranges.map((r) => doc.lineAt(r.anchor).number));
    const tree = ensureSyntaxTree(state, doc.length, 250) ?? syntaxTree(state);

    /** The last line with something on it of a block. */
    const lastLine = (node) => {
        let n = doc.lineAt(Math.min(node.to, doc.length)).number;
        const first = doc.lineAt(node.from).number;
        while (n > first && isBlank(doc.line(n).text)) n -= 1;
        return n;
    };

    /** The space between a block and the next one in the same place. */
    const between = (a, b) => {
        const end = lastLine(a);
        const start = doc.lineAt(b.from).number;
        const inList = b.kind === 'item' || (b.kind === 'list' && a.inItem);
        const gap = inList ? 'cm-a-item cm-b-item' : `cm-a-${a.kind} cm-b-${b.kind}`;
        if (start - end > 1) {
            for (let n = end + 1; n < start; ++n) {
                if (!typing.has(n)) lines(n === end + 1 ? `cm-gap ${gap}` : 'cm-gap cm-gap-more', n);
            }
        } else if (start > end) {
            if (inList) lines('cm-item-next', start);
            else if (TEXT.has(b.kind)) lines(`cm-tight ${gap}`, start);
            else if (TEXT.has(a.kind)) lines(`cm-tight-end ${gap}`, end);
        }
    };

    // A to-do block is several blocks of the Markdown (its marker, lists, HTML), and a database two.
    const todos = findBlocks(doc.toString()).map((t) => ({ from: doc.line(t.start + 1).from, to: doc.line(t.end).to, items: [...t.open, ...t.done].map((it) => it.line + 1) }));
    const blocksIn = (parent, top) => {
        const out = [];
        for (let node = parent.firstChild; node; node = node.nextSibling) {
            if (MARKS.has(node.name) || node.from >= node.to) continue;
            const last = out.at(-1);
            if (last?.kind === 'todo' && node.from < last.to) continue;
            const block = { from: node.from, to: node.to, kind: kindOf(state, node, top && !last), node };
            const todo = block.kind === 'todo' && todos.find((t) => t.from === doc.lineAt(node.from).from);
            if (todo) {
                block.to = todo.to;
                for (const n of todo.items) lines('cm-item-next', n);
            }
            if (last?.kind === 'db' && node.name === 'Table') last.to = node.to;
            else out.push(block);
        }
        return out;
    };
    const walk = (parent, top) => {
        let last = null;
        const item = parent.name === 'Blockquote' ? calloutOf(state, parent) : null;
        for (const block of blocksIn(parent, top)) {
            if (item && block.from === item.from && lastLine(block) === item.line) {
                // Its marker line alone, or its title: the room under that is its own (app.css).
                const next = block.node.nextSibling;
                for (let n = item.line + 1; next && n < doc.lineAt(next.from).number; ++n) if (!typing.has(n)) lines('cm-gap', n);
                continue;
            }
            block.inItem = parent.name === 'ListItem';
            if (last) between(last, block);
            if (block.kind === 'title') lines('cm-title', doc.lineAt(block.from).number);
            const { name } = block.node;
            if (LISTS.has(name) || name === 'ListItem' || name === 'Blockquote') walk(block.node, false);
            last = block;
        }
    };
    walk(tree.topNode, true);

    return Decoration.set(decos, true);
}

const field = StateField.define({
    create: build,
    update(value, tr) {
        return tr.docChanged || tr.selection || syntaxTree(tr.startState) !== syntaxTree(tr.state) || tr.startState.field(callouts, false) !== tr.state.field(callouts, false) ? build(tr.state) : value;
    },
    provide: (f) => EditorView.decorations.from(f),
});

/** The editor extension (live mode only). */
export function blockGaps() {
    return field;
}
