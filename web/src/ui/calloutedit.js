// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Callouts and toggles in the live editor (docs/callouts.md). Their marker line
// and quote marks are never shown: a callout is a box with an icon (its menu),
// a toggle a line with an arrow. This file knows where they are and which are
// folded, keeps the caret out of what is not shown, and has the keys that work
// on them; ./livepreview.js draws them.

import { ensureSyntaxTree, syntaxTree } from '@codemirror/language';
import { EditorSelection, EditorState, Facet, RangeSetBuilder, StateEffect, StateField, Transaction } from '@codemirror/state';
import { Decoration, EditorView, ViewPlugin, WidgetType } from '@codemirror/view';
import { findCallouts, foldKeys, foldsToRemember, ICONS, nameOf, parseMarker, TYPES } from '../callouts.js';

/** What was folded in this note, and where to keep it: {load() → {key: folded}, save(folds)}. */
export const foldMemory = Facet.define({ combine: (v) => v[0] ?? null });

const setFold = StateEffect.define({ map: (v, mapping) => ({ ...v, pos: mapping.mapPos(v.pos, 1) }) });

const NONE = { items: [], quotes: [], code: [] };
const isBlank = (text) => !/[^\s>]/.test(text);

/** Where the text after `depth` quote marks begins in a line. */
function afterMarks(text, depth) {
    let at = 0;
    for (let i = 0; i < depth; ++i) {
        const m = /^[ \t]*>[ \t]?/.exec(text.slice(at));
        if (!m) break;
        at += m[0].length;
    }
    return at;
}

/**
 * The quotes of a note, outer ones first: {first, last (line numbers), item}.
 * `item` is there for a callout or toggle: {from (its "["), outer (what is left of
 * its quote mark), prefix (what a line of its content begins with), depth (of
 * quotes), line, lastLine, lineFrom, lineTo (the marker line), textAt (where its
 * title begins), to, level (of a heading for a title), folded, key, ...parseMarker()}.
 * `code`: [first, last line] of code blocks. `typing`: one is being typed.
 */
