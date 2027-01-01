// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// "/" at the start of a line offers blocks to insert, like the desktop app's
// slash menu, each with its Markdown shortcut as a hint.

import * as Todo from '../todo.js';
import { dispatchBody } from './todoedit.js';
import { isEmptyAttachment } from '../attachments.js';
import * as Database from '../database.js';
import { TYPES } from '../callouts.js';
import { calloutAt, textStart, wrapIn } from './calloutedit.js';

/** Marks the cursor in the texts below. */
const CURSOR = '‸';

/** [label, section, markdown hint, text to insert (CURSOR marks the cursor)] */
const BLOCKS = [
    ['Text', 'Text', '', '‸'],
    ['Heading 1', 'Text', '#', '# ‸'],
    ['Heading 2', 'Text', '##', '## ‸'],
    ['Heading 3', 'Text', '###', '### ‸'],
    ['Quote', 'Text', '>', '> ‸'],
    ['Toggle', 'Text', 'folds', '> [!toggle]- ‸'],
    ['Toggle heading', 'Text', 'folds', '> [!toggle]- ## ‸'],
    ['Bulleted list', 'Lists', '-', '- ‸'],
    ['Numbered list', 'Lists', '1.', '1. ‸'],
    ['Checklist', 'Lists', '- [ ]', '- [ ] ‸'],
    ['To-do list', 'Lists', 'with Done', '<!-- marknote-todo -->\n- [ ] ‸'],
    ['Code block', 'Blocks', '```', '```\n‸\n```'],
    ['Table', 'Blocks', '|', '| Column | Column |\n| --- | --- |\n| | |\n\n‸'],
    ['Database', 'Blocks', 'typed table', `${Database.newBlock()}\n\n‸`],
    ['Divider', 'Blocks', '---', '---\n‸'],
    ['Math', 'Blocks', '$$', '$$\n‸\n$$'],
    ['Diagram (Mermaid)', 'Blocks', '```mermaid', '```mermaid\ngraph TD\n    A[Start] --> B[Next]‸\n```'],
    ['Page…', 'Blocks', 'link a note', null],
    ['Action…', 'Blocks', 'task in a list', null],
    ['Image…', 'Blocks', '![]()', null],
    ['Attachment', 'Blocks', 'drop zone', '[📎]()\n\n‸'],
    ['File…', 'Blocks', '📎', null],
    ...TYPES.map(([, word, name]) => [`${name} callout`, 'Callouts', `[!${word}]`, `> [!${word}]\n> ‸`]),
];

const SECTIONS = Object.fromEntries(['Text', 'Lists', 'Blocks', 'Callouts'].map((name, rank) => [name, { name, rank }]));
const KEYWORDS = { Toggle: 'fold collapse details expand arrow', 'Toggle heading': 'fold collapse details expand', 'Note callout': 'info box admonition alert', 'Tip callout': 'hint success box admonition alert', 'Important callout': 'question box admonition alert', 'Warning callout': 'attention box admonition alert', 'Caution callout': 'danger error box admonition alert', 'Action…': 'task todo capture inbox action item', 'Page…': 'page link note subpage sub-page child', Attachment: 'attach file drop empty upload', 'File…': 'attach attachment upload pdf document download', 'To-do list': 'todo task done due', Database: 'table notion filter sort group view kanban', Checklist: 'task todo checkbox', Divider: 'hr rule line', 'Diagram (Mermaid)': 'chart graph flow', Math: 'latex equation tex' };

const norm = (t) => t.toLowerCase().replace(/[^a-z0-9]/g, '');

/** How well a block goes with what was typed after the "/" (as in the desktop's SlashMenuPopup.qml); 0: not at all. */
export function rank(label, query) {
    const name = norm(label);
    const keywords = KEYWORDS[label] ?? '';
    const starts = (text) => text.toLowerCase().split(/[^a-z0-9]+/).some((word) => word.startsWith(query));
    if (name.startsWith(query)) return 5;
    if (starts(label)) return 4;
    if (starts(keywords)) return 3;
    if (norm(`${label} ${keywords}`).includes(query)) return 2;
    // Its letters in order.
    return name.split('').reduce((at, c) => (at < query.length && c === query[at] ? at + 1 : at), 0) === query.length ? 1 : 0;
}

