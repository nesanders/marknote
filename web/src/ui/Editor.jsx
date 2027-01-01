// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { useEffect, useRef } from 'preact/hooks';
import { Direction, EditorView, keymap, placeholder } from '@codemirror/view';
import { Compartment, EditorSelection, EditorState, Prec, Transaction } from '@codemirror/state';
import { basicSetup } from 'codemirror';
import { markdown, markdownLanguage } from '@codemirror/lang-markdown';
import { languages } from '@codemirror/language-data';
import { cursorCharLeft, cursorCharRight, selectCharLeft, selectCharRight, indentWithTab, undo, redo, indentMore, indentLess, isolateHistory } from '@codemirror/commands';
import { openSearchPanel } from '@codemirror/search';
import { HighlightStyle, syntaxHighlighting, syntaxTree } from '@codemirror/language';
import { tags as t } from '@lezer/highlight';
import { livePreview } from './livepreview.js';
import { slashSource } from './slash.js';
import { emojiSource, emojiShortcodes } from './emojicomplete.js';
import { menuKeys } from './menukeys.js';
import { loadEmoji } from '../emoji.js';
import { blockHandles } from './blockhandles.js';
import { blockRun, deleteBlocks, duplicateBlocks, moveBlockBy } from './blockcommands.js';
import { toggleStyle } from '../styles.js';
import { fenceFor } from '../turninto.js';
import { caseChanges, textMask } from '../words.js';
import { colorsOf, paint, parts } from '../colors.js';
import { todoBlocks } from './todoedit.js';
import { clickBelowToContinue } from './endclick.js';
import { clickToFocus } from './clickfocus.js';
import { keepHeights } from './heights.js';
import { blockGaps, isBlank } from './gaps.js';
import { codeTags } from './codecolors.js';
import { rowKeys } from './rowkeys.js';
import { enterKeys } from './enterkey.js';
import { typeOver } from './typeover.js';
import { databaseBlocks } from './databaseedit.jsx';
import { actionCards } from './actionedit.js';
import { fileDrops, takeSpot } from './filedrop.js';
import { joinKeys, tabKey } from './joinkeys.js';
import { calloutAt, calloutBlocks, calloutKeys, isRoomOnly, textStart } from './calloutedit.js';
import { pastHidden, reviewMarks, suggestingMode } from './reviewedit.js';
import { strikethroughSyntax } from '../tildes.js';
import { linesToJoin } from './joinlines.js';

const markdownStyle = HighlightStyle.define([
    { tag: t.heading1, fontWeight: '600', fontSize: '1.875em' },
    { tag: t.heading2, fontWeight: '600', fontSize: '1.5em' },
    { tag: t.heading3, fontWeight: '600', fontSize: '1.25em' },
    { tag: [t.heading4, t.heading5, t.heading6], fontWeight: '600' },
    { tag: t.strong, fontWeight: '700' },
    { tag: t.emphasis, fontStyle: 'italic' },
    { tag: t.strikethrough, textDecoration: 'line-through' },
    { tag: t.link, color: 'var(--accent-strong)' },
    { tag: t.url, color: 'var(--muted)' },
    { tag: t.monospace, fontFamily: 'var(--mono)' },
    { tag: [t.processingInstruction, t.contentSeparator, t.meta], color: 'var(--muted)' },
    ...codeTags,
]);

/** Wrap the selection (or insert a placeholder) with before/after. */
function wrap(view, before, after = before, fallback = 'text') {
    const { from, to } = view.state.selection.main;
    const several = from === to ? [] : parts(view.state.doc.toString(), from, to);
    if (several.length && (several.length > 1 || several[0][0] !== from || several[0][1] !== to)) {
        // From one color into another: each part has marks of its own.
        const changes = several.flatMap(([a, b]) => [{ from: a, insert: before }, { from: b, insert: after }]);
        const set = view.state.changes(changes);
        view.dispatch({ changes: set, selection: { anchor: set.mapPos(several[0][0], 1), head: set.mapPos(several.at(-1)[1], -1) } });
        view.focus();
        return;
    }
    const selected = view.state.sliceDoc(from, to) || fallback;
    view.dispatch({
        changes: { from, to, insert: before + selected + after },
        selection: { anchor: from + before.length, head: from + before.length + selected.length },
    });
    view.focus();
}

