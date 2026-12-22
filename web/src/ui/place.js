// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Where a note is scrolled to, as a line of its Markdown and how far below the
// top edge it is: a note stays where it is when it goes from Viewing to Editing
// and back. (Not scrollTop: the editor only measures what is on screen, and
// guesses the height of the rest.)

import { EditorView } from '@codemirror/view';

const linesOf = (el) => el.dataset.sl.split(',').map(Number);

/** The first text on screen in the rendered note; null at its very top. */
export function placeInArticle(article) {
    if (!article || article.scrollTop <= 0) return null;
    const top = article.getBoundingClientRect().top;
    for (const el of article.querySelectorAll('[data-sl]')) {
        const r = el.getBoundingClientRect();
        if (r.height && r.bottom > top + 4) return { line: linesOf(el)[0], offset: r.top - top };
    }
    return null;
}

/** The lines on screen in the editor (not all of them are blocks of the rendered note); null at its very top. */
export function placeInEditor(view) {
    if (!view || view.scrollDOM.scrollTop <= 0) return null;
    const { top, height } = view.scrollDOM.getBoundingClientRect();
    const { doc } = view.state;
    const lines = new Map(); // line → how far below the top edge
    let block = view.lineBlockAtHeight(top + 4 - view.documentTop);
    for (;;) {
        const offset = block.top + view.documentTop - top;
        if (offset > height) break;
        const line = doc.lineAt(block.from);
        if (line.text.trim()) lines.set(line.number - 1, offset);
        if (block.to >= doc.length) break;
        block = view.lineBlockAt(block.to + 1);
    }
    const [line, offset] = lines.entries().next().value ?? [doc.lineAt(block.from).number - 1, 0];
    return { line, offset, lines };
}

/** Scrolls the rendered note to `place`. */
export function goToPlaceInArticle(article, place) {
    const go = (el, offset) => { article.scrollTop += el.getBoundingClientRect().top - article.getBoundingClientRect().top - offset; };
    let before = null;
    for (const el of article.querySelectorAll('[data-sl]')) {
        const [line] = linesOf(el);
        if (place.lines?.has(line)) return go(el, place.lines.get(line));
        if (line > place.line) break;
        before = el;
    }
    if (before) go(before, place.offset);
}

/** Scrolls the editor to `place`, with the caret there. */
export function goToPlaceInEditor(view, place) {
    const { doc } = view.state;
    const { from, to } = doc.line(Math.min(place.line + 1, doc.lines));
    view.dispatch({ selection: { anchor: to }, effects: EditorView.scrollIntoView(from, { y: 'start', yMargin: place.offset }) });
    // (That puts the letters there, which are a little lower than their line begins.)
    view.requestMeasure({
        read: () => view.lineBlockAt(from).top + view.documentTop - view.scrollDOM.getBoundingClientRect().top - place.offset,
        write: (off) => { view.scrollDOM.scrollTop += off; },
    });
}
