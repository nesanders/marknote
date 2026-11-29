// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Database blocks in the live editor: the block shows as its interactive
// table (./DatabaseView.jsx) until the cursor moves into it, then as source.

import { render } from 'preact';
import { Prec, RangeSetBuilder, StateField } from '@codemirror/state';
import { Decoration, EditorView, WidgetType } from '@codemirror/view';
import * as Database from '../database.js';
import { DatabaseView } from './DatabaseView.jsx';
import { dispatchBody } from './todoedit.js';

class DatabaseWidget extends WidgetType {
    constructor(markdown, line) {
        super();
        this.markdown = markdown;
        this.line = line;
    }
    eq(o) {
        return o.markdown === this.markdown && o.line === this.line;
    }
    toDOM(view) {
        const el = document.createElement('div');
        el.className = 'cm-db';
        const onOp = (op) => {
            // The block's line now (the note may have changed above it).
            const line = view.state.doc.lineAt(view.posAtDOM(el)).number - 1;
            const body = Database.apply(view.state.doc.toString(), { ...op, line });
            if (body !== null) dispatchBody(view, body);
        };
        render(<DatabaseView markdown={this.markdown} line={this.line} onOp={onOp} />, el);
        return el;
    }
    destroy(el) {
        render(null, el);
    }
    ignoreEvent() {
        return true;
    }
}

function build(state) {
    const builder = new RangeSetBuilder();
    const doc = state.doc;
    for (const db of Database.findBlocks(doc.toString())) {
        const from = doc.line(db.start + 1).from;
        const to = doc.line(db.end).to;
        if (state.selection.ranges.some((r) => r.to >= from && r.from <= to)) continue;
        builder.add(from, to, Decoration.replace({ widget: new DatabaseWidget(doc.sliceString(from, to), db.start), block: true }));
    }
    return builder.finish();
}

const decorations = StateField.define({
    create: (state) => build(state),
    update: (value, tr) => (tr.docChanged || tr.selection ? build(tr.state) : value),
    provide: (f) => EditorView.decorations.from(f),
});

/** Whether `pos` is in a database block (live preview leaves those tables alone). */
export function inDatabase(state, pos) {
    const n = state.doc.lineAt(pos).number - 1;
    return Database.findBlocks(state.doc.toString()).some((b) => n >= b.start && n < b.end);
}

/** The editor extension (live mode only). */
export function databaseBlocks() {
    return Prec.high(decorations);
}
