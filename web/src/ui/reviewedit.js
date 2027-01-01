// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Comments and suggested edits in the editor (docs/review.md): insertions,
// deletions and comment anchors are coloured; their markers ({++ … ++}{#id})
// are dimmed in the source view and hidden in live mode, where edits keep them
// whole (directEditing). The review data line is hidden in live mode.
//
// Coloured text (docs/colors.md) is in here too: the tags around it are hidden and
// kept whole in the same way.

import { Annotation, EditorSelection, Facet, Prec, RangeSet, StateField, EditorState, Transaction } from '@codemirror/state';
import { Decoration, EditorView } from '@codemirror/view';
import { SearchQuery, setSearchQuery } from '@codemirror/search';
import * as Review from '../review.js';
import { nameOf } from '../colors.js';

const DATA_RE = /^<!-- marknote-review \{.*\} -->$/;

const syntax = Decoration.mark({ class: 'cm-rv-syntax' });
/** Whether suggesting mode is on (then markers stay hidden at the cursor too, and the caret steps over them). */
const suggestingOn = Facet.define({ combine: (v) => v.some(Boolean) });
const hidden = Decoration.replace({});
const content = {
    insert: Decoration.mark({ class: 'cm-rv-ins' }),
    delete: Decoration.mark({ class: 'cm-rv-del' }),
    comment: Decoration.mark({ class: 'cm-rv-anchor' }),
    resolved: Decoration.mark({ class: 'cm-rv-anchor cm-rv-resolved' }),
};

const TAGS = /<span/i;
/** Whether a text can have anything in it that is hidden here. */
const hasMarks = (text) => text.includes('{') || TAGS.test(text);

const colored = new Map(); // decorations, by their classes
function coloredAs({ color, back }) {
    const cls = [color && `md-text-${nameOf(color)}`, back && `md-back-${nameOf(back)}`].filter(Boolean).join(' ');
    if (!colored.has(cls)) colored.set(cls, Decoration.mark({ class: cls }));
    return colored.get(cls);
}

function build(state, live, hiddenOnly = false) {
    const text = state.doc.toString();
    if (!hasMarks(text) && !text.includes('marknote-review')) return Decoration.none;
    const always = live; // hidden in every mode, as in Google Docs (docs/review.md)
    const { data } = Review.readData(text);
    const out = [];
    const sel = state.selection.ranges;
    for (const m of Review.editMarks(text)) {
        const near = sel.some((r) => r.to >= m.start && r.from <= m.end);
        const deco = live && (!near || always) ? hidden : syntax;
        if (hiddenOnly) {
            if (deco === hidden) out.push(hidden.range(m.start, m.from), hidden.range(m.to, m.end));
            continue;
        }
        const kind = m.type === 'comment' && m.id && data.comments?.[m.id]?.status === 'resolved' ? 'resolved' : m.type;
        out.push(deco.range(m.start, m.from));
        if (m.from < m.to) out.push((content[kind] ?? coloredAs(m)).range(m.from, m.to));
        out.push(deco.range(m.to, m.end));
    }
    const { line } = Review.readData(text);
    if (line >= 0 && !hiddenOnly) {
        const l = state.doc.line(line + 1);
        if (DATA_RE.test(l.text)) {
            if (live && !sel.some((r) => r.to >= l.from && r.from <= l.to)) out.push(Decoration.replace({ block: true }).range(l.from, l.to));
            else out.push(Decoration.mark({ class: 'cm-rv-data' }).range(l.from, l.to));
        }
    }
    return Decoration.set(out, true);
}

/** What is copied has no half of a marker, or of the tags of a color, in it. */
const copying = EditorView.clipboardOutputFilter.of((text, state) => {
    const { main, ranges } = state.selection;
    if (ranges.length > 1 || main.empty || !/[{}<]/.test(text)) return text;
    return Review.copyText(state.doc.toString(), main.from, main.to).replaceAll('\n', state.lineBreak);
});