/** Bold, italic …: on, or off where it is on. */
function toggle(view, style) {
    const { from, to, anchor, head } = view.state.selection.main;
    const r = toggleStyle(view.state.doc.toString(), from, to, style, style === 'code' ? 'code' : 'text');
    if (r) {
        const selection = anchor <= head ? { anchor: r.from, head: r.to } : { anchor: r.to, head: r.from };
        view.dispatch({ changes: r.changes, selection, scrollIntoView: true, annotations: isolateHistory.of('full') });
    }
    view.focus();
}

/** Toggle a line prefix ("# ", "- ", "- [ ] ", "> ") on the selected lines. */
function prefixLines(view, prefix) {
    const { state } = view;
    const { from, to } = state.selection.main;
    const first = state.doc.lineAt(from).number;
    const last = state.doc.lineAt(to).number;
    const changes = [];
    let allHave = true;
    for (let n = first; n <= last; ++n) {
        const line = state.doc.line(n);
        if (!line.text.slice(textStart(state, line) - line.from).startsWith(prefix)) allHave = false;
    }
    for (let n = first; n <= last; ++n) {
        const line = state.doc.line(n);
        // (In a callout or toggle: what comes after its marks. Its title is a line of text.)
        const start = textStart(state, line);
        if (calloutAt(state, n)?.line === n) continue;
        if (allHave) {
            changes.push({ from: start, to: start + prefix.length, insert: '' });
        } else {
            const stripped = line.text.slice(start - line.from).match(/^(#{1,6} |[-*+] \[[ xX]\] |[-*+] |\d+[.)] |> )?/)[0];
            changes.push({ from: start, to: start + stripped.length, insert: prefix });
        }
    }
    view.dispatch({ changes });
    view.focus();
}

/** Sets the selected lines' heading level (0: a paragraph), like the desktop's ¶ H1–H6. */
function setHeading(view, level) {
    const { state } = view;
    const { from, to } = state.selection.main;
    const changes = [];
    for (let n = state.doc.lineAt(from).number; n <= state.doc.lineAt(to).number; ++n) {
        const line = state.doc.line(n);
        const start = textStart(state, line);
        const insert = level ? '#'.repeat(level) + ' ' : '';
        const item = calloutAt(state, n);
        if (item?.line === n) {
            // A toggle's title may be a heading.
            if (item.kind === 'toggle') changes.push({ from: item.from + item.titleAt, to: start, insert });
            continue;
        }
        // A heading or a paragraph replaces what the line was (heading, list item, checklist item, quote).
        const had = /^(#{1,6}[ \t]+|[ \t]*(?:[-*+]|\d{1,9}[.)])[ \t]+(?:\[[ xX]\][ \t]+)?|[ \t]*>[ \t]?)/.exec(line.text.slice(start - line.from))?.[0] ?? '';
        changes.push({ from: start, to: start + had.length, insert });
    }
    view.dispatch({ changes });
    view.focus();
}

/** Turns the selected lines into a fenced code block, or back into text when they already are inside one. */
function toggleCodeBlock(view) {
    const { state } = view;
    const { from, to } = state.selection.main;
    const first = state.doc.lineAt(from).number;
    const last = state.doc.lineAt(to).number;
    // Inside a fence? Count the fence lines above the first line.
    let open = -1;
    let fence = '';
    for (let n = 1; n <= state.doc.lines; ++n) {
        const m = /^\s*(`{3,}|~{3,})(.*)$/.exec(state.doc.line(n).text);
        if (!m) continue;
        if (open < 0) {
            if (m[1][0] === '`' && m[2].includes('`')) continue; // code in a line
            open = n;
            fence = m[1];
        } else if (m[1].startsWith(fence) && !m[2].trim()) {
            if (first > open && last < n) {
                view.dispatch({ changes: [{ from: state.doc.line(open).from, to: Math.min(state.doc.length, state.doc.line(open).to + 1) }, { from: Math.max(0, state.doc.line(n).from - 1), to: state.doc.line(n).to }] });
                view.focus();
                return;
            }
            open = -1;
        }
    }
    const a = state.doc.line(first);
    const b = state.doc.line(last);
    const mark = fenceFor(state.sliceDoc(a.from, b.to).split('\n'));
    const by = mark.length + 1;
    view.dispatch({
        changes: [{ from: a.from, insert: `${mark}\n` }, { from: b.to, insert: `\n${mark}` }],
        selection: { anchor: from + by, head: to + by },
    });
    view.focus();
}

/** Whether pos is inside a fenced or indented code block, a table or a comment (blank lines there are content). */
function inVerbatim(state, pos) {
    for (let n = syntaxTree(state).resolveInner(pos, 0); n; n = n.parent) {
        if (/^(FencedCode|CodeBlock|Table|HTMLBlock|CommentBlock)$/.test(n.name)) return true;
    }
    return false;
}

/**
 * Left and Right step over a character people see, not over the hidden syntax beside it
 * (./reviewedit.js) alone; Shift selects so. Returns false where there is none.
 */
function stepOverHidden(view, dir, extend = false) {
    const { main, ranges } = view.state.selection;
    if (ranges.length > 1 || !(extend || main.empty) || view.textDirectionAt(main.head) !== Direction.LTR) return false;
    const head = pastHidden(view.state, main.head, dir);
    if (head === main.head) return false;
    view.dispatch({ selection: { anchor: extend ? main.anchor : head, head }, userEvent: 'select' });
    if (extend) return (dir < 0 ? selectCharLeft : selectCharRight)(view) || true;
    return stepAcrossBlocks(view, dir) || (dir < 0 ? cursorCharLeft : cursorCharRight)(view) || true;
}

/**
 * Left at the start of a block goes to the end of the previous block, and Right
 * at the end of a block to the start of the next one: the blank lines that
 * separate blocks in the Markdown are not places to stop (the desktop has no
 * such lines). Returns false (the editor's own arrow) anywhere else.
 */
function stepAcrossBlocks(view, dir) {
    const { state } = view;
    const sel = state.selection.main;
    if (!sel.empty) return false;
    const line = state.doc.lineAt(sel.head);
    const blank = (n) => n >= 1 && n <= state.doc.lines && !state.doc.line(n).text.trim();
    const step = dir < 0 ? -1 : 1;
    if (dir < 0 ? sel.head !== line.from : sel.head !== line.to) return false;
    let n = line.number + step;
    if (!blank(n)) return false; // a plain line break: the editor's own arrow does it
    while (blank(n)) n += step;
    if (n < 1 || n > state.doc.lines) return false;
    if (inVerbatim(state, sel.head) || inVerbatim(state, state.doc.line(n).from)) return false;
    const target = state.doc.line(n);
    view.dispatch({ selection: { anchor: dir < 0 ? target.to : target.from }, scrollIntoView: true, userEvent: 'select' });
    return true;
}

/**
 * Up and Down do not stop in the space between two blocks either (a blank line
 * of the Markdown, ./gaps.js); a click puts the caret there. Returns false (the
 * editor's own arrow) where there is none to pass, and where the source is shown.
 */
function stepOverGaps(view, forward) {
    const { state } = view;
    if (state.selection.ranges.length > 1 || !state.selection.main.empty || !view.dom.classList.contains('cm-live')) return false;
    const inGap = (r) => {
        const line = state.doc.lineAt(r.head);
        return isBlank(line.text) || isRoomOnly(state, line.number);
    };
    let to = view.moveVertically(state.selection.main, forward);
    if (!inGap(to) || inVerbatim(state, to.head)) return false;
    while (inGap(to)) {
        const next = view.moveVertically(to, forward);
        if (next.head === to.head) return false; // the start or end of the note
        to = next;
    }
    view.dispatch({ selection: EditorSelection.create([to]), scrollIntoView: true, userEvent: 'select' });
    return true;
}

/**
 * Select all leaves the note's title (its first line, a level 1 heading) out; with
 * everything below it already selected, or from inside the title, it selects all.
 * Returns false (the editor's own select all) in those cases and in notes without a title.
 */
function selectBelowTitle(view) {
    const { state } = view;
    const doc = state.doc;
    let n = 1;
    while (n <= doc.lines && !doc.line(n).text.trim()) ++n;
    if (n > doc.lines || !/^#[ \t]+\S/.test(doc.line(n).text)) return false;
    const title = doc.line(n);
    let b = n + 1;
    while (b <= doc.lines && !doc.line(b).text.trim()) ++b;
    if (b > doc.lines) return false; // nothing below the title
    const start = doc.line(b).from;
    const { from, to, head } = state.selection.main;
    if (head <= title.to) return false; // in the title itself: everything
    if (from <= start && to >= doc.length) return false; // the body is selected already: now the title too
    view.dispatch({ selection: { anchor: start, head: doc.length }, userEvent: 'select' });
    return true;
}

/** The heading level of the line with the cursor (0: none). */
export function headingLevel(state) {
    const line = state.doc.lineAt(state.selection.main.head);
    const item = calloutAt(state, line.number);
    if (item?.line === line.number) return item.level;
    return /^(#{1,6})[ \t]/.exec(line.text.slice(textStart(state, line) - line.from))?.[1].length ?? 0;
}

const LAST_COLOR = 'marknote.color';

/** The color used last ({color} or {back}), kept on this device; with `how`, that is it from now on. */
function lastColor(how) {
    try {
        if (how) localStorage.setItem(LAST_COLOR, JSON.stringify(how));
        else return JSON.parse(localStorage.getItem(LAST_COLOR)) ?? { back: 'yellow' };
    } catch {
        // no storage: a highlight
    }
    return { back: 'yellow' };
}

export const actions = {
    bold: (v) => toggle(v, 'bold'),
    italic: (v) => toggle(v, 'italic'),
    code: (v) => toggle(v, 'code'),
    link: (v) => wrap(v, '[', '](https://)', 'link'),
    insert: (v, text) => {
        const { from, to } = v.state.selection.main;
        const line = v.state.doc.lineAt(from);
        const pre = from > line.from && !/\s$/.test(line.text.slice(0, from - line.from)) ? ' ' : '';
        v.dispatch({ changes: { from, to, insert: pre + text }, selection: { anchor: from + pre.length + text.length } });
        v.focus();
    },
    strike: (v) => toggle(v, 'strike'),
    /** Ctrl+K: a link of what is selected in a block; the block itself (or all that is selected) goes otherwise, as in Kate. */
    linkOrDelete: (v) => {
        if (!v.state.selection.main.empty && !blockRun(v.state)?.several) actions.link(v);
        else deleteBlocks(v);
    },
    duplicate: (v) => duplicateBlocks(v),
    moveBlock: (v, dir) => moveBlockBy(v, dir),
    /** Another case ("upper", "lower", "capital") for what is selected, or the word at the caret; not for addresses and other syntax. `only`: for these ranges ([{from, to}]) instead. */
    changeCase: (v, how, only = v.state.selection.ranges) => {
        const body = v.state.doc.toString();
        const mask = textMask(body);
        const changes = only.flatMap((r) => caseChanges(body, r.from, r.to, how, mask));
        if (changes.length) {
            // (What was selected stays so, when a letter becomes two.)
            const set = v.state.changes(changes);
            const { ranges, mainIndex } = v.state.selection;
            const selection = EditorSelection.create(ranges.map((r) => (r.empty ? EditorSelection.cursor(set.mapPos(r.from, -1))
                : EditorSelection.range(set.mapPos(r.anchor, r.anchor < r.head ? -1 : 1), set.mapPos(r.head, r.anchor < r.head ? 1 : -1)))), mainIndex);
            v.dispatch({ changes: set, selection, userEvent: 'input.case', annotations: isolateHistory.of('full') });
        }
        v.focus();
    },
    /**
     * Colors what is selected, or the word at the caret (docs/colors.md). `how`: {color} and/or
     * {back}, '' for none; without it the last one used, or none where it is that already.
     * `only`: for this range instead.
     */
    color: (v, how, only = v.state.selection.main) => {
        const body = v.state.doc.toString();
        if (!how) {
            how = lastColor();
            const now = colorsOf(body, only.from, only.to);
            if (Object.keys(how).every((k) => now[k] === how[k])) how = Object.fromEntries(Object.keys(how).map((k) => [k, '']));
        } else if (Object.values(how).some(Boolean)) lastColor(how);
        const { changes, from, to } = paint(body, only.from, only.to, how);
        if (changes.length) {
            const { main } = v.state.selection;
            const selection = only === main ? (main.anchor <= main.head ? { anchor: from, head: to } : { anchor: to, head: from }) : undefined;
            v.dispatch({ changes, selection, annotations: isolateHistory.of('full') });
        }
        v.focus();
    },
    joinLines: (v) => {
        const changes = linesToJoin(v.state);
        if (changes.length) v.dispatch({ changes, scrollIntoView: true, annotations: isolateHistory.of('full') });
        v.focus();
    },
    numbered: (v) => prefixLines(v, '1. '),
    undo: (v) => (undo(v), v.focus()),
    redo: (v) => (redo(v), v.focus()),
    find: (v) => openSearchPanel(v),
    heading: (v) => prefixLines(v, '## '),
    setHeading,
    indent: (v) => (indentMore(v), v.focus()),
    outdent: (v) => (indentLess(v), v.focus()),
    bullet: (v) => prefixLines(v, '- '),
    task: (v) => prefixLines(v, '- [ ] '),
    quote: (v) => prefixLines(v, '> '),
    codeBlock: toggleCodeBlock,
};

/** Out of an image's Markdown (a click on the image puts the caret in it): what goes in next goes after it. */
export function leaveImage(view) {
    const { head } = view.state.selection.main;
    for (let n = syntaxTree(view.state).resolveInner(head, -1); n; n = n.parent) {
        if (n.name === 'Image' && n.from < head && head < n.to) {
            view.dispatch({ selection: { anchor: n.to } });
            return;
        }
    }
}

const theme = EditorView.theme({
    '&': { height: '100%', fontSize: 'calc(1rem * var(--font-scale))', backgroundColor: 'var(--view-bg)', color: 'var(--text)' },
    '.cm-scroller': { fontFamily: 'var(--sans)', lineHeight: '1.5', padding: '1rem 0 0', position: 'relative' },
    // The column the note has when it is shown (app.css, .rendered); the block handles sit in its left margin.
    // Room under the text to click in (see endclick.js), even in a long note.
    // As high as its text, not the window (minHeight), so that a change of size shows (see heights.js).
    '.cm-content': { minHeight: '0', maxWidth: 'calc(var(--note-width) + var(--note-left) + var(--note-right))', margin: '0 auto', padding: '0 var(--note-right) 35vh var(--note-left)', caretColor: 'var(--accent)' },
    '.cm-line': { padding: '0' },
    '.cm-gutters': { display: 'none' },
    '.cm-activeLine': { backgroundColor: 'transparent' },
    '&.cm-focused': { outline: 'none' },
    '.cm-selectionBackground, &.cm-focused .cm-selectionBackground': { backgroundColor: 'var(--selection) !important' },
});

/**
 * Markdown source editor. onChange gets the full text (debounced by the caller).
 * Exposes the EditorView through viewRef for the toolbar.
 */
export function Editor({ value, onChange, viewRef, autoFocus, live = true, suggesting = false, author = '', onCaret, resolveImage, resolveAttachment, onImage, onFile, onPage, onAction, actionEnv, onImageFiles, onAttachFiles, folds, blockEnv = {} }) {
    const host = useRef(null);
    const caretRef = useRef(onCaret);
    caretRef.current = onCaret;
    const changeRef = useRef(onChange);
    changeRef.current = onChange;
    const imageRef = useRef(onImage);
    imageRef.current = onImage;
    const filesRef = useRef(onImageFiles);
    filesRef.current = onImageFiles;
    const resolveRef = useRef(resolveImage);
    resolveRef.current = resolveImage;
    const attachRef = useRef(resolveAttachment);
    attachRef.current = resolveAttachment;
    const fileRef = useRef(onFile);
    fileRef.current = onFile;
    const pageRef = useRef(onPage);
    pageRef.current = onPage;
    const actionRef = useRef(onAction);
    actionRef.current = onAction;
    const envRef = useRef(actionEnv);
    envRef.current = actionEnv;
    const blockEnvRef = useRef(blockEnv);
    blockEnvRef.current = blockEnv;
    const attachFilesRef = useRef(onAttachFiles);
    attachFilesRef.current = onAttachFiles;
    const memoryRef = useRef(folds); // (of the note this editor was made for)
    const mode = useRef(new Compartment());
    const suggestMode = useRef(new Compartment());
    const authorRef = useRef(author);
    authorRef.current = author;
    const suggestExt = () => (suggesting ? [suggestingMode(() => authorRef.current), EditorView.editorAttributes.of({ class: 'cm-suggesting' })] : []);
    const preview = () => (live ? [livePreview((src) => resolveRef.current?.(src) ?? Promise.resolve({ missing: src }), (src) => attachRef.current?.(src) ?? Promise.resolve({ missing: src }), (pos) => fileRef.current?.(pos), { blocked: () => blockEnvRef.current.blocked?.(), editCaption: (pos) => blockEnvRef.current.editCaption?.(pos), convertCsv: (...at) => blockEnvRef.current.convertCsv?.(...at) }), calloutBlocks(memoryRef.current), blockGaps(), todoBlocks(), databaseBlocks(), actionCards(() => envRef.current), reviewMarks(true), EditorView.editorAttributes.of({ class: 'cm-live' })] : [reviewMarks(false), EditorView.editorAttributes.of({ class: 'cm-source' })]);

    useEffect(() => {
        const slashData = [{ autocomplete: slashSource(() => imageRef.current?.(), () => fileRef.current?.(), () => pageRef.current?.(), () => actionRef.current?.()) }, { autocomplete: emojiSource }];
        loadEmoji().catch(() => {}); // for ":tada:" typed in full
        /** A key that changes the text as no suggestion could. */
        const edit = (name, ...args) => (v) => {
            if (!blockEnvRef.current.blocked?.()) actions[name](v, ...args);
            return true;
        };
        const view = new EditorView({
            parent: host.current,
            state: EditorState.create({
                doc: value,
                extensions: [
                    basicSetup,
                    menuKeys(slashData.map((d) => d.autocomplete)),
                    // Above basicSetup's own keys (Ctrl+Alt+Up/Down add cursors there).
                    Prec.highest(keymap.of([
                        tabKey,
                        indentWithTab,
                        ...rowKeys,
                        ...calloutKeys,
                        ...joinKeys,
                        ...enterKeys,
                        { key: 'Mod-b', run: edit('bold') },
                        { key: 'Mod-i', run: edit('italic') },
                        // Ctrl+Alt+1/2/3/4: heading 1-4, as on the desktop.
                        ...[0, 1, 2, 3, 4].map((n) => ({ key: `Mod-Alt-${n}`, run: edit('setHeading', n) })),
                        // Lists, quote and code, as in Google Docs and Notion.
                        { key: 'Mod-Shift-7', run: edit('numbered') },
                        { key: 'Mod-Shift-8', run: edit('bullet') },
                        { key: 'Mod-Shift-9', run: edit('task') },
                        { key: 'Mod-Shift-.', run: edit('quote') },
                        { key: 'Mod-Alt-c', run: edit('codeBlock') },
                        { key: 'Mod-Shift-x', run: edit('strike') },
                        { key: 'Mod-k', run: edit('linkOrDelete') },
                        { key: 'Mod-d', run: edit('duplicate') },
                        // As in Kate.
                        { key: 'Mod-u', run: edit('changeCase', 'upper') },
                        { key: 'Mod-Shift-u', run: edit('changeCase', 'lower') },
                        { key: 'Mod-Alt-u', run: edit('changeCase', 'capital') },
                        // As in Notion.
                        { key: 'Mod-Shift-h', run: edit('color') },
                        { key: 'Mod-a', run: selectBelowTitle },
                        { key: 'ArrowLeft', run: (v) => stepOverHidden(v, -1) || stepAcrossBlocks(v, -1), shift: (v) => stepOverHidden(v, -1, true) },
                        { key: 'ArrowRight', run: (v) => stepOverHidden(v, 1) || stepAcrossBlocks(v, 1), shift: (v) => stepOverHidden(v, 1, true) },
                        { key: 'ArrowUp', run: (v) => stepOverGaps(v, false) },
                        { key: 'ArrowDown', run: (v) => stepOverGaps(v, true) },
                        // (On a Mac, Cmd+Shift+Up and Down select.)
                        ...['Mod-Alt', 'Ctrl-Shift'].flatMap((keys) => [
                            { key: `${keys}-ArrowUp`, run: edit('moveBlock', -1) },
                            { key: `${keys}-ArrowDown`, run: edit('moveBlock', 1) },
                        ]),
                    ])),
                    markdown({ base: markdownLanguage, extensions: strikethroughSyntax, codeLanguages: languages, completeHTMLTags: false }),
                    // One source object: autocomplete tells sources apart by identity.
                    EditorState.languageData.of(() => slashData),
                    mode.current.of(preview()),
                    suggestMode.current.of(suggestExt()),
                    emojiShortcodes,
                    blockHandles(() => blockEnvRef.current),
                    clickBelowToContinue(),
                    clickToFocus(),
                    keepHeights(),
                    typeOver,
                    EditorView.domEventHandlers({
                        // Ctrl+click on a link follows it (a click puts the caret in it).
                        mousedown(e) {
                            const href = (e.ctrlKey || e.metaKey) && e.button === 0 && e.target.closest?.('[data-href]')?.dataset.href;
                            if (!href || !blockEnvRef.current.openLink) return false;
                            e.preventDefault();
                            blockEnvRef.current.openLink(href);
                            return true;
                        },
                        paste(e, view) {
                            // A link to a note of this notebook is a page link (docs/pages.md).
                            const link = !blockEnvRef.current.suggesting && blockEnvRef.current.pageLink?.(e.clipboardData?.getData('text/plain') ?? '');
                            if (link) {
                                e.preventDefault();
                                view.dispatch(view.state.replaceSelection(link), { userEvent: 'input.paste', scrollIntoView: true });
                                return true;
                            }
                            const files = [...(e.clipboardData?.files ?? [])].filter((f) => f.type.startsWith('image/'));
                            if (!files.length || !filesRef.current) return false;
                            e.preventDefault();
                            filesRef.current(files);
                            return true;
                        },
                        // (Files are taken below, also where there is no text.)
                        drop: (e) => Boolean(e.dataTransfer?.files?.length),
                    }),
                    fileDrops(),
                    syntaxHighlighting(markdownStyle, { fallback: false }),
                    EditorView.lineWrapping,
                    placeholder('Write in Markdown…'),
                    theme,
                    EditorView.contentAttributes.of({ autocapitalize: 'sentences', spellcheck: 'true', 'aria-label': 'Note text' }),
                    EditorView.updateListener.of((u) => {
                        if (u.docChanged) changeRef.current(u.state.doc.toString());
                        if (u.selectionSet || u.docChanged) caretRef.current?.();
                    }),
                ],
            }),
        });
        view.scrollDOM.addEventListener('drop', (e) => {
            const files = [...(e.dataTransfer?.files ?? [])];
            if (!files.length || view.state.readOnly) return;
            e.preventDefault();
            attachFilesRef.current?.(files, takeSpot(view, e));
        });
        if (viewRef) viewRef.current = view;
       
        if (autoFocus) view.focus();
        return () => {
            view.destroy();
            if (viewRef) viewRef.current = null;
        };
    }, []);

    useEffect(() => {
        viewRef?.current?.dispatch({ effects: mode.current.reconfigure(preview()) });
    }, [live]);
    useEffect(() => {
        viewRef?.current?.dispatch({ effects: suggestMode.current.reconfigure(suggestExt()) });
    }, [suggesting]);

    // Text replaced from outside (a merge, a newer version from Drive, a
    // restored version): change only what differs, so the caret stays put.
    useEffect(() => {
        const view = viewRef?.current;
        if (!view) return;
        const doc = view.state.doc.toString();
        // (Blank lines at the top are not kept in a note, but nor are they taken away while it is edited.)
        if (doc === value || doc.replace(/^\n+/, '') === value.replace(/^\n+/, '')) return;
        let from = 0;
        while (from < doc.length && from < value.length && doc[from] === value[from]) ++from;
        let end = 0;
        while (end < doc.length - from && end < value.length - from && doc[doc.length - 1 - end] === value[value.length - 1 - end]) ++end;
        view.dispatch({ changes: { from, to: doc.length - end, insert: value.slice(from, value.length - end) }, annotations: Transaction.addToHistory.of(false) });
    }, [value]);

    return <div class="editor" ref={host} />;
}
