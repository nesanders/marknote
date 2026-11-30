// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Comments and suggested edits in the editor (docs/review.md): insertions,
// deletions and comment anchors are coloured; their markers ({++ … ++}{#id})
// are dimmed, and in live mode hidden unless the cursor is on them. The review
// data line at the end of the note is hidden in live mode.

import { StateField } from '@codemirror/state';
import { Decoration, EditorView } from '@codemirror/view';
import * as Review from '../review.js';

const DATA_RE = /^<!-- marknote-review \{.*\} -->$/;

const syntax = Decoration.mark({ class: 'cm-rv-syntax' });
const hidden = Decoration.replace({});
const content = {
    insert: Decoration.mark({ class: 'cm-rv-ins' }),
    delete: Decoration.mark({ class: 'cm-rv-del' }),
    comment: Decoration.mark({ class: 'cm-rv-anchor' }),
    resolved: Decoration.mark({ class: 'cm-rv-anchor cm-rv-resolved' }),
};

function build(state, live) {
    const text = state.doc.toString();
    if (!text.includes('{') && !text.includes('marknote-review')) return Decoration.none;
    const { data } = Review.readData(text);
    const out = [];
    const sel = state.selection.ranges;
    for (const m of Review.parseMarks(text)) {
        const near = sel.some((r) => r.to >= m.start && r.from <= m.end);
        const deco = live && !near ? hidden : syntax;
        const kind = m.type === 'comment' && m.id && data.comments?.[m.id]?.status === 'resolved' ? 'resolved' : m.type;
        out.push(deco.range(m.start, m.from));
        out.push(content[kind].range(m.from, m.to));
        out.push(deco.range(m.to, m.end));
    }
    const { line } = Review.readData(text);
    if (line >= 0) {
        const l = state.doc.line(line + 1);
        if (DATA_RE.test(l.text)) {
            if (live && !sel.some((r) => r.to >= l.from && r.from <= l.to)) out.push(Decoration.replace({ block: true }).range(l.from, l.to));
            else out.push(Decoration.mark({ class: 'cm-rv-data' }).range(l.from, l.to));
        }
    }
    return Decoration.set(out, true);
}

/** The editor extension; `live` hides markers away from the cursor. */
export function reviewMarks(live) {
    const field = StateField.define({
        create: (state) => build(state, live),
        update: (value, tr) => (tr.docChanged || tr.selection ? build(tr.state, live) : value),
        provide: (f) => EditorView.decorations.from(f),
    });
    return field;
}

/** The marker (comment or suggestion) with this ref, for scrolling to it. */
export function findRef(text, ref) {
    return Review.parseMarks(text).find((m) => m.ref === ref) ?? null;
}
