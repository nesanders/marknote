// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The editor finds the line under the mouse (and where Home and End go) from
// the heights of the lines and blocks it has measured. One that changes its
// size later (an image that loads, a formula or a diagram once it is drawn, a
// font) put everything below it off: a click landed a line further down. So
// they are measured again whenever the text changes its size. (CodeMirror
// measures only when the content's height changed. Its content is at least as
// high as the window by default, which hid the changes in a short note: the
// theme in Editor.jsx turns that off.)
//
// Margins are in no block's height either: app.css (".cm-content > *") takes
// them off every block in the editor and keeps the ones inside it there. For
// room around a block, use padding.

import { ViewPlugin } from '@codemirror/view';

const plugin = ViewPlugin.fromClass(class {
    constructor(view) {
        if (typeof ResizeObserver === 'undefined') return;
        this.seen = new ResizeObserver(() => view.requestMeasure());
        this.seen.observe(view.contentDOM);
    }
    destroy() {
        this.seen?.disconnect();
    }
});

export function keepHeights() {
    return plugin;
}
