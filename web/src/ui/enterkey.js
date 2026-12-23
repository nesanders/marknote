// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Enter starts a new paragraph, as on the desktop: a blank line goes in with
// it. One line break alone is none in Markdown: the two lines are the same
// paragraph, and shown as one. Shift+Enter breaks the line and stays in the
// paragraph (two spaces and a line break, which is shown as one).
//
// Lists, tables, code and formulas over several lines keep their own Enter
// (false here: the editor's own goes on, which continues a list). In an empty
// list item it leaves the list, with a blank line: right under the last item,
// what is typed next would be a part of it.

import { ensureSyntaxTree, syntaxTree } from '@codemirror/language';
import { insertNewlineContinueMarkupCommand } from '@codemirror/lang-markdown';
import * as Todo from '../todo.js';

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

/** The change Enter makes in an empty item of a list that is in no other list, or null. */
export function leaveList(state, from, to) {
    const line = state.doc.lineAt(from);
    const m = /^([\s>]*)(?:[-*+]|\d{1,9}[.)])[ \t]+(?:\[[ xX]\][ \t]*)?$/.exec(line.text);
    if (!m || to !== from || from < line.from + m[1].length) return null;
    // A to-do block goes on after its open items (Done): out of all of it.
    const end = Todo.locate(state.doc.toString(), line.number - 1)?.block.end ?? 0;
    let depth = 0;
    for (let n = (ensureSyntaxTree(state, line.to, 100) ?? syntaxTree(state)).resolveInner(line.from + m[1].length, 1); n; n = n.parent) if (n.name === 'ListItem') depth += 1;
    if (depth !== 1) return null;
    const blank = m[1].trimEnd();
    const text = (n) => n >= 1 && n <= state.doc.lines && /[^\s>]/.test(state.doc.line(n).text);
    if (end > line.number) {
        const last = state.doc.line(end);
        const gone = line.to + 1 - line.from;
        return { changes: [{ from: line.from, to: line.to + 1 }, { from: last.to, insert: `\n\n${text(end + 1) ? '\n' : ''}` }], selection: { anchor: last.to - gone + 2 } };
    }
    const pre = text(line.number - 1) ? `${blank}\n` : '';
    const insert = pre + m[1];
    return { changes: { from: line.from, to: line.to, insert: insert + (text(line.number + 1) ? `\n${blank}` : '') }, selection: { anchor: line.from + insert.length } };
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

/** (An empty item of a list in another one goes one level up.) */
const continueMarkup = insertNewlineContinueMarkupCommand({ nonTightLists: false });

/** Enter over a selection in a list item: that goes, and what is after it is the next item (an empty one too). */
export function splitItem(state, from, to) {
    const line = state.doc.lineAt(from);
    const m = /^([\s>]*)([-*+]|(\d{1,9})([.)]))([ \t]+)(\[[ xX]\][ \t]+)?/.exec(line.text);
    if (from === to || to > line.to || !m || from < line.from + m[0].length) return null;
    const mark = m[3] ? `${+m[3] + 1}${m[4]}` : m[2];
    const insert = `\n${m[1]}${mark}${m[5]}${m[6] ? '[ ] ' : ''}`;
    const rest = /^[ \t]*/.exec(state.sliceDoc(to, line.to))[0].length;
    return { changes: { from, to: to + rest, insert }, selection: { anchor: from + insert.length } };
}

export const enterKeys = [{ key: 'Enter', run: (view) => run(paragraphBreak)(view) || run(splitItem)(view) || run(leaveList)(view) || (view.dom.classList.contains('cm-live') && !view.state.readOnly && continueMarkup(view)), shift: run(lineBreak) }];