/** Find (Ctrl+F) looks in the text people see, not in what is hidden. */
const finding = EditorState.transactionFilter.of((tr) => {
    if (!tr.effects.some((e) => e.is(setSearchQuery) && !e.value.test)) return tr;
    let of = null; // the document the places are of
    let syntax = [];
    const test = (match, state, from, to) => {
        if (state.doc !== of) {
            of = state.doc;
            const text = of.toString();
            syntax = hasMarks(text) ? Review.editMarks(text).flatMap((m) => [[m.start, m.from], [m.to, m.end]]) : [];
        }
        return !syntax.some(([a, b]) => a < to && b > from);
    };
    const effects = tr.effects.map((e) => {
        if (!e.is(setSearchQuery) || e.value.test) return e;
        const { search, caseSensitive, literal, regexp, replace, wholeWord } = e.value;
        return setSearchQuery.of(new SearchQuery({ search, caseSensitive, literal, regexp, replace, wholeWord, test }));
    });
    return { changes: tr.changes, selection: tr.selection, effects, scrollIntoView: tr.scrollIntoView };
});

const bodyEnds = new WeakMap(); // of a document
/** Where a note as people see it ends: before the hidden review data line and the blank line over it; null without one. */
function bodyEnd(doc) {
    if (!bodyEnds.has(doc)) {
        let end = null;
        // (It is the last line with anything in it.)
        for (let n = doc.lines; n > 0; --n) {
            const line = doc.line(n);
            if (DATA_RE.test(line.text)) end = Math.max(0, line.from - (n > 2 && !doc.line(n - 1).text ? 2 : 1));
            if (line.text.trim()) break;
        }
        bodyEnds.set(doc, end);
    }
    return bodyEnds.get(doc);
}
/** Where the note ends as it is shown in the editor. */
export const visibleEnd = (state) => (state.field(live, false) ? bodyEnd(state.doc) : null) ?? state.doc.length;

/**
 * The review data line is not shown, so nothing is typed or deleted there (all comments would be
 * gone with a few Backspaces), and the caret does not go there or behind it.
 */
const keepData = EditorState.transactionFilter.of((tr) => {
    // (What is done to a note as a whole, as by a sync, comes as "input.todo", ./todoedit.js: that can change the line.)
    const typed = ['input', 'delete', 'move'].some((e) => tr.isUserEvent(e)) && !tr.isUserEvent('input.todo');
    const end = tr.docChanged && typed ? bodyEnd(tr.startState.doc) : null;
    if (end === null) return tr;
    const changes = [];
    let over = false;
    tr.changes.iterChanges((fromA, toA, fromB, toB, insert) => {
        over ||= toA > end;
        changes.push({ from: Math.min(fromA, end), to: Math.min(toA, end), insert });
    });
    if (!over) return tr;
    const set = tr.startState.changes(changes);
    return {
        changes: set,
        selection: tr.selection && within(tr.newSelection, set.apply(tr.startState.doc)),
        effects: tr.effects,
        annotations: Transaction.userEvent.of(tr.annotation(Transaction.userEvent)),
        scrollIntoView: tr.scrollIntoView,
    };
});
const keepCaret = EditorState.transactionFilter.of((tr) => {
    if (!tr.selection) return tr;
    const selection = within(tr.newSelection, tr.newDoc);
    return selection === tr.newSelection ? tr : [tr, { selection, sequential: true }];
});
function within(selection, doc) {
    const last = bodyEnd(doc) ?? doc.length;
    if (selection.ranges.every((r) => r.to <= last)) return selection;
    return EditorSelection.create(selection.ranges.map((r) => EditorSelection.range(Math.min(r.anchor, last), Math.min(r.head, last))), selection.mainIndex);
}

/** There where markers are hidden. */
const live = StateField.define({ create: () => true, update: (v) => v });

/** The editor extension; `hide` hides markers away from the cursor. */
export function reviewMarks(hide) {
    const field = StateField.define({
        create: (state) => build(state, hide),
        update: (value, tr) => (tr.docChanged || tr.selection || tr.effects.length ? build(tr.state, hide) : value),
        provide: (f) => EditorView.decorations.from(f),
    });
    // The caret steps over hidden marker syntax.
    const atoms = StateField.define({
        create: (state) => build(state, hide, true),
        update: (value, tr) => (tr.docChanged || tr.selection || tr.effects.length ? build(tr.state, hide, true) : value),
        provide: (f) => EditorView.atomicRanges.of((view) => view.state.field(f) ?? RangeSet.empty),
    });
    // (Filters go from the last one to the first: what is typed is kept out of the data line before the others see it.)
    return hide ? [field, atoms, Prec.highest(keepCaret), directEditing, live, copying, finding, Prec.lowest(keepData)] : [field, atoms];
}