function find(state) {
    const { doc } = state;
    const text = doc.toString();
    if (!text.includes('[!')) return NONE;
    const tree = ensureSyntaxTree(state, doc.length, 250) ?? syntaxTree(state);
    const known = findCallouts(text);
    const keys = new Map(foldKeys(known).map((key, i) => [known[i].line + 1, key]));
    const items = [];
    const quotes = [];
    const code = [];
    const { main } = state.selection;
    let typing = false; // a marker being typed ("[!no‸]": its other bracket is there already)
    tree.iterate({
        enter(node) {
            if (node.name === 'FencedCode') code.push([doc.lineAt(node.from).number, doc.lineAt(node.to).number]);
            if (node.name !== 'Blockquote') return /^(Document|BulletList|OrderedList|ListItem)$/.test(node.name);
            const line = doc.lineAt(node.from);
            let last = doc.lineAt(node.to);
            if (last.number > line.number && last.from === node.to) last = doc.line(last.number - 1);
            const quote = { first: line.number, last: last.number, item: null };
            quotes.push(quote);
            const left = node.from - line.from;
            const own = /^>[ \t]*/.exec(line.text.slice(left))?.[0] ?? '';
            const marker = own && parseMarker(line.text.slice(left + own.length));
            if (!marker) return true;
            const from = node.from + own.length;
            if (main.head > from && main.head < from + marker.word.length + 3) {
                typing = true;
                return true;
            }
            const outer = line.text.slice(0, left).replace(/[^>\s]/g, ' ');
            const heading = /^(#{1,6})(?:[ \t]+|$)/.exec(marker.title);
            quote.item = {
                ...marker, from, outer, prefix: `${outer}> `, depth: (outer.match(/>/g) ?? []).length + 1,
                line: line.number, lastLine: last.number, lineFrom: line.from, lineTo: line.to, to: last.to,
                textAt: marker.titled ? Math.min(line.to, from + marker.titleAt + (heading?.[0].length ?? 0)) : line.to,
                level: heading?.[1].length ?? 0, key: keys.get(line.number) ?? null, folded: false,
            };
            items.push(quote.item);
            return true;
        },
    });
    return items.length || typing ? { items, quotes, code, typing } : NONE;
}

/** Whether a position is in the content of a folded one (for a caret, its very end is too). */
const hides = (item, pos, caret) => item.folded && pos > item.lineTo && (caret ? pos <= item.to : pos < item.to);

export const callouts = StateField.define({
    create(state) {
        const found = find(state);
        const memory = found.items.length ? state.facet(foldMemory)?.load() ?? {} : {};
        for (const item of found.items) item.folded = item.foldable && (memory[item.key] ?? item.fold === '-');
        return found;
    },
    update(value, tr) {
        const changed = tr.docChanged || syntaxTree(tr.startState) !== syntaxTree(tr.state) || Boolean(value.typing && tr.selection);
        const flips = new Map(tr.effects.filter((e) => e.is(setFold)).map((e) => [e.value.pos, e.value.folded]));
        if (!changed && !flips.size && (!tr.selection || !value.items.length)) return value;
        let next = value;
        if (changed) {
            next = find(tr.state);
            const before = new Map(value.items.map((i) => [tr.changes.mapPos(i.from, 1), i.folded]));
            let memory = null;
            for (const item of next.items) {
                if (!item.foldable) continue;
                // One that is made here is open. One that comes from elsewhere (a sync) is as it was left, or as the file says.
                if (before.has(item.from)) item.folded = before.get(item.from);
                else if ((tr.docChanged || value.typing) && tr.annotation(Transaction.addToHistory) !== false) item.folded = false;
                else item.folded = (memory ??= tr.state.facet(foldMemory)?.load() ?? {})[item.key] ?? item.fold === '-';
            }
        }
        const { ranges } = tr.state.selection;
        const swap = new Map();
        for (const item of next.items) {
            let folded = item.foldable && (flips.get(item.from) ?? item.folded);
            // The caret in what is folded (text that was found, a comment gone to): it is opened.
            if (folded && !flips.has(item.from) && ranges.some((r) => hides({ ...item, folded }, r.head, r.empty))) folded = false;
            if (folded !== item.folded) swap.set(item, { ...item, folded });
        }
        if (!swap.size) return next;
        return { ...next, items: next.items.map((i) => swap.get(i) ?? i), quotes: next.quotes.map((q) => (swap.has(q.item) ? { ...q, item: swap.get(q.item) } : q)) };
    },
});

const itemsOf = (state) => state.field(callouts, false)?.items ?? [];

/** The innermost callout or toggle a line (number) is in, or null. */
export function calloutAt(state, n) {
    let at = null;
    for (const item of itemsOf(state)) if (item.line <= n && n <= item.lastLine) at = item;
    return at;
}

/** Where the text of a line begins: after the marks that are not shown in a callout or toggle; else its start. */
export function textStart(state, line) {
    const item = calloutAt(state, line.number);
    if (!item) return line.from;
    return item.line === line.number ? item.textAt : line.from + afterMarks(line.text, item.depth);
}

/** The marker line of a callout without a title: the room above its text, not a line for the caret. */
export function isRoomOnly(state, n) {
    const item = calloutAt(state, n);
    return item !== null && item.line === n && !item.titled && item.lastLine > n;
}

export function fold(view, item, folded) {
    const { main } = view.state.selection;
    // (The caret stays in sight.)
    const inside = folded && main.head > item.lineTo && main.head <= item.to;
    view.dispatch({ effects: setFold.of({ pos: item.from, folded }), ...(inside ? { selection: { anchor: item.lineTo } } : {}) });
}

// ---- Keeping the caret out of what is not shown --------------------------------

/** The hidden parts of a note, for deleting and moving by one: lines' marks, and folded content. */
const atomic = EditorView.atomicRanges.of((view) => {
    const { state } = view;
    const { items } = state.field(callouts);
    if (!items.length) return Decoration.none;
    return hiddenRanges(state, items);
});
const cache = new WeakMap();
function hiddenRanges(state, items) {
    const had = cache.get(items);
    if (had?.doc === state.doc) return had.set;
    const builder = new RangeSetBuilder();
    const mark = Decoration.replace({});
    let n = 0;
    for (const item of items) {
        if (item.depth > 1 && item.line <= n) continue; // (in the one before)
        for (n = item.line; n <= item.lastLine; ++n) {
            const line = state.doc.line(n);
            const inner = items.find((i) => i.line === n && i.folded);
            const start = textStart(state, line);
            if (start > line.from) builder.add(line.from, start, mark);
            if (inner && inner.to > inner.lineTo) {
                builder.add(Math.max(inner.lineTo, start), inner.to, mark);
                n = inner.lastLine;
            }
        }
        n -= 1;
    }
    const set = builder.finish();
    cache.set(items, { doc: state.doc, set });
    return set;
}

/** Where a caret at `pos` goes when that is not a place that is shown. */
function shown(state, pos, anchor) {
    for (const item of itemsOf(state)) {
        if (!hides(item, pos, anchor === pos)) continue;
        return anchor !== pos && anchor < item.lineTo ? item.to : item.lineTo;
    }
    let line = state.doc.lineAt(pos);
    if (anchor === pos && isRoomOnly(state, line.number)) line = state.doc.line(line.number + 1);
    return Math.max(pos, textStart(state, line));
}

const guard = EditorState.transactionFilter.of((tr) => {
    if (tr.docChanged) {
        // (A change may leave the caret before the marks of a line, or on a line that is only room.)
        if (!itemsOf(tr.startState).length || !tr.state.selection.main.empty) return tr;
        const { head } = tr.state.selection.main;
        const to = shown(tr.state, head, head);
        return to === head ? tr : [tr, { selection: { anchor: to }, sequential: true }];
    }
    if (!tr.selection || !tr.isUserEvent('select') || tr.isUserEvent('select.search')) return tr;
    const state = tr.startState;
    if (!itemsOf(state).length) return tr;
    let moved = false;
    const ranges = tr.selection.ranges.map((r) => {
        const head = shown(state, r.head, r.anchor);
        // (A selection may begin anywhere: before the marks of a line it takes them along.)
        if (head === r.head || (!r.empty && state.doc.lineAt(r.anchor).number !== state.doc.lineAt(r.head).number && !itemsOf(state).some((i) => hides(i, r.head, false)))) return r;
        moved = true;
        return r.empty ? EditorSelection.cursor(head, 1) : EditorSelection.range(r.anchor, head);
    });
    return moved ? [tr, { selection: EditorSelection.create(ranges, tr.selection.mainIndex) }] : tr;
});

/** Text typed on the blank line right under a quote is a paragraph of its own (in Markdown it would go on in the quote). */
const apart = EditorView.inputHandler.of((view, from, to, text) => {
    const { state } = view;
    const line = state.doc.lineAt(from);
    if (from !== to || line.length || line.number === 1 || !text.trim() || view.composing || state.selection.ranges.length > 1) return false;
    if (!/^[ \t]*>/.test(state.doc.line(line.number - 1).text) || state.field(callouts, false) === undefined) return false;
    const under = line.number < state.doc.lines && state.doc.line(line.number + 1).text.trim() ? '\n' : '';
    view.dispatch({ changes: { from, insert: `\n${text}${under}` }, selection: { anchor: from + 1 + text.length }, scrollIntoView: true, userEvent: 'input.type' });
    return true;
});

// ---- Changing them -------------------------------------------------------------

/** Takes the box or the toggle away; its title and content stay. */
export function unwrap(view, item) {
    const { state } = view;
    const { doc } = state;
    const changes = [];
    const above = item.line > 1 ? doc.line(item.line - 1).text : '';
    const outside = item.outer.trimEnd();
    const titled = item.titled && item.title !== '';
    // Right under other text it would become part of it.
    const apart = !isBlank(above) ? `${outside}\n${item.outer}` : '';
    if (titled) {
        const title = item.level ? `${'#'.repeat(item.level)} ` : '';
        changes.push({ from: item.lineFrom + item.outer.length, to: item.textAt, insert: apart + title });
        if (item.lastLine > item.line && !isBlank(doc.line(item.line + 1).text)) changes.push({ from: item.lineTo + 1, insert: `${outside}\n` });
    } else if (item.lastLine > item.line) {
        changes.push({ from: item.lineFrom, to: item.lineTo + 1, insert: apart ? `${outside}\n` : '' });
    } else {
        changes.push({ from: item.lineFrom + item.outer.length, to: item.lineTo, insert: apart });
    }
    for (let n = item.line + 1; n <= item.lastLine; ++n) {
        const { text, from } = doc.line(n);
        const at = afterMarks(text, item.depth - 1);
        const own = /^[ \t]*>[ \t]?/.exec(text.slice(at))?.[0].length ?? 0;
        if (own) changes.push({ from: from + at, to: from + at + own });
    }
    view.dispatch({ changes, selection: state.selection.map(state.changes(changes), 1), userEvent: 'delete.callout', scrollIntoView: true });
    return true;
}

/** Another type for a callout. */
export function setType(view, item, word) {
    view.dispatch({ changes: { from: item.from + 2, to: item.from + 2 + item.word.length, insert: word }, userEvent: 'input.callout' });
}

/** Whether a callout can be folded. */
export function setFoldable(view, item, on) {
    const at = item.from + 3 + item.word.length;
    view.dispatch({ changes: { from: at, to: at + item.fold.length, insert: on ? '-' : '' }, userEvent: 'input.callout' });
}

/** The lines of the paragraph, list … a selection is in, as [first, last] line numbers. */
function blockLines(state) {
    const { from, to } = state.selection.main;
    let first = state.doc.lineAt(from).number;
    let last = state.doc.lineAt(to).number;
    const inside = (n) => calloutAt(state, n);
    const home = inside(first);
    const text = (n) => {
        const line = state.doc.line(n);
        return !isBlank(line.text.slice(home ? afterMarks(line.text, home.depth) : 0)) && inside(n) === home && !(home && home.line === n);
    };
    while (first > 1 && text(first - 1)) first -= 1;
    while (last < state.doc.lines && text(last + 1)) last += 1;
    return [first, last];
}

/** Puts the block with the caret (or the selected ones) in a new callout or toggle. */
export function wrapIn(view, head) {
    const { state } = view;
    const [first, last] = blockLines(state);
    const home = calloutAt(state, first);
    if (home && home.line === first) return false; // (a title)
    const depth = home?.depth ?? 0;
    const outer = home?.prefix ?? '';
    const toggle = /^\[!toggle\]/.test(head);
    const changes = [];
    const above = first > 1 ? state.doc.line(first - 1).text : '';
    const under = last < state.doc.lines ? state.doc.line(last + 1).text : '';
    const apart = !isBlank(above) && !(home && home.line === first - 1) ? `${outer.trimEnd()}\n${outer}` : '';
    for (let n = first; n <= last; ++n) {
        const line = state.doc.line(n);
        const at = afterMarks(line.text, depth);
        if (n > first) changes.push({ from: line.from + at, insert: '> ' });
        else if (toggle) changes.push({ from: line.from + at, insert: `${apart}> ${head}` });
        else changes.push({ from: line.from + at, insert: `${apart}> ${head}\n${outer}> ` });
    }
    if (under && !isBlank(under)) changes.push({ from: state.doc.line(last).to, insert: `\n${outer.trimEnd()}` });
    view.dispatch({ changes, selection: state.selection.map(state.changes(changes), 1), userEvent: 'input.callout', scrollIntoView: true });
    return true;
}

// ---- Keys ----------------------------------------------------------------------

/** The number of the next line with text on it (dir 1 or -1), or 0. */
function nextText(state, n, dir) {
    for (n += dir; n >= 1 && n <= state.doc.lines; n += dir) {
        const { text } = state.doc.line(n);
        if (!isBlank(text)) {
            if (!isRoomOnly(state, n)) return n;
        }
    }
    return 0;
}

const single = (view) => {
    const { state } = view;
    if (state.readOnly || state.selection.ranges.length > 1 || !itemsOf(state).length) return null;
    const { main } = state.selection;
    const line = state.doc.lineAt(main.head);
    const item = calloutAt(state, line.number);
    return { state, main, line, item, start: textStart(state, line), titleLine: item?.line === line.number };
};

function enter(view) {
    const at = single(view);
    if (!at?.item) return false;
    const { state, main, line, item, start, titleLine } = at;
    if (state.doc.lineAt(main.from).number !== line.number || state.doc.lineAt(main.to).number !== line.number) return false;
    const dispatch = (changes, anchor) => {
        view.dispatch({ changes, selection: { anchor }, scrollIntoView: true, userEvent: 'input' });
        return true;
    };
    if (titleLine) {
        if (!item.titled || main.from < start) {
            // Right after "[!NOTE]", typed out: on to the content.
            return dispatch({ from: item.lineTo, insert: `\n${item.prefix}` }, item.lineTo + 1 + item.prefix.length);
        }
        const rest = state.sliceDoc(main.to, item.lineTo).trimStart();
        const before = state.sliceDoc(item.textAt, main.from).trimEnd();
        if (!before && !rest && item.kind === 'toggle') return unwrap(view, item);
        if (item.folded) {
            // A new one like it below; under a folded callout, a paragraph.
            const head = item.kind === 'toggle' ? `> [!${item.word}]${item.fold} ${item.level ? '#'.repeat(item.level) + ' ' : ''}` : '';
            const under = item.lastLine < state.doc.lines && !isBlank(state.doc.line(item.lastLine + 1).text) ? `\n${item.outer.trimEnd()}` : '';
            const insert = `\n${item.outer.trimEnd()}\n${item.outer}${head}`;
            const cut = { from: main.from, to: item.lineTo };
            const add = { from: item.to, insert: insert + rest + under };
            const changes = item.to === item.lineTo ? [{ ...cut, insert: add.insert }] : [cut, add];
            return dispatch(changes, item.to - (item.to === item.lineTo ? item.lineTo - main.from : cut.to - cut.from) + insert.length);
        }
        const next = item.lastLine > item.line ? state.doc.line(item.line + 1).text : '';
        const insert = `\n${item.prefix}`;
        return dispatch({ from: main.from, to: item.lineTo, insert: insert + rest + (next && !isBlank(next) ? `\n${item.prefix.trimEnd()}` : '') }, main.from + insert.length);
    }
    // An empty last line: out of it.
    if (main.empty && isBlank(line.text) && line.number === item.lastLine) {
        let first = line.number;
        while (first - 1 > item.line && isBlank(state.doc.line(first - 1).text)) first -= 1;
        if (first - 1 === item.line && !item.titled) return unwrap(view, item); // (nothing in it: it goes)
        const from = state.doc.line(first - 1).to;
        const under = line.number < state.doc.lines && !isBlank(state.doc.line(line.number + 1).text) ? `\n${item.outer.trimEnd()}` : '';
        const insert = `\n${item.outer.trimEnd()}\n${item.outer}`;
        return dispatch({ from, to: line.to, insert: insert + under }, from + insert.length);
    }
    return false;
}

function backspace(view) {
    const at = single(view);
    if (!at || !at.main.empty || at.main.head !== at.start) return false;
    const { state, line, item, titleLine, start } = at;
    if (!item) {
        // Under a folded one: up into its title, not into its hidden end.
        const above = nextText(state, line.number, -1);
        const folded = above && itemsOf(state).find((i) => i.folded && i.line <= above && above <= i.lastLine);
        if (!folded) return false;
        view.dispatch({ ...(isBlank(line.text) ? { changes: { from: folded.to, to: line.to } } : {}), selection: { anchor: folded.lineTo }, scrollIntoView: true, userEvent: isBlank(line.text) ? 'delete.backward' : 'select' });
        return true;
    }
    if (titleLine) {
        if (item.titled) return unwrap(view, item);
        return false; // "[!NOTE]" that was just typed: it goes as one
    }
    const above = nextText(state, line.number, -1);
    if (above < item.line || (above === item.line && !item.titled)) return unwrap(view, item);
    const other = calloutAt(state, above);
    if (other !== item && other?.folded) {
        // Up into the title of a folded one, not into its hidden end.
        view.dispatch({ selection: { anchor: other.lineTo }, scrollIntoView: true, userEvent: 'select' });
        return true;
    }
    if (isBlank(line.text) && line.number < item.lastLine) return false;
    // The text goes on the end of the block above.
    const { to } = state.doc.line(above);
    view.dispatch({ changes: { from: to, to: start }, selection: { anchor: to }, scrollIntoView: true, userEvent: 'delete.backward' });
    return true;
}

function del(view) {
    const at = single(view);
    if (!at?.item || !at.main.empty || at.main.head !== at.line.to) return false;
    const { state, line, item, titleLine } = at;
    if (titleLine && item.folded && item.to > item.lineTo) {
        fold(view, item, false);
        return true;
    }
    const n = nextText(state, line.number, 1);
    if (!n || n > item.lastLine) return true; // (what is below is not in it)
    const next = state.doc.line(n);
    if (calloutAt(state, n) !== item) return true;
    view.dispatch({ changes: { from: line.to, to: textStart(state, next) }, userEvent: 'delete.forward' });
    return true;
}

/** Left and Right over what is not shown between two lines. */
const step = (dir) => (view) => {
    const at = single(view);
    if (!at || !at.main.empty) return false;
    const { state, main, line, item, start, titleLine } = at;
    const from = titleLine && item.folded && dir > 0 ? item.lastLine : line.number;
    if (dir < 0 ? main.head !== start : main.head !== line.to) return false;
    const n = nextText(state, from, dir);
    if (!n) return dir > 0 && Boolean(titleLine && item.folded);
    const other = state.doc.line(n);
    if (!item && !calloutAt(state, n)) return false;
    const outer = itemsOf(state).find((i) => i.folded && i.line < n && n <= i.lastLine);
    const anchor = outer ? outer.lineTo : dir < 0 ? other.to : textStart(state, other);
    view.dispatch({ selection: { anchor }, scrollIntoView: true, userEvent: 'select' });
    return true;
};

function toggleFold(view) {
    const at = single(view);
    if (!at?.item) return false;
    let { item } = at;
    // In the content: the one that can be folded around it.
    if (!item.foldable) item = itemsOf(at.state).filter((i) => i.foldable && i.line <= at.line.number && at.line.number <= i.lastLine).at(-1);
    if (!item) return false;
    fold(view, item, !item.folded);
    return true;
}

const live = (run) => (view) => view.dom.classList.contains('cm-live') && run(view);
/** (Before the editor's other keys.) */
export const calloutKeys = [
    { key: 'Enter', run: live(enter), shift: live((view) => (single(view)?.titleLine ? enter(view) : false)) },
    { key: 'Backspace', run: live(backspace) },
    { key: 'Delete', run: live(del) },
    { key: 'ArrowLeft', run: live(step(-1)) },
    { key: 'ArrowRight', run: live(step(1)) },
    { key: 'Mod-Enter', run: live(toggleFold) },
];

// ---- What their lines look like --------------------------------------------------

/** Room in a callout, and what is indented by what, in the size of the text (app.css has the same for the shown note). */
const PAD = 0.7;
const INDENT = { toggle: 1.6, callout: 2.5, quote: 0.9 };
const RIGHT = 0.9;
const UNDER_TITLE = 0.3;

const size = (em, px = 0) => `calc(${+em.toFixed(2)} * var(--em) + ${px}px)`;

/**
 * How the lines in callouts and toggles look: line number → {cls, style, left
 * (of its icon or arrow), end (the style of what ends with it), endCls}. Boxes
 * and quote bars around the innermost box are drawn as the line's background.
 */
export function lineLooks(state) {
    const { items, quotes, code } = state.field(callouts, false) ?? NONE;
    const looks = new Map();
    let hidden = 0; // up to this line
    for (const item of items) {
        if (item.depth > 1 && looks.has(item.line)) continue;
        for (let n = item.line; n <= item.lastLine; ++n) looks.set(n, null);
    }
    for (const n of [...looks.keys()].sort((a, b) => a - b)) {
        if (n <= hidden) {
            looks.delete(n);
            continue;
        }
        const around = quotes.filter((q) => q.first <= n && n <= q.last);
        let em = 0;
        let px = 0;
        let right = 0;
        let left = '';
        const cls = [];
        const layers = [];
        const boxes = [];
        for (const q of around) {
            const { item } = q;
            const last = item?.folded ? item.line : q.last;
            if (item?.folded) hidden = Math.max(hidden, item.lastLine);
            if (!item) {
                layers.push(`linear-gradient(currentColor, currentColor) ${size(em, px)} 0 / 3px 100% no-repeat`);
                em += INDENT.quote;
                px += 3;
            } else if (item.kind === 'toggle') {
                if (item.line === n) left = size(em, px);
                em += INDENT.toggle;
            } else {
                boxes.push({ item, x: size(em, px), right, first: item.line === n, last: last === n });
                if (item.line === n) left = size(em + 0.8, px);
                em += INDENT.callout;
                right += RIGHT;
            }
            if (item?.line === n) {
                if (!item.titled && item.lastLine > n) cls.push('cm-callout-mark');
                else cls.push(item.level ? `cm-h cm-h${item.level}` : item.kind === 'toggle' ? 'cm-toggle-title' : 'cm-callout-title');
            }
        }
        const top = boxes.some((b) => b.first && b.item.titled) || boxes.some((b) => b.first && b.item.lastLine === n) ? PAD : 0;
        // From the inside out: the room under the inner boxes is in the outer ones.
        let below = 0;
        const style = [`padding-left: ${size(em, px)}`];
        const end = [];
        let endCls = '';
        boxes.forEach((b, i) => {
            const under = boxes.slice(0, i).filter((o) => o.last).length * PAD;
            if (b.last) below += PAD;
            if (i < boxes.length - 1) layers.push(`linear-gradient(var(--callout-${b.item.kind}-bg), var(--callout-${b.item.kind}-bg)) ${b.x} 0 / calc(100% - ${b.x} - ${size(b.right)}) calc(100% - ${size(under)}) no-repeat`);
            else {
                cls.push(`cm-callout callout-${b.item.kind}`, ...(b.first ? ['cm-callout-first'] : []));
                if (b.last) endCls = 'cm-callout-last';
                style.push(`--box-left: ${b.x}`, `--box-right: ${size(b.right)}`);
                end.push(`--box-below: ${size(under)}`);
            }
        });
        if (code.some(([first, last]) => first <= n && n <= last)) {
            layers.unshift(`linear-gradient(var(--code-bg), var(--code-bg)) ${size(em, px)} 0 / calc(100% - ${size(em, px)} - ${size(right)}) calc(100% - ${size(below)}) no-repeat`);
            cls.push('cm-code-in');
            style[0] = `padding-left: ${size(em + 1.1, px)}`;
            right += 1.1;
        }
        if (right) style.push(`padding-right: ${size(right)}`);
        if (top) style.push(`padding-top: ${size(top)}`);
        // (A title has some room under it.)
        const gap = around.some((q) => q.item?.line === n && q.item.titled && !q.item.folded && q.item.lastLine > n) ? UNDER_TITLE : 0;
        if (below + gap) end.push(`padding-bottom: ${size(below + gap)}`);
        if (layers.length) style.push(`background: ${layers.join(', ')}`);
        looks.set(n, { cls: cls.join(' '), style: style.join('; '), left, end: end.join('; '), endCls });
    }
    return looks;
}

// ---- The icon, the arrow, the menu ------------------------------------------------

const svg = (path, size = 24) => `<svg viewBox="0 0 ${size} ${size}" aria-hidden="true"><path d="${path}"/></svg>`;

function openMenu(view, pos, anchor) {
    closeMenu();
    const itemNow = () => itemsOf(view.state).find((i) => i.from === pos);
    const item = itemNow();
    if (!item) return;
    const menu = document.createElement('div');
    menu.className = 'cm-block-menu callout-menu';
    menu.setAttribute('role', 'menu');
    const add = (label, icon, on, run, cls = '') => {
        const b = document.createElement('button');
        b.type = 'button';
        b.setAttribute('role', on === null ? 'menuitem' : 'menuitemcheckbox');
        if (on !== null) b.setAttribute('aria-checked', String(on));
        if (cls) b.className = cls;
        b.innerHTML = `${icon ? svg(icon) : '<svg></svg>'}<span>${label}</span>${on ? '<span class="callout-tick">✓</span>' : ''}`;
        b.addEventListener('mousedown', (e) => e.preventDefault());
        b.addEventListener('click', () => {
            closeMenu();
            const now = itemNow();
            if (now) run(now);
            view.focus();
        });
        menu.append(b);
    };
    for (const [kind, word, name] of TYPES) add(name, ICONS[kind], kind === item.kind, (now) => setType(view, now, word), `callout-${kind}`);
    menu.append(document.createElement('hr'));
    add('Can be folded', '', item.fold !== '', (now) => setFoldable(view, now, now.fold === ''));
    add('Remove callout', 'M6 6l12 12M18 6L6 18', null, (now) => unwrap(view, now));
    document.body.append(menu);
    const at = anchor.getBoundingClientRect();
    menu.style.left = `${Math.max(8, Math.min(at.left, innerWidth - menu.offsetWidth - 8))}px`;
    menu.style.top = `${at.bottom + 4 + menu.offsetHeight > innerHeight ? Math.max(8, at.top - menu.offsetHeight - 4) : at.bottom + 4}px`;
    const outside = (e) => { if (!menu.contains(e.target)) closeMenu(); };
    const key = (e) => { if (e.key === 'Escape') closeMenu(); };
    opened = () => {
        menu.remove();
        document.removeEventListener('pointerdown', outside, true);
        document.removeEventListener('keydown', key, true);
        view.scrollDOM.removeEventListener('scroll', closeMenu);
    };
    setTimeout(() => {
        if (!menu.isConnected) return;
        document.addEventListener('pointerdown', outside, true);
        document.addEventListener('keydown', key, true);
        view.scrollDOM.addEventListener('scroll', closeMenu, { passive: true });
    }, 0);
}
let opened = null;
function closeMenu() {
    opened?.();
    opened = null;
}

/** "Note" or "Toggle" where a title is missing. */
export class CalloutPlaceholder extends WidgetType {
    constructor(item) {
        super();
        this.text = nameOf(item.kind);
    }
    eq(o) {
        return o.text === this.text;
    }
    toDOM() {
        const el = document.createElement('span');
        el.className = 'callout-placeholder';
        el.textContent = this.text;
        return el;
    }
}

/** In place of the marker line: the icon of a callout or the arrow of a toggle. */
export class CalloutHead extends WidgetType {
    constructor(item, left) {
        super();
        this.kind = item.kind;
        this.folded = item.folded;
        this.foldable = item.foldable;
        this.left = left;
        this.at = item.from - item.lineFrom;
    }
    eq(o) {
        return o.kind === this.kind && o.folded === this.folded && o.foldable === this.foldable && o.left === this.left && o.at === this.at;
    }
    toDOM(view) {
        const el = document.createElement('span');
        el.className = 'cm-callout-head';
        const item = () => {
            const line = view.state.doc.lineAt(view.posAtDOM(el)).number;
            return itemsOf(view.state).filter((i) => i.line === line && i.kind === this.kind).at(-1);
        };
        const button = (cls, html, label, run) => {
            const b = document.createElement('button');
            b.type = 'button';
            b.className = cls;
            b.innerHTML = html;
            b.tabIndex = -1;
            b.setAttribute('aria-label', label);
            b.title = label;
            b.addEventListener('mousedown', (e) => e.preventDefault());
            b.addEventListener('click', () => {
                const now = item();
                if (now) run(now, b);
            });
            el.append(b);
            return b;
        };
        const foldButton = (cls) => {
            const b = button(cls, svg('M9 6l6 6-6 6'), this.folded ? 'Open (Ctrl+Enter)' : 'Fold (Ctrl+Enter)', (now) => fold(view, now, !now.folded));
            b.setAttribute('aria-expanded', String(!this.folded));
            b.classList.toggle('open', !this.folded);
            return b;
        };
        if (this.kind === 'toggle') {
            foldButton('callout-arrow').style.left = this.left;
        } else {
            button('callout-icon', svg(ICONS[this.kind]), `${nameOf(this.kind)}: click for its menu`, (now, b) => openMenu(view, now.from, b)).style.left = this.left;
            if (this.foldable) foldButton('callout-arrow callout-arrow-right');
        }
        return el;
    }
    ignoreEvent() {
        return true;
    }
}

/** Remembers what is folded, for the next time the note is shown here. */
const remember = ViewPlugin.fromClass(class {
    constructor(view) {
        this.last = this.of(view.state);
    }
    of(state) {
        return itemsOf(state).map((i) => (i.foldable ? `${i.key}${i.folded ? 1 : 0}${i.fold}` : '')).join();
    }
    update(u) {
        if (u.startState.field(callouts) === u.state.field(callouts)) return;
        const now = this.of(u.state);
        if (now === this.last) return;
        this.last = now;
        u.state.facet(foldMemory)?.save(foldsToRemember(itemsOf(u.state).map((i) => [{ folded: i.fold === '-' }, i.key, i.folded])));
    }
    destroy() {
        closeMenu();
    }
});

/** The editor extension (live mode). */
export function calloutBlocks(memory) {
    return [callouts, memory ? foldMemory.of(memory) : [], atomic, guard, apart, remember];
}
