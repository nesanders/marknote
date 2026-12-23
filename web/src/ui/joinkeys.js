// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Backspace at the start of a block and Delete at its end, as on the desktop:
// the text joins the block above (or takes in the one below) with one key,
// whatever Markdown is between the two and not shown (blank lines, "## ", "- ").
// Taking out one line break at a time made other things of the text: right
// under a table it is a row, right above "---" it is a heading.
//
// A heading becomes text first. Tables, code, cards and pictures stay as they
// are, a horizontal line goes. Tab indents list items and code, never text (it
// would become code).

import { ensureSyntaxTree, syntaxTree } from '@codemirror/language';
import { isAttachmentTarget } from '../attachments.js';
import * as Todo from '../todo.js';

const isBlank = (text) => !/[^\s>]/.test(text);
/** What a line of a list or quote, or a heading, begins with. */
const MARKS = /^[\s>]*(?:(?:[-*+]|\d{1,9}[.)])[ \t]+(?:\[[ xX]\][ \t]+)?)*(?:#{1,6}[ \t]+)?/;
const HEADING = /^([\s>]*(?:(?:[-*+]|\d{1,9}[.)])[ \t]+)*)(#{1,6}[ \t]+)/;
const LIST = /^[\s>]*(?:[-*+]|\d{1,9}[.)])[ \t]/;

/** Nothing happens. */
export const STAY = {};

/** What is at a position: 'text', 'rule', or 'other' (what text does not join). */
function kindAt(state, pos, side) {
    const tree = ensureSyntaxTree(state, Math.min(state.doc.length, pos + 1), 100) ?? syntaxTree(state);
    const line = state.doc.lineAt(pos);
    for (let n = tree.resolveInner(pos, side); n; n = n.parent) {
        if (n.name === 'HorizontalRule') return 'rule';
        if (/^(?:Table|FencedCode|CodeBlock|HTMLBlock|CommentBlock|SetextHeading\d|LinkReference)$/.test(n.name)) return 'other';
    }
    const text = line.text.replace(MARKS, '').trim();
    const link = /^!?\[[^\]]*\]\(([^)]*)\)$/.exec(text);
    if (link && (text.startsWith('!') || text.startsWith('[📎') || isAttachmentTarget(link[1]))) return 'other';
    if (text.startsWith('<!--') || /^\$\$|\$\$$/.test(text)) return 'other';
    if (state.doc.length < 200000 || /\[[ xX]\]/.test(line.text)) {
        const all = state.doc.toString();
        if (all.includes('marknote-todo') && Todo.locate(all, line.number - 1)) return 'other';
    }
    return 'text';
}

/** The next line with text on it above (dir -1) or below (1), or null. */
function nextLine(state, line, dir) {
    for (let n = line.number + dir; n >= 1 && n <= state.doc.lines; n += dir) {
        const other = state.doc.line(n);
        if (!isBlank(other.text)) return other;
    }
    return null;
}

/** The change Backspace makes at @p pos, STAY, or null for the editor's own. */
export function joinUp(state, pos) {
    const line = state.doc.lineAt(pos);
    const heading = HEADING.exec(line.text);
    const above = nextLine(state, line, -1);
    const blanks = above ? line.number - above.number - 1 : 0;
    if (heading && blanks < 2 && (pos === line.from || pos === line.from + heading[0].length) && kindAt(state, line.to, -1) === 'text') {
        const from = line.from + heading[1].length;
        return { changes: { from, to: line.from + heading[0].length }, selection: { anchor: from } };
    }
    if (pos !== line.from || isBlank(line.text) || !above || blanks !== 1) return null;
    if (/^(?:`{3}|~{3}|<|\||[ \t]*>)/.test(line.text) || LIST.test(line.text) || kindAt(state, pos, 1) !== 'text') return null;
    const kind = kindAt(state, above.to, -1);
    if (kind === 'other') return STAY;
    if (kind === 'rule') return { changes: { from: above.from, to: line.from }, selection: { anchor: above.from } };
    const from = above.from + above.text.trimEnd().length;
    return { changes: { from, to: pos }, selection: { anchor: from } };
}

/** The change Delete makes at @p pos, STAY, or null for the editor's own. */
export function joinDown(state, pos) {
    const line = state.doc.lineAt(pos);
    if (pos !== line.to || isBlank(line.text) || kindAt(state, pos, -1) !== 'text') return null;
    const below = nextLine(state, line, 1);
    if (!below) return null;
    const blanks = below.number - line.number - 1;
    const marks = MARKS.exec(below.text)[0].length;
    if (blanks > 1 || (blanks === 0 && (marks === 0 || /^[\s>]*$/.test(below.text.slice(0, marks))))) return null;
    const kind = kindAt(state, below.from + marks, 1);
    if (kind === 'other') return STAY;
    if (kind === 'rule') return { changes: { from: pos, to: below.to } };
    // A list that goes on under the text is still a list with a blank line before it.
    const after = below.number < state.doc.lines ? state.doc.line(below.number + 1) : null;
    const apart = after && LIST.test(after.text) && !LIST.test(line.text) && !isBlank(after.text);
    return { changes: [{ from: pos, to: below.from + marks }, ...(apart ? [{ from: below.to, insert: '\n' }] : [])] };
}

/** Whether Tab is to do nothing: only text is selected, no list and no code. */
export function tabStays(state) {
    const tree = syntaxTree(state);
    return state.selection.ranges.every((range) => {
        for (let n = state.doc.lineAt(range.from).number; n <= state.doc.lineAt(range.to).number; ++n) {
            const line = state.doc.line(n);
            for (let node = tree.resolveInner(line.from + /^[\s>]*/.exec(line.text)[0].length, 1); node; node = node.parent) {
                if (/^(?:ListItem|Table|FencedCode|CodeBlock|HTMLBlock|CommentBlock)$/.test(node.name)) return false;
            }
        }
        return true;
    });
}

const run = (make, userEvent) => (view) => {
    const { state } = view;
    const { main } = state.selection;
    const looks = view.dom.classList;
    if (state.readOnly || state.selection.ranges.length > 1 || !main.empty || !looks.contains('cm-live') || looks.contains('cm-suggesting')) return false;
    const spec = make(state, main.head);
    if (!spec) return false;
    if (spec !== STAY) view.dispatch({ ...spec, scrollIntoView: true, userEvent });
    return true;
};

/** (Before indentWithTab, after the keys of callouts.) */
export const tabKey = { key: 'Tab', run: (view) => view.dom.classList.contains('cm-live') && tabStays(view.state) };
export const joinKeys = [{ key: 'Backspace', run: run(joinUp, 'delete.backward') }, { key: 'Delete', run: run(joinDown, 'delete.forward') }];