/** Where the caret at pos is past what is hidden right beside it (dir: 1 after it, -1 before it); pos when nothing is. */
export function pastHidden(state, pos, dir) {
    if (!state.field(live, false)) return pos;
    const line = state.doc.lineAt(pos);
    if (!hasMarks(line.text)) return pos;
    const syntax = Review.editMarks(state.doc.toString()).filter((m) => m.start >= line.from && m.end <= line.to).flatMap((m) => [[m.start, m.from], [m.to, m.end]]);
    for (let next; (next = syntax.find(([a, b]) => a < b && (dir > 0 ? a <= pos && pos < b : a < pos && pos <= b)));) pos = next[dir > 0 ? 1 : 0];
    return pos;
}

/** The marker (comment or suggestion) with this ref, for scrolling to it. */
export function findRef(text, ref) {
    return Review.parseMarks(text).find((m) => m.ref === ref) ?? null;
}

// ---- Suggesting mode (docs/review.md) ----


const fromSuggesting = Annotation.define();

/** Changes turning a into b: the body part and the review data line, separately (small undo steps). */
function changesBetween(a, b) {
    const cut = (s) => {
        const i = s.lastIndexOf('\n<!-- marknote-review ');
        return i < 0 ? s.length : i;
    };
    const parts = (x, y, offA) => {
        let pre = 0;
        while (pre < x.length && pre < y.length && x[pre] === y[pre]) ++pre;
        let suf = 0;
        while (suf < x.length - pre && suf < y.length - pre && x[x.length - 1 - suf] === y[y.length - 1 - suf]) ++suf;
        if (pre === x.length && pre === y.length) return [];
        return [{ from: offA + pre, to: offA + x.length - suf, insert: y.slice(pre, y.length - suf) }];
    };
    const ca = cut(a);
    const cb = cut(b);
    return [...parts(a.slice(0, ca), b.slice(0, cb), 0), ...parts(a.slice(ca), b.slice(cb), ca)];
}

/**
 * Enter (and list continuation), which passes through: its line break never
 * splits a marker (markers are one line). One the caret is inside (as it is
 * after typing a suggestion) is closed before the break and reopened after it,
 * or the break moves just outside it (Review.lineBreakAt). A selection it
 * replaces is suggested for deletion, and the break goes after it.
 */
function lineBreak(tr, who) {
    const ranges = [];
    tr.changes.iterChanges((fromA, toA, fromB, toB, inserted) => ranges.push({ fromA, toA, text: inserted.toString() }));
    if (ranges.length !== 1 || !ranges[0].text.includes('\n')) return tr;
    const { fromA, toA, text: ins } = ranges[0];
    const old = tr.startState.doc.toString();
    let br;
    if (old.slice(fromA, toA).trim()) {
        const res = Review.suggestEdit(old, ...outOfSyntax(old, fromA, toA), '', { author: who, time: Review.now(), id: Review.newId('s'), dir: 'forward' });
        br = Review.lineBreakAt(res?.text ?? old, res?.cursor ?? toA);
    } else {
        if (fromA !== toA) return tr; // spaces around the caret, as Enter trims them
        br = Review.lineBreakAt(old, fromA);
        if (br.text === old && br.at === fromA) return tr;
    }
    const text = br.text.slice(0, br.at) + ins + br.text.slice(br.at);
    const after = tr.newSelection.main.head - (fromA + ins.length); // the caret, from the end of the break
    return {
        changes: changesBetween(old, text),
        selection: { anchor: Math.max(0, Math.min(br.at + ins.length + after, text.length)) },
        annotations: [fromSuggesting.of(true), Transaction.userEvent.of(tr.annotation(Transaction.userEvent) ?? 'input')],
        scrollIntoView: true,
    };
}

