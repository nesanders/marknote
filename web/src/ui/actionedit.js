// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Action cards in the live editor: the marker line shows as the card
// (./actioncards.js) until the cursor moves onto it, then as source.

import { Prec, RangeSetBuilder, StateField } from '@codemirror/state';
import { Decoration, EditorView, WidgetType } from '@codemirror/view';
import { parseCardLine, findCards } from '../actions.js';
import { mountCard, hubFor } from './actioncards.js';

class CardWidget extends WidgetType {
    constructor(line, get) {
        super();
        this.line = line; // the marker line as written
        this.get = get;
    }
    eq(o) {
        return o.line === this.line;
    }
    toDOM(view) {
        const el = document.createElement('div');
        el.className = 'cm-action-host'; // room around the card (no margins: heights.js)
        const box = el.appendChild(document.createElement('div'));
        box.className = 'cm-action';
        const env = this.get();
        const card = parseCardLine(this.line);
        if (!env || !card) return el;
        el._card = mountCard(box, {
            library: env.library,
            ctx: env.ctx,
            card,
            // The card's line now (the note may have changed above it).
            line: () => view.state.doc.lineAt(view.posAtDOM(el)).number - 1,
            onResize: () => view.requestMeasure(),
        });
        return el;
    }
    destroy(el) {
        el._card?.destroy();
    }
    ignoreEvent() {
        return true;
    }
}

/** The editor extension (live mode only). `get()` gives {library, ctx} for the open note. */
export function actionCards(get) {
    const build = (state) => {
        const builder = new RangeSetBuilder();
        const doc = state.doc;
        const text = doc.toString();
        if (!text.includes('marknote-action')) return builder.finish();
        for (const card of findCards(text)) {
            const line = doc.line(card.start + 1);
            if (state.selection.ranges.some((r) => r.to >= line.from && r.from <= line.to)) continue;
            builder.add(line.from, line.to, Decoration.replace({ widget: new CardWidget(line.text, get), block: true }));
        }
        return builder.finish();
    };
    const field = StateField.define({
        create: (state) => build(state),
        update: (value, tr) => (tr.docChanged || tr.selection ? build(tr.state) : value),
        provide: (f) => EditorView.decorations.from(f),
    });
    // A card whose list is in this very note follows what is typed here, not the saved text.
    const follow = EditorView.updateListener.of((u) => {
        const env = get();
        if (u.docChanged && env) hubFor(env.library).pokeSelf(env.ctx.noteId);
    });
    return [Prec.high(field), follow];
}
