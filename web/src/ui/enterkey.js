// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Enter starts a new paragraph, as on the desktop: a blank line goes in with
// it. One line break alone is none in Markdown: the two lines are the same
// paragraph, and shown as one. Shift+Enter breaks the line and stays in the
// paragraph (two spaces and a line break, which is shown as one).
//
// Lists, tables, code and formulas over several lines keep their own Enter
// (false here: the editor's own goes on, which continues a list).

import { ensureSyntaxTree, syntaxTree } from '@codemirror/language';

const HEADING = /^(?:ATX|Setext)Heading\d$/;

/** The paragraph or heading at a position, and what it is in ('' for the note itself, or "quote", "list"). */
function blockAt(state, pos) {
    const tree = ensureSyntaxTree(state, Math.min(state.doc.length, pos + 1), 100) ?? syntaxTree(state);
    for (const side of [-1, 1]) {
        for (let n = tree.resolveInner(pos, side); n; n = n.parent) {
            if (n.name !== 'Paragraph' && n.name !== 'Task' && !HEADING.test(n.name)) continue;
            if (pos < n.from || pos > n.to) break;
            let place = '';
            for (let p = n.parent; p; p = p.parent) {
                if (p.name === 'ListItem') place = 'list';
                else if (p.name === 'Blockquote') place ||= 'quote';
            }
            return { node: n, place };
        }
    }
    return null;
}

/** What a further line of a block begins with: its quotes' marks, and spaces for its list's. */
function prefixOf(state, block) {
    const line = state.doc.lineAt(block.node.from);
    return line.text.slice(0, block.node.from - line.from).replace(/[^>\s]/g, ' ');
}

/** Whether a position is between the "$$" of a formula over several lines. */
const inFormula = (state, block, pos) => (state.sliceDoc(block.node.from, pos).match(/\$\$/g) ?? []).length % 2 === 1;

/** The change Enter makes for the range [from, to), or null for the editor's own. */
export function paragraphBreak(state, from, to) {
    const block = blockAt(state, from);
    if (!block || block.place === 'list' || block.node.name === 'Task') return null;
    const line = state.doc.lineAt(from);
    if (!/[^\s>]/.test(line.text) || inFormula(state, block, from)) return null;
    const prefix = block.place === 'quote' ? prefixOf(state, block) : '';
    let start = from;
    while (start > line.from && /[ \t]/.test(state.sliceDoc(start - 1, start))) start -= 1;
    let end = to;
    const last = state.doc.lineAt(to);
    while (end < last.to && /[ \t]/.test(state.sliceDoc(end, end + 1))) end += 1;
    const blank = prefix.trimEnd();
    const insert = `\n${blank}\n${prefix}`;
    // Before text that goes on under it (the same paragraph, or one right below): a blank line there too.
    const next = end === last.to && last.number < state.doc.lines ? state.doc.line(last.number + 1) : null;
    const goesOn = next && /[^\s>]/.test(next.text) && blockAt(state, next.from + /^[\s>]*/.exec(next.text)[0].length)?.node.name === 'Paragraph';
    return { changes: { from: start, to: end, insert: insert + (goesOn ? `\n${blank}` : '') }, selection: { anchor: start + insert.length } };
}

/** The change Shift+Enter makes for the range [from, to), or null for the editor's own. */
export function lineBreak(state, from, to) {
    const block = blockAt(state, from);
    if (!block || HEADING.test(block.node.name)) return null;
    const line = state.doc.lineAt(from);
    if (!/[^\s>]/.test(line.text) || inFormula(state, block, from)) return null;
    let start = from;
    while (start > line.from && /[ \t]/.test(state.sliceDoc(start - 1, start))) start -= 1;
    const insert = `  \n${prefixOf(state, block)}`;
    return { changes: { from: start, to, insert }, selection: { anchor: start + insert.length } };
}

const run = (make) => (view) => {
    const { state } = view;
    if (state.readOnly || state.selection.ranges.length > 1 || !view.dom.classList.contains('cm-live')) return false;
    const { from, to } = state.selection.main;
    const spec = make(state, from, to);
    if (!spec) return false;
    view.dispatch({ ...spec, scrollIntoView: true, userEvent: 'input' });
    return true;
};

export const enterKeys = [{ key: 'Enter', run: run(paragraphBreak), shift: run(lineBreak) }];
