// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// What the block menu and its keys do with the block at the caret, with all that
// a selection goes over, or with the one whose handle was pressed: duplicate,
// delete, turn into something else.

import { ensureSyntaxTree, syntaxTree } from '@codemirror/language';
import { isolateHistory } from '@codemirror/commands';
import { parseMarker } from '../callouts.js';
import { turnInto } from '../turninto.js';
import * as Todo from '../todo.js';
import { cutRange, moveChanges, blocksOf } from './blockhandles.js';

const LISTS = new Set(['BulletList', 'OrderedList']);
const isBlank = (text) => !/[^\s>]/.test(text);
/** What a line begins with, up to its text. */
const MARKS = /^[ \t>]*(?:(?:[-*+]|\d{1,9}[.)])[ \t]+(?:\[[ xX]\][ \t]+)?|#{1,6}[ \t]+)?/;

/**
 * The blocks a position is in, the outermost first: {from, to (line ends), listItem,
 * quote: what its lines begin with in a quote, start and end: the lines of that quote's content}.
 */
function around(state, pos) {
    const { doc } = state;
    const out = [];
    const range = (node) => {
        const first = doc.lineAt(node.from);
        let last = doc.lineAt(node.to);
        while (last.number > first.number && (last.from >= node.to || isBlank(last.text))) last = doc.line(last.number - 1);
        return { from: first.from, to: last.to };
    };
    const has = (r) => pos >= r.from && pos <= r.to;
    const inList = (list, quote) => {
        for (let item = list.firstChild; item; item = item.nextSibling) {
            const r = item.name === 'ListItem' && range(item);
            if (!r || !has(r)) continue;
            out.push({ ...r, listItem: true, ...quote });
            for (let c = item.firstChild; c; c = c.nextSibling) if (LISTS.has(c.name) && inList(c, quote)) break;
            return true;
        }
        return false;
    };
    const walk = (parent, quote) => {
        for (let node = parent.firstChild; node; node = node.nextSibling) {
            if (LISTS.has(node.name)) {
                if (inList(node, quote)) return;
                continue;
            }
            if (node.name === 'QuoteMark' || node.to <= node.from) continue;
            const r = range(node);
            if (!has(r)) continue;
            out.push({ ...r, listItem: false, ...quote });
            if (node.name !== 'Blockquote') return;
            // In a quote: one of its blocks, unless it is the only one. A callout goes as a whole from its title.
            const line = doc.lineAt(node.from);
            const callout = parseMarker(state.sliceDoc(node.from, line.to).replace(/^[ \t]*>[ \t]?/, ''));
            if (callout && pos <= line.to) return;
            const start = callout ? line.number + 1 : line.number;
            const mine = doc.lineAt(pos);
            const marks = /^[ \t]*(?:>[ \t]?)+/.exec(mine.text)?.[0];
            if (!marks || start > doc.lineAt(r.to).number) return;
            if (callout) { // the paragraph right under its marker is one with it in Markdown
                let p = null;
                for (let c = node.firstChild; c; c = c.nextSibling) if (c.name === 'Paragraph' && c.from <= pos && c.to >= mine.from) p = c;
                if (p && doc.lineAt(p.from).number === line.number) {
                    out.push({ from: doc.line(start).from, to: range(p).to, listItem: false, quote: marks, start, end: doc.lineAt(r.to).number });
                    return;
                }
            }
            const before = out.length;
            walk(node, { quote: marks, start, end: doc.lineAt(r.to).number });
            if (!callout && out.length > before && out[before].from === r.from && out[before].to === r.to) out.length = before;
            return;
        }
    };
    walk((ensureSyntaxTree(state, doc.length, 200) ?? syntaxTree(state)).topNode, {});
    return out;
}

/**
 * The block at the caret, or all from the first to the last that is selected (as one):
 * {from, to, listItem, quote, several}; null on an empty line.
 */
export function blockRun(state, sel = state.selection.main) {
    const { doc } = state;
    let { from, to } = sel;
    // Up to the start of a line is not that line. Nor is an empty one at the end.
    while (to > from && (doc.lineAt(to).from === to || isBlank(doc.lineAt(to).text))) to = doc.lineAt(to).from - 1;
    while (from < to && isBlank(doc.lineAt(from).text)) from = doc.lineAt(from).to + 1;
    const a = around(state, from);
    if (!a.length) return null;
    const b = to > from ? around(state, to) : a;
    let i = 0;
    while (i < a.length - 1 && i < b.length - 1 && a[i].from === b[i].from) ++i;
    if (!b[i] || a[i].from === b[i].from) return { ...a[Math.min(i, a.length - 1)], several: false };
    return { ...a[i], to: b[i].to, several: true };
}