/** [from, to) without the parts of markers' syntax its ends are in (`++}{#s1}`…): never half of one. */
function outOfSyntax(text, from, to) {
    for (const m of Review.editMarks(text)) {
        if (m.start < from && from < m.from) from = m.from;
        else if (m.to < from && from < m.end) from = m.end;
        if (m.start < to && to < m.from) to = m.start;
        else if (m.to < to && to < m.end) to = m.to;
    }
    return [Math.min(from, to), to];
}

/**
 * Suggesting mode: typing, deleting and pasting become suggestions by
 * `author()`. Other changes (to-do ticks, widgets, undo) pass through.
 */
export function suggestingMode(author) {
    return [suggestingOn.of(true), EditorState.transactionFilter.of((tr) => {
        if (!tr.docChanged || tr.annotation(fromSuggesting)) return tr;
        if (!(tr.isUserEvent('input.type') || tr.isUserEvent('input.paste') || tr.isUserEvent('input.drop') || tr.isUserEvent('delete'))) {
            return tr.isUserEvent('input') ? lineBreak(tr, author() || 'Anonymous') : tr;
        }
        const ranges = [];
        tr.changes.iterChanges((fromA, toA, fromB, toB, inserted) => ranges.push({ fromA, toA, text: inserted.toString() }));
        let text = tr.startState.doc.toString();
        let cursor = null;
        const dir = tr.isUserEvent('delete.forward') ? 'forward' : 'backward';
        const who = author() || 'Anonymous';
        const time = Review.now();
        // Later ranges first, so earlier positions stay valid.
        for (const r of ranges.sort((x, y) => y.fromA - x.fromA)) {
            const [from, to] = r.fromA === r.toA ? [r.fromA, r.toA] : outOfSyntax(text, r.fromA, r.toA);
            const res = Review.suggestEdit(text, from, to, r.text, { author: who, time, id: Review.newId('s'), dir });
            if (!res) continue;
            text = res.text;
            if (cursor === null) cursor = res.cursor;
        }
        const old = tr.startState.doc.toString();
        if (text === old) {
            // Nothing to suggest (a line break, marker syntax): only move the caret, if anything.
            return cursor === null ? [] : { selection: { anchor: cursor }, scrollIntoView: true };
        }
        return {
            changes: changesBetween(old, text),
            selection: { anchor: Math.min(cursor ?? 0, text.length) },
            annotations: [fromSuggesting.of(true), Transaction.userEvent.of(tr.annotation(Transaction.userEvent) ?? 'input')],
            scrollIntoView: true,
        };
    })];
}

/**
 * Editing mode (live, not suggesting), with marker syntax hidden: an edit that
 * would cut syntax in part is made as Review.directEdit says (docs/review.md,
 * "Editing around markers"). Other edits pass through as they are.
 */
const directEditing = EditorState.transactionFilter.of((tr) => {
    if (!tr.docChanged || tr.annotation(fromSuggesting) || tr.startState.facet(suggestingOn)) return tr;
    if (!(tr.isUserEvent('input') || tr.isUserEvent('delete'))) return tr;
    const old = tr.startState.doc.toString();
    if (!hasMarks(old)) return tr;
    const ranges = [];
    tr.changes.iterChanges((fromA, toA, fromB, toB, inserted) => ranges.push({ fromA, toA, text: inserted.toString() }));
    if (ranges.length !== 1) return tr;
    const { fromA, toA, text: ins } = ranges[0];
    const dir = tr.isUserEvent('delete.forward') ? 'forward' : 'backward';
    const res = Review.directEdit(old, fromA, toA, ins, dir);
    if (!res) return tr;
    const plain = old.slice(0, fromA) + ins + old.slice(toA);
    if (res.text === plain) return tr;
    if (res.text === old) return { selection: { anchor: res.cursor }, scrollIntoView: true };
    return {
        changes: changesBetween(old, res.text),
        selection: { anchor: Math.min(res.cursor, res.text.length) },
        annotations: [fromSuggesting.of(true), Transaction.userEvent.of(tr.annotation(Transaction.userEvent) ?? 'input')],
        scrollIntoView: true,
    };
});
