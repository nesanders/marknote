// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Typing over a selection replaces the selection, exactly.
//
// CodeMirror lets the browser change the page and works out from that what was
// replaced. With text in the selection that is not on the page (the hidden
// syntax of comments and suggestions), or a selection that starts or ends with
// the letter typed, it can get that wrong: a letter went elsewhere, and
// markers were cut in two. Here the change is made from the editor's own
// selection instead. The same goes for a caret right beside hidden syntax,
// where the page cannot tell which side of it the text belongs on.

import { EditorView } from '@codemirror/view';

function besideHidden(view, pos) {
    let found = false;
    for (const get of view.state.facet(EditorView.atomicRanges)) {
        get(view).between(pos, pos, (from, to) => {
            if (from < to) found = true;
            return !found;
        });
        if (found) break;
    }
    return found;
}

/** Makes `text` typed at the selection a change; true when done (or taken by an input handler: brackets, slash commands). */
export function typeText(view, text) {
    const { state } = view;
    const { from, to } = state.selection.main;
    const make = () => state.update(state.replaceSelection(text), { userEvent: 'input.type', scrollIntoView: true });
    if (!state.facet(EditorView.inputHandler).some((h) => h(view, from, to, text, make))) view.dispatch(make());
    return true;
}

export const typeOver = EditorView.domEventHandlers({
    beforeinput(e, view) {
        // Input methods compose in the page: those stay as they are.
        if (e.inputType !== 'insertText' || !e.data || !e.cancelable || e.isComposing || view.composing || view.state.readOnly) return false;
        const { main, ranges } = view.state.selection;
        if (ranges.every((r) => r.empty) && !besideHidden(view, main.head)) return false;
        return typeText(view, e.data);
    },
});