export function slashSource(onImage, onFile, onPage, onAction) {
    return (context) => {
        const line = context.state.doc.lineAt(context.pos);
        const before = context.state.sliceDoc(line.from, context.pos);
        // Also inside quotes, and in the title of a callout or toggle (a heading of it).
        const start = textStart(context.state, line) - line.from;
        const m = /^(\s*(?:>\s?)*)\/((?! )[\w -]*)$/.exec(before.slice(start));
        if (!m) return null;
        m[1] = before.slice(0, start) + m[1];
        if (calloutAt(context.state, line.number)?.line === line.number) return null;
        const quote = m[1].includes('>') ? m[1] : '';
        // Options are matched against the word after "/"; applying also removes the "/".
        const from = line.from + m[1].length + 1;
        // Own matching, so "todo", "to-do" and "task" all find the to-do block.
        const query = norm(m[2]);
        const found = BLOCKS.map((b, i) => [b, query ? rank(b[0], query) : 1, i]).filter(([[label], sc]) => sc > 0 && !(quote && TOP_ONLY.has(label)));
        // (Weak matches only when there is nothing better.)
        const least = Math.min(2, Math.max(0, ...found.map(([, sc]) => sc)));
        const shown = found.filter(([, sc]) => sc >= least).sort((a, b) => b[1] - a[1] || a[2] - b[2]).map(([b]) => b);
        return {
            from,
            filter: false,
            options: shown.map(([label, section, hint, insert], i) => ({
                label,
                detail: hint,
                // What was found is in order of how well it goes with the text, not by section.
                ...(query ? {} : { section: SECTIONS[section] }),
                boost: -i,
                apply: (view, _completion, afterSlash, applyTo) => {
                    const applyFrom = afterSlash - 1;
                    if (insert === null) {
                        view.dispatch({ changes: { from: applyFrom, to: applyTo, insert: '' } });
                        (label === 'File…' ? onFile : label === 'Page…' ? onPage : label === 'Action…' ? onAction : onImage)?.();
                        return;
                    }
                    // A divider or table right under a paragraph line needs a blank line first.
                    const line = view.state.doc.lineAt(applyFrom);
                    const above = line.number > 1 && /[^\s>]/.test(view.state.doc.line(line.number - 1).text);
                    const home = calloutAt(view.state, line.number);
                    const pre = NEEDS_BLANK_BEFORE.has(label) && above && home?.line !== line.number - 1 && applyFrom === line.from + quote.length ? '\n' : '';
                    // Text right below would go on in a quote.
                    const under = QUOTES.has(label) && line.number < view.state.doc.lines && /[^\s>]/.test(view.state.doc.line(line.number + 1).text) ? '\n' : '';
                    const whole = inQuote(pre + insert + under, quote);
                    const at = whole.indexOf(CURSOR);
                    const text = whole.replace(CURSOR, '');
                    view.dispatch({ changes: { from: applyFrom, to: applyTo, insert: text }, selection: { anchor: applyFrom + at } });
                },
            })),
        };
    };
}

// ---- The toolbar's block menu ------------------------------------------------

