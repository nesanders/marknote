// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { ensureSyntaxTree, syntaxTree } from '@codemirror/language';
import { parseMarker } from '../callouts.js';
import { joinChanges } from '../joinlines.js';

/**
 * Ctrl+J: the changes that make one line of the lines of the paragraph with the caret,
 * or of those that are selected. Paragraphs stay apart; code and tables are left alone.
 */
export function linesToJoin(state) {
    const changes = new Map(); // by where they are (two carets may be in one paragraph)
    for (const { from, to, empty } of state.selection.ranges) {
        (ensureSyntaxTree(state, to, 200) ?? syntaxTree(state)).iterate({
            from,
            to,
            enter(node) {
                if (node.name !== 'Paragraph' && node.name !== 'Task') return;
                // (The marker line of a callout is not text.)
                const line = state.doc.lineAt(node.from);
                const marker = node.node.parent?.name === 'Blockquote' && parseMarker(state.sliceDoc(node.from, line.to));
                const start = marker ? line.to + 1 : node.from;
                if (start >= node.to) return;
                const range = empty ? [0, node.to] : [from - start, to - start];
                for (const c of joinChanges(state.sliceDoc(start, node.to), ...range, /[\s>]*/y)) {
                    changes.set(start + c.from, { from: start + c.from, to: start + c.to, insert: c.insert });
                }
            },
        });
    }
    return [...changes.values()];
}
