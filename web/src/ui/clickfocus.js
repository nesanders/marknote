// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Spell checking of the text that is in the note already. Chromium checks that
// only once the user, not a script, has put the focus in it, and CodeMirror
// sets the focus itself when it handles a click: words that were there before
// were never underlined. So the click that brings the focus is the browser's
// first, and CodeMirror gets it right after, to place the caret. The same for
// the first click after a script set the focus (the toolbar, a menu, a new note).

import { ViewPlugin } from '@codemirror/view';

const byUser = new WeakSet(); // the texts that have the focus from a click
let mouse = false; // (a tap is the browser's anyway)
if (typeof window !== 'undefined') window.addEventListener('pointerdown', (e) => (mouse = e.pointerType === 'mouse'), true);

/**
 * Leaves it to the browser to focus the text, for the mousedown event that does so,
 * and calls then() when it has. False if this is no such event (nothing is done).
 */
export function focusByClick(view, e, then) {
    const { contentDOM } = view;
    if (!mouse || e.button !== 0 || byUser.has(contentDOM) || !e.target.isContentEditable) return false;
    e.stopImmediatePropagation();
    // The caret, and what is dragged over, are CodeMirror's.
    const press = new AbortController();
    for (const type of ['selectstart', 'dragstart']) {
        document.addEventListener(type, (s) => (s.preventDefault(), s.stopImmediatePropagation()), { capture: true, signal: press.signal });
    }
    window.addEventListener('mouseup', () => press.abort(), { capture: true, once: true });
    contentDOM.blur();
    let focused = false;
    contentDOM.addEventListener('focus', () => {
        focused = true;
        byUser.add(contentDOM);
        contentDOM.addEventListener('blur', () => byUser.delete(contentDOM), { once: true });
        queueMicrotask(then);
    }, { once: true });
    // (Should the browser not do it. When it did, the focus may have moved on already, to the find
    // field say, and is not to be taken back: what is typed there would go into the note.)
    setTimeout(() => !focused && contentDOM.isConnected && view.focus());
    return true;
}

const plugin = ViewPlugin.fromClass(class {
    constructor(view) {
        this.dom = view.contentDOM;
        this.down = (e) => focusByClick(view, e, () => e.target.dispatchEvent(new MouseEvent('mousedown', e)));
        this.dom.addEventListener('mousedown', this.down, true);
    }
    destroy() {
        this.dom.removeEventListener('mousedown', this.down, true);
    }
});

export function clickToFocus() {
    return plugin;
}