/** Line-prefix blocks: picking one turns the selected lines into it. */
const PREFIX = { Text: '', 'Heading 1': '# ', 'Heading 2': '## ', 'Heading 3': '### ', Quote: '> ', 'Bulleted list': '- ', 'Numbered list': '1. ', Checklist: '- [ ] ', 'To-do list': '- [ ] ' };
// Indent (kept for list types), then any existing block prefix.
const ANY_PREFIX = /^([ \t]*)(#{1,6} |[-*+] \[[ xX]\] |\d+[.)] \[[ xX]\] |[-*+] |\d+[.)] |> )?/;
const LIST_TYPES = new Set(['Bulleted list', 'Numbered list', 'Checklist', 'To-do list']);

/** Blocks that must not follow a paragraph line directly (they would join or change it). */
const QUOTES = new Set(['Quote', 'Toggle', 'Toggle heading', ...TYPES.map(([, , name]) => `${name} callout`)]);
const NEEDS_BLANK_BEFORE = new Set(['Table', 'Database', 'Divider', 'File…', 'Attachment', ...QUOTES]);
/** Blocks that are ones only in the note itself, not in a quote (or callout, or toggle). */
const TOP_ONLY = new Set(['To-do list', 'Database', 'Attachment', 'Action…']);
/** Text of several lines, in a quote. */
const inQuote = (text, prefix) => (prefix ? text.split('\n').map((l, i) => (i ? (l ? prefix + l : prefix.trimEnd()) : l)).join('\n') : text);

/** The last line (1-based) of the block around `n`: its to-do block, else its run of non-blank lines. */
function blockEnd(state, n) {
    const where = Todo.locate(state.doc.toString(), n - 1);
    if (where) return where.block.end;
    while (n < state.doc.lines && state.doc.line(n + 1).text.trim()) n += 1;
    return n;
}

/** Blocks for the toolbar menu: [{label, section, hint}], in slash-menu order. */
export const blockTypes = BLOCKS.map(([label, section, hint]) => ({ label, section, hint: label === 'To-do list' ? '' : hint }));

/** The block type of the line with the cursor (for the menu's tick). */
export function currentBlockType(state) {
    const line = state.doc.lineAt(state.selection.main.head);
    const home = calloutAt(state, line.number);
    if (home?.line === line.number) return home.kind === 'toggle' ? (home.level ? 'Toggle heading' : 'Toggle') : BLOCKS.find(([, , hint]) => hint === `[!${TYPES.find(([k]) => k === home.kind)[1]}]`)[0];
    const text = line.text.slice(textStart(state, line) - line.from);
    if (/^#{1} /.test(text)) return 'Heading 1';
    if (/^#{2} /.test(text)) return 'Heading 2';
    if (/^#{3} /.test(text)) return 'Heading 3';
    if (/^> /.test(text)) return 'Quote';
    if (/^\s*[-*+] \[[ xX]\] /.test(text)) {
        return Todo.locate(state.doc.toString(), line.number - 1) ? 'To-do list' : 'Checklist';
    }
    if (/^\s*[-*+] /.test(text)) return 'Bulleted list';
    if (/^\s*\d+[.)] /.test(text)) return 'Numbered list';
    return text.trim() ? 'Text' : null;
}

/**
 * Applies a block type from the toolbar: text-like blocks convert the
 * selected lines (a checklist becomes a to-do block); the others are
 * inserted on a new line below, or in place of an empty line.
 */
export function applyBlockType(view, label, onImage, onFile, onPage, onAction) {
    const { state } = view;
    const sel = state.selection.main;
    const first = state.doc.lineAt(sel.from);
    const last = state.doc.lineAt(sel.to);
    if (label in PREFIX) {
        const body = state.doc.toString();
        if (label === 'To-do list' && Todo.locate(body, first.number - 1)) return view.focus();
        const prefix = PREFIX[label];
        const specs = [];
        for (let n = first.number; n <= last.number; ++n) {
            const line = state.doc.line(n);
            if (!line.text.trim() && first.number !== last.number) continue;
            // (In a callout or toggle: what comes after its marks. Its title is a line of text.)
            const start = textStart(state, line);
            if (calloutAt(state, n)?.line === n) continue;
            const [whole, indent] = line.text.slice(start - line.from).match(ANY_PREFIX);
            const keep = LIST_TYPES.has(label) ? indent : '';
            specs.push({ from: start, to: start + whole.length, insert: keep + prefix });
        }
        if (!specs.length) return view.focus();
        const changes = state.changes(specs);
        // The selection follows the edit (and a single line puts the cursor at its end).
        const selection = specs.length === 1 && sel.empty
            ? { anchor: changes.mapPos(first.to, 1) }
            : state.selection.map(changes);
        view.dispatch({ changes, selection });
        if (label === 'To-do list' && !calloutAt(state, first.number)) {
            const made = Todo.makeBlock(view.state.doc.toString(), view.state.doc.lineAt(view.state.selection.main.head).number - 1);
            if (made !== null) dispatchBody(view, made);
        }
        return view.focus();
    }
    const insert = BLOCKS.find(([l]) => l === label)?.[3];
    // Text there is goes in a new callout or toggle.
    if (QUOTES.has(label) && /[^\s>]/.test(first.text)) {
        wrapIn(view, insert.slice(2).replace(CURSOR, '').replace('\n> ', ''));
        return view.focus();
    }
    if (insert === null) return (label === 'File…' ? onFile : label === 'Page…' ? onPage : label === 'Action…' ? onAction : onImage)?.();
    if (insert === undefined) return undefined;
    const pos = insertAt(state, last.number, insert, NEEDS_BLANK_BEFORE.has(label));
    const whole = pos.changes.insert;
    const at = whole.indexOf(CURSOR);
    view.dispatch({ changes: { ...pos.changes, insert: whole.replace(CURSOR, '') }, selection: { anchor: pos.changes.from + at } });
    return view.focus();
}

/**
 * Where a new block goes for the cursor on line `n`: in place of an empty line
 * (after a blank line if a paragraph is right above and `blankBefore`), else
 * after the end of the current block, so paragraphs, lists and to-do blocks
 * are not split. Returns {changes, start, end} (start/end of the new text).
 */
function insertAt(state, n, text, blankBefore) {
    const line = state.doc.line(n);
    const home = calloutAt(state, n);
    const made = (from, to, pre, insert) => ({ changes: { from, to, insert: pre + insert }, start: from + pre.length, end: from + pre.length + insert.length });
    if (home && home.line !== n) {
        // In a callout or toggle: after the block there, with its marks.
        const { prefix } = home;
        const start = textStart(state, line);
        if (start >= line.to) {
            const above = n - 1 > home.line && /[^\s>]/.test(state.doc.line(n - 1).text);
            return made(start, line.to, blankBefore && above ? `\n${prefix}` : '', inQuote(text, prefix));
        }
        let last = n;
        while (last < home.lastLine && /[^\s>]/.test(state.doc.line(last + 1).text) && calloutAt(state, last + 1) === home) last += 1;
        const { to } = state.doc.line(last);
        return made(to, to, `\n${prefix.trimEnd()}\n${prefix}`, inQuote(text, prefix));
    }
    if (!line.text.trim()) {
        const above = n > 1 && state.doc.line(n - 1).text.trim();
        return made(line.from, line.to, blankBefore && above ? '\n' : '', text);
    }
    const end = state.doc.line(home ? home.lastLine : blockEnd(state, n));
    return made(end.to, end.to, '\n\n', text);
}

/**
 * Inserts `text` as its own paragraph below the block with the cursor (or in
 * place of an empty line). The cursor stays off the new line, so a block shown
 * as a card (an attachment) is shown at once. Returns the end of the new text.
 */
export function insertBlockBelow(view, text, after = null) {
    const { state } = view;
    const n = after === null ? state.doc.lineAt(state.selection.main.head).number : state.doc.lineAt(after).number;
    const pos = insertAt(state, n, text, true);
    const replacedEmpty = !state.doc.line(n).text.trim();
    const changes = state.changes(pos.changes);
    // Keep the cursor where it was (on an empty line that became the block: after it).
    const anchor = replacedEmpty ? Math.min(pos.end, changes.newLength) : changes.mapPos(state.selection.main.head);
    view.dispatch({ changes, selection: { anchor } });
    view.focus();
    return pos.end;
}

/**
 * Puts an attachment where `pos` is: into the empty attachment block on that
 * line, else as a new block below. Returns the end of the inserted text.
 */
export function fillOrInsert(view, text, pos) {
    const line = view.state.doc.lineAt(Math.min(pos, view.state.doc.length));
    if (!isEmptyAttachment(line.text)) return insertBlockBelow(view, text, line.from);
    view.dispatch({ changes: { from: line.from, to: line.to, insert: text } });
    return line.from + text.length;
}
