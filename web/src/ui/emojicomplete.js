// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// ":" emoji shortcodes in the editor (docs/pages.md): a pop-up of matches,
// and ":tada:" typed in full becomes 🎉.

import { EditorView } from '@codemirror/view';
import { syntaxTree } from '@codemirror/language';
import { loadEmoji, matchEmoji, emojiFor } from '../emoji.js';

const BEFORE = /(?:^|[\s([{"'“‘])(:[a-z0-9_+-]{2,})$/i;

/** Whether pos is in code or a URL (no emoji offered there). */
function inCode(state, pos) {
    for (let n = syntaxTree(state).resolveInner(pos, -1); n; n = n.parent) {
        if (/^(InlineCode|FencedCode|CodeBlock|CodeText|URL|Autolink|HTMLBlock|CommentBlock)$/.test(n.name)) return true;
    }
    return false;
}

/** The completion source for the editor's autocomplete. */
export function emojiSource(context) {
    const line = context.state.doc.lineAt(context.pos);
    const m = BEFORE.exec(context.state.sliceDoc(line.from, context.pos));
    if (!m || inCode(context.state, context.pos) || context.view?.dom.classList.contains('cm-source')) return null;
    const from = context.pos - m[1].length;
    const query = m[1].slice(1);
    const make = () => ({
        from,
        filter: false,
        options: matchEmoji(query).map((x, i) => ({
            label: `:${x.code}:`,
            displayLabel: `${x.emoji}  :${x.code}:`,
            detail: x.name,
            type: 'emoji',
            boost: -i,
            apply: (view, _c, f, to) => view.dispatch({ changes: { from: f, to, insert: x.emoji }, selection: { anchor: f + x.emoji.length }, userEvent: 'input.complete' }),
        })),
    });
    // The list loads on first use.
    return emojiFor('smile') === null ? loadEmoji().then(make) : make();
}

/** ":tada:" typed in full: the emoji right away. */
export const emojiShortcodes = EditorView.inputHandler.of((view, from, to, text) => {
    if (text !== ':' || from !== to) return false;
    const line = view.state.doc.lineAt(from);
    const m = /(?:^|[\s([{"'“‘]):([a-z0-9_+-]{2,})$/i.exec(view.state.sliceDoc(line.from, from));
    if (!m || inCode(view.state, from) || view.dom.classList.contains('cm-source')) return false;
    const emoji = emojiFor(m[1]);
    if (!emoji) return false;
    const start = from - m[1].length - 1;
    view.dispatch({ changes: { from: start, to: from, insert: emoji }, selection: { anchor: start + emoji.length }, userEvent: 'input.type' });
    return true;
});
