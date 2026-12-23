// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Home and End (with Shift: selecting) go to the start and end of the row the
// caret is on, as wrapped on screen; from there, of the whole line.
//
// CodeMirror's own look up what is at the window's edge at the caret's height.
// That is another row when a block above was measured wrongly, or beside
// something taller than the text (a formula). These compare where the line's
// own characters are, so they cannot leave it.

import { EditorSelection } from '@codemirror/state';
import { Direction, EditorView } from '@codemirror/view';

/** Where a row starts or ends: the furthest position from `head` shown on the same row. */
export function rowEdge(view, head, assoc, forward) {
    const line = view.state.doc.lineAt(head);
    const edge = EditorSelection.cursor(forward ? line.to : line.from, forward ? -1 : 1);
    const row = view.coordsAtPos(head, assoc < 0 ? -1 : 1) ?? view.coordsAtPos(head, -1);
    if (!row) return edge;
    const slack = (row.bottom - row.top) / 3; // rows overlap a little, and a formula is taller
    const onRow = (pos) => {
        const c = view.coordsAtPos(pos, forward ? -1 : 1);
        return !c || (forward ? c.top < row.bottom - slack : c.bottom > row.top + slack);
    };
    // Positions further on are on the same row or a later one: look in halves.
    let near = head;
    let far = forward ? line.to : line.from;
    if (onRow(far)) return edge;
    while (Math.abs(far - near) > 1) {
        const mid = (near + far) >> 1;
        if (onRow(mid)) near = mid;
        else far = mid;
    }
    return EditorSelection.cursor(near, forward ? -1 : 1);
}

function edgeFor(view, range, forward) {
    const { state } = view;
    const line = state.doc.lineAt(range.head);
    let to = rowEdge(view, range.head, range.assoc, forward);
    // Already there: the whole line's start or end.
    if (to.head === range.head) to = EditorSelection.cursor(forward ? line.to : line.from, forward ? -1 : 1);
    if (!forward && to.head === line.from) {
        // Indented, in a quote or a list, or a heading: to the text first, then to the very start.
        // (So Shift+Home selects the text alone, and what replaces it is still an item or a heading.)
        const indent = /^[\s>]*(?:(?:[-*+]|\d{1,9}[.)])[ \t]+(?:\[[ xX]\][ \t]+)?)?(?:#{1,6}[ \t]+)?/.exec(line.text)[0].length;
        if (indent && indent < line.length && range.head !== line.from + indent) to = EditorSelection.cursor(line.from + indent, 1);
    }
    return to;
}

/** Out of hidden text (the syntax of comments and suggestions), towards where the caret was going. */
function outOfHidden(view, to, forward) {
    for (const get of view.state.facet(EditorView.atomicRanges)) {
        get(view).between(to.head, to.head, (from, end) => {
            if (from < to.head && to.head < end) to = EditorSelection.cursor(forward ? end : from, forward ? -1 : 1);
        });
    }
    return to;
}

function goTo(forward, extend) {
    return (view) => {
        const { state } = view;
        // Right-to-left and mixed text: CodeMirror's own.
        if (state.selection.ranges.some((r) => {
            const line = state.doc.lineAt(r.head);
            return view.textDirectionAt(line.from) !== Direction.LTR || view.bidiSpans(line).length > 1;
        })) return false;
        const ranges = state.selection.ranges.map((range) => {
            // A selection without a direction (a double click, Select All) is extended from its far end.
            const r = extend && range.undirectional && (range.head >= range.anchor) !== forward ? EditorSelection.range(range.head, range.anchor) : range;
            const to = outOfHidden(view, edgeFor(view, r, forward), forward);
            return extend ? EditorSelection.range(r.anchor, to.head, undefined, undefined, to.assoc) : to;
        });
        const selection = EditorSelection.create(ranges, state.selection.mainIndex);
        if (!selection.eq(state.selection, true)) view.dispatch({ selection, scrollIntoView: true, userEvent: 'select' });
        return true;
    };
}

export const rowKeys = [
    { key: 'Home', run: goTo(false, false), shift: goTo(false, true), preventDefault: true },
    { key: 'End', run: goTo(true, false), shift: goTo(true, true), preventDefault: true },
    { mac: 'Cmd-ArrowLeft', run: goTo(false, false), shift: goTo(false, true), preventDefault: true },
    { mac: 'Cmd-ArrowRight', run: goTo(true, false), shift: goTo(true, true), preventDefault: true },
];