const once = isolateHistory.of('full');

/** Where a line's text begins. */
const textAt = (doc, pos) => {
    const line = doc.lineAt(pos);
    return Math.min(line.to, line.from + MARKS.exec(line.text)[0].length);
};

/** What goes with a block: the range to take out, blank lines and all. */
function rangeOf(state, src) {
    const { doc } = state;
    const first = doc.lineAt(src.from).number;
    const last = doc.lineAt(src.to).number;
    if (src.quote) {
        const above = first - 1 < src.start || isBlank(doc.line(first - 1).text);
        if (last < src.end) return { from: doc.line(first).from, to: doc.line(above && isBlank(doc.line(last + 1).text) && last + 2 <= src.end ? last + 2 : last + 1).from };
        // The last one of a callout: an empty line stays, to write in.
        if (first <= src.start) return { from: doc.line(first).from + src.quote.length, to: src.to };
        return { from: doc.line(isBlank(doc.line(first - 1).text) && first - 2 >= src.start ? first - 2 : first - 1).to, to: src.to };
    }
    // The last item of a to-do block: the block goes too.
    const todo = src.listItem && Todo.locate(doc.toString(), first - 1);
    if (todo && todo.block.start === first - 2 && todo.block.end <= last && first > 1) return cutRange(doc, first - 1, last);
    return cutRange(doc, first, last);
}

/** Takes the block at the caret, or the selected ones, out (Ctrl+K). The caret goes to the one that comes there. */
export function deleteBlocks(view, src = blockRun(view.state)) {
    const { state } = view;
    let range;
    if (src) {
        range = rangeOf(state, src);
    } else {
        const { number } = state.doc.lineAt(state.selection.main.head);
        if (state.doc.lines === 1) return true;
        range = { from: state.doc.line(number).from, to: state.doc.line(number).to };
        if (number < state.doc.lines) range.to += 1;
        else range.from -= 1;
    }
    // (Two paragraphs with only this between them stay two.)
    const { doc } = state;
    const apart = src && !src.listItem && !src.quote && range.from > 0 && range.to < doc.length
        && !isBlank(doc.lineAt(range.from - 1).text) && !isBlank(doc.lineAt(range.to).text) && doc.lineAt(range.from).from === range.from;
    const insert = apart ? '\n' : '';
    const after = state.update({ changes: { ...range, insert } }).state.doc;
    // On to the next text; back when there is none.
    let line = after.lineAt(Math.min(range.from, after.length));
    const empty = src?.quote && range.from === src.from + src.quote.length; // (the line that stays in a callout)
    const back = !empty && !/[^\s>]/.test(after.sliceString(range.from));
    if (back) while (line.number > 1 && !line.text.trim()) line = after.line(line.number - 1);
    else if (!empty) while (isBlank(line.text) || (line.from < range.from && line.to <= range.from)) line = after.line(line.number + 1);
    view.dispatch({ changes: { ...range, insert }, selection: { anchor: back ? line.to : textAt(after, line.from) }, scrollIntoView: true, userEvent: 'delete.block', annotations: once });
    return true;
}

