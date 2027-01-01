// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Enter and Tab pick what the "/" and ":" menus offer first, however quickly
// they follow: the menu itself opens a moment after the last letter, and takes
// no keys right after that.

import { keymap } from '@codemirror/view';
import { Prec } from '@codemirror/state';
import { CompletionContext, acceptCompletion, autocompletion, closeCompletion, completionStatus } from '@codemirror/autocomplete';

/** The keys for menus from these completion sources. */
export function menuKeys(sources) {
    const pick = (view) => {
        const { state } = view;
        const status = completionStatus(state);
        if (status === 'active') return acceptCompletion(view);
        // (Not when it was closed with Escape.)
        if (status !== 'pending' || state.readOnly || !state.selection.main.empty) return false;
        const pos = state.selection.main.head;
        for (const source of sources) {
            const found = source(new CompletionContext(state, pos, false, view));
            const first = found?.options?.[0];
            if (!first) continue;
            closeCompletion(view);
            first.apply(view, first, found.from, pos);
            return true;
        }
        return false;
    };
    return [autocompletion({ interactionDelay: 0 }), Prec.highest(keymap.of([{ key: 'Enter', run: pick }, { key: 'Tab', run: pick }]))];
}