/** A copy of the block at the caret, or of the selected ones, below it (Ctrl+D), with the caret where it was in it. */
export function duplicateBlocks(view, src = blockRun(view.state)) {
    if (!src) return true;
    const { state } = view;
    const text = state.sliceDoc(src.from, src.to)
        // A comment stays with the text it is on, and a to-do item with its card (docs/todo.md): the copy is a new one.
        .replace(/\{==([\s\S]*?)==\}(?:\{#[\w-]+\})?/g, '$1')
        .replace(/([+-]\}|~~\})\{#[\w-]+\}/g, '$1')
        .replace(/^([ \t>]*[-*+][ \t]+\[[ xX]\][ \t].*?)[ \t]+\^[a-z0-9]{4,8}[ \t]*$/gm, '$1');
    const between = src.listItem ? '\n' : `\n${(src.quote ?? '').trimEnd()}\n`;
    const { anchor, head } = state.selection.main;
    const inside = (pos) => Math.max(0, Math.min(pos - src.from, text.length));
    const at = src.to + between.length;
    const own = anchor >= src.from && anchor <= src.to && head >= src.from && head <= src.to;
    view.dispatch({
        changes: { from: src.to, insert: between + text },
        selection: own ? { anchor: at + inside(anchor), head: at + inside(head) } : { anchor: at + MARKS.exec(text)[0].length },
        scrollIntoView: true, userEvent: 'input.duplicate', annotations: once,
    });
    return true;
}

/** Moves the block at the caret, or the selected ones, up (dir -1) or down (+1) among its siblings; the caret goes with it. */
export function moveBlockBy(view, dir, at = null) {
    const { state } = view;
    const blocks = blocksOf(state);
    const { main } = state.selection;
    const holds = (b, pos) => pos >= b.from && pos <= b.to;
    let src = at;
    let siblings;
    const alike = (block) => blocks.filter((b) => b.depth === block.depth && b.listItem === block.listItem);
    if (!src) {
        const inner = (pos) => blocks.filter((b) => holds(b, pos));
        const run = main.empty ? null : blockRun(state);
        const mine = inner(run?.several ? run.from : main.head);
        src = run?.several ? mine.find((b) => b.from === run.from) : mine.reduce((best, b) => (!best || b.from >= best.from ? b : best), null);
        if (!src) return false;
        siblings = alike(src);
        if (run?.several) {
            // (Blocks of one kind only: items, or what is no item.)
            const last = siblings.findLast((b) => b.to <= run.to && b.from >= run.from);
            if (blocks.some((b) => b.from >= src.from && b.to <= last.to && b.depth <= src.depth && !siblings.includes(b))) return true;
            src = { ...src, to: last.to };
        }
    }
    siblings ??= alike(src);
    const other = dir < 0 ? siblings.findLast((b) => b.to < src.from) : siblings.find((b) => b.from > src.to);
    const move = other ? moveChanges(state, src, other, dir < 0) : null;
    if (move) {
        const inside = (pos) => move.cursor + Math.max(0, Math.min(pos - src.from, src.to - src.from));
        const own = holds(src, main.head) && holds(src, main.anchor);
        view.dispatch({ changes: move.changes, selection: own ? { anchor: inside(main.anchor), head: inside(main.head) } : { anchor: move.cursor }, userEvent: 'move', scrollIntoView: true });
    }
    return true;
}

/** A block's Markdown without what its lines begin with where it is (a quote's marks, an item's indentation). */
export function ownText(state, src) {
    const lines = state.sliceDoc(src.from, src.to).split('\n');
    const lead = src.quote ? new RegExp(`^${src.quote.trimEnd().replace(/[ \t]*>/g, '[ \\t]*>')}[ ]?`) : null;
    const inner = lead ? lines.map((l) => l.replace(lead, '')) : lines;
    const indent = /^[ \t]*/.exec(inner[0])[0].length;
    return { text: inner.map((l) => l.slice(Math.min(indent, /^[ \t]*/.exec(l)[0].length))).join('\n'), lead: (src.quote ?? '') + ' '.repeat(indent) };
}

/** The block as another kind (turninto.js), with blank lines around it where Markdown needs them. */
export function turnBlock(view, kind, src = blockRun(view.state)) {
    if (!src || src.several) return false;
    const { state } = view;
    const { doc } = state;
    const { text, lead } = ownText(state, src);
    const made = turnInto(text, kind);
    if (made === null) return false;
    const list = /list$/i.test(kind) && kind !== 'Code block';
    const first = doc.lineAt(src.from).number;
    const last = doc.lineAt(src.to).number;
    const lone = (src.quote ?? '').trimEnd();
    // Two items side by side need none.
    const apart = (n) => n >= (src.start ?? 1) && n <= (src.end ?? doc.lines) && !isBlank(doc.line(n).text) && !(list && src.listItem);
    let insert = made.split('\n').map((l) => (l ? lead + l : lead.trimEnd())).join('\n');
    const pre = apart(first - 1) ? `${lone}\n` : '';
    if (apart(last + 1)) insert += `\n${lone}`;
    const at = src.from + pre.length + insert.split('\n')[kind === 'Callout' || kind === 'Code block' ? 1 : 0].length
        + (kind === 'Callout' || kind === 'Code block' ? insert.indexOf('\n') + 1 : 0);
    view.dispatch({ changes: { from: src.from, to: src.to, insert: pre + insert }, selection: { anchor: at }, scrollIntoView: true, userEvent: 'input.turn', annotations: once });
    return true;
}
