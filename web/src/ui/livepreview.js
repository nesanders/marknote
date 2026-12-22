// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Live preview for the Markdown editor: the text stays exactly as written (no
// reformatting, so desktop and web never fight over a note's layout), but
// Markdown syntax is hidden and rendered everywhere except on the lines being
// edited. Checkboxes can be ticked, and images, math, diagrams and tables show
// rendered; click one to edit its source.

import { decorateChips } from './pagechips.js';
import { syntaxTree, ensureSyntaxTree } from '@codemirror/language';
import { RangeSetBuilder, StateField } from '@codemirror/state';
import { Decoration, EditorView, WidgetType } from '@codemirror/view';
import { renderMarkdown } from '../markdown.js';
import { renderMath, renderMermaid } from '../extras.js';
import { toggleInEditor } from './todoedit.js';
import { inDatabase } from './databaseedit.jsx';
import { parseAttachment, fillAttachmentCard, isEmptyAttachment, fillEmptyCard } from '../attachments.js';

// ---- widgets ----------------------------------------------------------------

class CheckboxWidget extends WidgetType {
    constructor(checked) {
        super();
        this.checked = checked;
    }
    eq(other) {
        return other.checked === this.checked;
    }
    toDOM(view) {
        const box = document.createElement('input');
        box.type = 'checkbox';
        box.className = 'cm-task';
        box.checked = this.checked;
        box.setAttribute('aria-label', this.checked ? 'Done' : 'Not done');
        box.addEventListener('mousedown', (e) => e.preventDefault());
        box.addEventListener('click', (e) => {
            e.preventDefault();
            const pos = view.posAtDOM(box);
            const text = view.state.sliceDoc(pos, pos + 3);
            if (!/^\[[ xX]\]$/.test(text)) return;
            // In a to-do block the item moves to (or out of) the Done section.
            if (toggleInEditor(view, view.state.doc.lineAt(pos).number - 1, !this.checked)) return;
            view.dispatch({ changes: { from: pos + 1, to: pos + 2, insert: this.checked ? ' ' : 'x' } });
        });
        return box;
    }
    ignoreEvent() {
        return true;
    }
}

class BulletWidget extends WidgetType {
    eq() {
        return true;
    }
    toDOM() {
        const s = document.createElement('span');
        s.className = 'cm-list-mark cm-bullet';
        return s;
    }
}

/** Rendered content that turns back into source when clicked. */
class RenderedWidget extends WidgetType {
    constructor(kind, source, extra = {}) {
        super();
        this.kind = kind;
        this.source = source;
        this.extra = extra;
    }
    eq(other) {
        return other.kind === this.kind && other.source === this.source && other.extra.display === this.extra.display && other.extra.name === this.extra.name;
    }
    toDOM(view) {
        const block = this.kind !== 'math' || this.extra.display;
        const el = document.createElement(block ? 'div' : 'span');
        el.className = `cm-rendered cm-rendered-${this.kind}` + (block ? ' cm-rendered-block' : '');
        el.title = 'Click to edit';
        const after = () => view.requestMeasure();
        if (this.kind === 'math') {
            el.textContent = this.source;
            renderMath(el, this.source, !!this.extra.display).then(after).catch(() => {});
        } else if (this.kind === 'mermaid') {
            // Source as a fallback; replaced by the diagram, kept under an error.
            const pre = document.createElement('pre');
            pre.className = 'code';
            pre.textContent = this.source;
            el.appendChild(pre);
            renderMermaid(el, this.source).then(after);
        } else if (this.kind === 'table') {
            el.innerHTML = renderMarkdown(this.source);
            decorateChips(el, { clicks: true }); // links to notes (docs/pages.md)
        } else if (this.kind === 'hr') {
            el.appendChild(document.createElement('hr'));
        } else if (this.kind === 'attachment-empty') {
            // The card in a box with the room around it (no margins: heights.js).
            const card = el.appendChild(document.createElement('div'));
            fillEmptyCard(card);
            el.addEventListener('dragover', (e) => {
                if (e.dataTransfer?.types?.includes('Files')) card.classList.add('drop-target');
            });
            el.addEventListener('dragleave', () => card.classList.remove('drop-target'));
            el.addEventListener('drop', () => card.classList.remove('drop-target'));
        } else if (this.kind === 'attachment') {
            el.title = '';
            const card = el.appendChild(document.createElement('div'));
            fillAttachmentCard(card, this.extra.name, {});
            const resolve = this.extra.resolve;
            Promise.resolve(resolve ? resolve(this.source) : { missing: this.source })
                .then((info) => {
                    fillAttachmentCard(card, this.extra.name, info);
                    after();
                }).catch(() => {});
        } else if (this.kind === 'image') {
            const img = document.createElement('img');
            img.alt = this.extra.alt ?? '';
            el.appendChild(img);
            const resolve = this.extra.resolve;
            Promise.resolve(resolve ? resolve(this.source) : { missing: this.source }).then((r) => {
                if (r.url) {
                    img.onload = after;
                    img.src = r.url;
                } else {
                    el.textContent = `🖼 ${img.alt || r.missing || 'Image'} (not found in this notebook)`;
                    el.classList.add('image-missing');
                    after();
                }
            }).catch(() => {});
        }
        el.addEventListener('mousedown', (e) => {
            if (e.target.closest?.('a')) return; // an attachment's Drive or download link
            if (this.kind === 'attachment-empty') {
                e.preventDefault();
                this.extra.choose?.(view.posAtDOM(el)); // choose a file for this block
                return;
            }
            e.preventDefault();
            const pos = view.posAtDOM(el);
            view.dispatch({ selection: { anchor: Math.min(pos + (this.kind === 'hr' ? 0 : 1), view.state.doc.length) } });
            view.focus();
        });
        return el;
    }
    ignoreEvent(event) {
        return !!event.target.closest?.('a'); // links in an attachment card work as links
    }
}

/** Markup shown on the line being edited, in the margin: the text stays where it is. */
const hang = Decoration.mark({ class: 'cm-hang' });
const hidden = Decoration.replace({});
const bullet = Decoration.replace({ widget: new BulletWidget() });
const line = (cls) => Decoration.line({ class: cls });
const mark = (cls) => Decoration.mark({ class: cls });

/** The spaces before a line inside a list, as wide as its text is indented when the note is shown. */
const indented = (depth) => Decoration.mark({ class: 'cm-list-indent', attributes: { style: `width: calc(var(--marks) * ${depth})` } });

/** The lines of a list item after its first one (more paragraphs, lines that go on): as far in as its text. */
function continuationLines(state, item, depth, add) {
    const { doc } = state;
    const inner = [];
    for (let c = item.firstChild; c; c = c.nextSibling) if (/^(BulletList|OrderedList|FencedCode|Table)$/.test(c.name)) inner.push(c);
    const last = doc.lineAt(item.to).number;
    for (let n = doc.lineAt(item.from).number + 1; n <= last; ++n) {
        const ln = doc.line(n);
        if (inner.some((c) => ln.to > c.from && ln.from < c.to)) continue; // (its own lines: ListMark, FencedCode)
        const text = ln.text.search(/\S/);
        if (text < 0 || ln.text[text] === '>') continue;
        if (text > 0) add(ln.from, ln.from + text, indented(depth));
        else add(ln.from, ln.from, Decoration.line({ attributes: { style: `padding-left: calc(var(--marks) * ${depth})` } }));
    }
}

// ---- decoration builder ------------------------------------------------------

function activeLines(state) {
    const lines = new Set();
    for (const r of state.selection.ranges) {
        const a = state.doc.lineAt(r.from).number;
        const b = state.doc.lineAt(r.to).number;
        for (let n = a; n <= b; ++n) lines.add(n);
    }
    return lines;
}

function touches(state, from, to) {
    return state.selection.ranges.some((r) => r.to >= from && r.from <= to);
}

/** Inline/display math found by scanning text outside code. */
function findMath(text) {
    const out = [];
    const re = /\$\$([^$]+?)\$\$|\$(?!\s)((?:\\.|[^$\\\n])+?)(?<!\s)\$(?!\d)/g;
    let m;
    while ((m = re.exec(text))) {
        out.push({ from: m.index, to: m.index + m[0].length, tex: m[1] ?? m[2], display: m[1] !== undefined });
    }
    return out;
}

function build(state, resolveImage, resolveAttachment, chooseFile) {
    const decos = [];
    // (An empty mark is an error that would undo the edit being made.)
    const add = (from, to, deco) => (from < to || deco.point) && decos.push(deco.range(from, to));
    const active = activeLines(state);
    const isActive = (pos) => active.has(state.doc.lineAt(pos).number);
    const tree = ensureSyntaxTree(state, state.doc.length, 250) ?? syntaxTree(state);
    const codeRanges = [];

    tree.iterate({
        enter(node) {
            const { from, to, name } = node;
            const heading = /^(?:ATX|Setext)Heading(\d)$/.exec(name);
            if (heading) {
                add(from, from, line(`cm-h cm-h${heading[1]}`));
                return;
            }
            switch (name) {
            case 'HeaderMark': {
                const parent = node.node.parent;
                if (parent?.name.startsWith('SetextHeading') && !isActive(from) && !isActive(parent.from)) {
                    // The line of "---" under a heading written that way.
                    add(state.doc.lineAt(from).from, state.doc.lineAt(from).from, line('cm-setext'));
                    add(from, to, hidden);
                    return;
                }
                if (!parent?.name.startsWith('ATXHeading')) return;
                const opening = from === parent.from; // (else the closing "##" some write)
                const end = opening && state.sliceDoc(to, to + 1) === ' ' ? to + 1 : to;
                if (!isActive(from)) add(from, end, hidden);
                else if (opening && parent.to > end) add(from, end, hang);
                return;
            }
            case 'EmphasisMark':
            case 'StrikethroughMark':
                if (!isActive(from)) add(from, to, hidden);
                return;
            case 'InlineCode':
                codeRanges.push([from, to]);
                add(from, to, mark('cm-inline-code'));
                return;
            case 'CodeMark':
                if (node.node.parent?.name === 'InlineCode' && !isActive(from)) add(from, to, hidden);
                return;
            case 'Link': {
                if (isActive(from)) return;
                const ln = state.doc.lineAt(from);
                if (isEmptyAttachment(ln.text) && /^\[📎/u.test(ln.text) && (ln.number === 1 || !state.doc.line(ln.number - 1).text.trim())) {
                    add(ln.from, ln.to, Decoration.replace({ widget: new RenderedWidget('attachment-empty', '', { choose: chooseFile }), block: true }));
                    return false;
                }
                const att = parseAttachment(ln.text);
                // Only a paragraph of its own is a card (as in the rendered view):
                // right under a text line it would continue that paragraph.
                const prev = ln.number > 1 ? state.doc.line(ln.number - 1).text : '';
                const next = ln.number < state.doc.lines ? state.doc.line(ln.number + 1).text : '';
                if (att && /^\[📎/u.test(ln.text) && !prev.trim() && (!next.trim() || /^\s{0,3}(#|>|[-*+]\s|\d+[.)]\s|```|~~~|<)/.test(next))) {
                    add(ln.from, ln.to, Decoration.replace({ widget: new RenderedWidget('attachment', att.href, { name: att.name, resolve: resolveAttachment }), block: true }));
                    return false;
                }
                const marks = [];
                let url = null;
                for (let c = node.node.firstChild; c; c = c.nextSibling) {
                    if (c.name === 'LinkMark') marks.push(c);
                    if (c.name === 'URL') url = c;
                }
                // One without text ("[](…)", as while typing it) stays as written: hidden, nothing of it would show.
                if (marks.length >= 2 && marks[0].to < marks[1].from) {
                    // A link to a note is a page chip (docs/pages.md).
                    const href = url ? state.sliceDoc(url.from, url.to).replace(/^<|>$/g, '') : '';
                    const page = href && !/^[a-z][a-z0-9+.-]*:/i.test(href) && /\.md(#.*)?$/i.test(href);
                    add(marks[0].from, marks[0].to, hidden);
                    add(marks[0].to, marks[1].from, mark(page ? 'cm-link cm-page-link' : 'cm-link'));
                    add(marks[1].from, to, hidden); // "](url)"
                }
                return false;
            }
            case 'Image': {
                let url = null;
                let alt = '';
                const marks = [];
                for (let c = node.node.firstChild; c; c = c.nextSibling) {
                    if (c.name === 'URL') url = state.sliceDoc(c.from, c.to);
                    if (c.name === 'LinkMark') marks.push(c);
                }
                if (marks.length >= 2) alt = state.sliceDoc(marks[0].to, marks[1].from);
                if (url !== null && !touches(state, from, to)) {
                    const ln = state.doc.lineAt(from);
                    if (ln.from === from && ln.to === to) add(from, from, line('cm-image-line'));
                    add(from, to, Decoration.replace({ widget: new RenderedWidget('image', url.replace(/^<|>$/g, ''), { alt, resolve: resolveImage }) }));
                }
                return false;
            }
            case 'ListItem': {
                let depth = 0; // (of the lists it is in)
                for (let p = node.node.parent; p; p = p.parent) if (p.name === 'BulletList' || p.name === 'OrderedList') depth += 1;
                continuationLines(state, node.node, depth, add);
                return;
            }
            case 'ListMark': {
                // Nested items: widen their leading spaces to a checkbox's width
                // per level, as the desktop indents them (always, so lines keep their place).
                const ln = state.doc.lineAt(from);
                let depth = -1;
                for (let p = node.node.parent; p; p = p.parent) if (p.name === 'BulletList' || p.name === 'OrderedList') depth += 1;
                if (depth > 0 && from > ln.from && !state.sliceDoc(ln.from, from).trim()) {
                    add(ln.from, from, indented(depth));
                }
                const task = node.node.parent?.getChild('Task');
                if (task) add(ln.from, ln.from, line('cm-task-line'));
                // The mark and the space after it are one column, so that the texts line up
                // (and stay where they are when the line is edited).
                const end = state.sliceDoc(to, to + 1) === ' ' ? to + 1 : to;
                if (task) add(from, Math.min(end, task.from), isActive(from) ? hang : hidden);
                else if (!isActive(from) && /^[-*+]$/.test(state.sliceDoc(from, to))) add(from, end, bullet);
                else add(from, end, mark('cm-list-mark'));
                return;
            }
            case 'TaskMarker': {
                const checked = /x/i.test(state.sliceDoc(from, to));
                add(from, state.sliceDoc(to, to + 1) === ' ' ? to + 1 : to, Decoration.replace({ widget: new CheckboxWidget(checked) }));
                if (checked) {
                    const ln = state.doc.lineAt(from);
                    if (to + 1 < ln.to) add(to + 1, ln.to, mark('cm-done'));
                }
                return;
            }
            case 'Blockquote': {
                for (let n = state.doc.lineAt(from).number; n <= state.doc.lineAt(to).number; ++n) {
                    add(state.doc.line(n).from, state.doc.line(n).from, line('cm-quote'));
                }
                return;
            }
            case 'QuoteMark':
                add(from, state.sliceDoc(to, to + 1) === ' ' ? to + 1 : to, isActive(from) ? hang : hidden);
                return;
            case 'HorizontalRule': {
                if (isActive(from)) return;
                const ln = state.doc.lineAt(from);
                const whole = node.node.parent?.name === 'Document';
                add(whole ? ln.from : from, whole ? ln.to : to, Decoration.replace({ widget: new RenderedWidget('hr', '---'), block: whole }));
                return;
            }
            case 'FencedCode': {
                codeRanges.push([from, to]);
                const info = node.node.getChild('CodeInfo');
                const lang = info ? state.sliceDoc(info.from, info.to).trim() : '';
                const text = node.node.getChild('CodeText');
                if (lang === 'mermaid' && text && !touches(state, from, to)) {
                    add(from, to, Decoration.replace({ widget: new RenderedWidget('mermaid', state.sliceDoc(text.from, text.to)), block: true }));
                    return false;
                }
                const firstLine = state.doc.lineAt(from);
                const lastLine = state.doc.lineAt(to);
                let depth = 0;
                for (let p = node.node.parent; p; p = p.parent) if (p.name === 'ListItem') depth += 1;
                // In a list item: a box as far in as the item's text.
                const box = depth ? Decoration.line({ class: 'cm-codeblock', attributes: { style: `margin-left: calc(var(--marks) * ${depth})` } }) : line('cm-codeblock');
                const indent = from - firstLine.from;
                for (let n = firstLine.number; n <= lastLine.number; ++n) {
                    const ln = state.doc.line(n);
                    add(ln.from, ln.from, box);
                    if (depth && n > firstLine.number) add(ln.from, ln.from + Math.min(indent, /^ */.exec(ln.text)[0].length), hidden);
                }
                // The fences are the room above and below the code, as when it is shown; their
                // text is there while the block is edited.
                const closed = lastLine.number > firstLine.number && node.node.getChildren('CodeMark').length > 1;
                const editing = touches(state, from, to);
                add(firstLine.from, firstLine.from, Decoration.line({ class: 'cm-code-top', attributes: lang && !editing ? { 'data-lang': lang } : {} }));
                if (closed) add(lastLine.from, lastLine.from, line('cm-code-bottom'));
                if (depth && indent) add(firstLine.from, from, hidden);
                if (!editing) {
                    add(from, firstLine.to, hidden);
                    if (closed) add(lastLine.from + /^[\s>]*/.exec(lastLine.text)[0].length, lastLine.to, hidden);
                }
                return false;
            }
            case 'Table': {
                codeRanges.push([from, to]);
                if (inDatabase(state, from)) return false; // drawn by ./databaseedit.jsx
                if (!touches(state, from, to)) {
                    add(from, to, Decoration.replace({ widget: new RenderedWidget('table', state.sliceDoc(from, to)), block: true }));
                }
                return false;
            }
            default:
                return undefined;
            }
        },
    });

    // Math: $$…$$ blocks over several lines, then inline/one-line math.
    const doc = state.doc.toString();
    const inCode = (pos) => codeRanges.some(([a, b]) => pos >= a && pos < b);
    const blockRe = /^\$\$[ \t]*\n([\s\S]*?)\n[ \t]*\$\$[ \t]*$/gm;
    let m;
    const blocks = [];
    while ((m = blockRe.exec(doc))) {
        const from = m.index;
        const to = from + m[0].length;
        if (inCode(from)) continue;
        blocks.push([from, to]);
        if (!touches(state, from, to)) add(from, to, Decoration.replace({ widget: new RenderedWidget('math', m[1], { display: true }), block: true }));
    }
    for (const { from: lf, to: lt } of visibleLines(state)) {
        const text = state.sliceDoc(lf, lt);
        if (!text.includes('$')) continue;
        for (const hit of findMath(text)) {
            const from = lf + hit.from;
            const to = lf + hit.to;
            if (inCode(from) || blocks.some(([a, b]) => from >= a && from < b) || touches(state, from, to)) continue;
            add(from, to, Decoration.replace({ widget: new RenderedWidget('math', hit.tex, { display: hit.display }) }));
        }
    }

    decos.sort((a, b) => a.from - b.from || a.value.startSide - b.value.startSide);
    const builder = new RangeSetBuilder();
    let lastTo = -1;
    for (const d of decos) {
        // Replacements must not overlap each other.
        const replacing = d.value.spec.widget !== undefined || d.value === hidden || d.value.spec.block;
        if (replacing && d.from < lastTo && d.from !== d.to) continue;
        builder.add(d.from, d.to, d.value);
        if (replacing && d.to > d.from) lastTo = Math.max(lastTo, d.to);
    }
    return builder.finish();
}

function* visibleLines(state) {
    for (let n = 1; n <= state.doc.lines; ++n) yield state.doc.line(n);
}

/**
 * The live preview extension. @param resolveImage (src) => Promise<{url}|{missing}>
 * @param resolveAttachment (src) => Promise<Library.resolveAttachment result>
 */
export function livePreview(resolveImage, resolveAttachment, chooseFile) {
    const field = StateField.define({
        create: (state) => build(state, resolveImage, resolveAttachment, chooseFile),
        update(value, tr) {
            if (tr.docChanged || tr.selection || syntaxTree(tr.startState) !== syntaxTree(tr.state)) return build(tr.state, resolveImage, resolveAttachment, chooseFile);
            return value;
        },
        provide: (f) => EditorView.decorations.from(f),
    });
    // Not atomic: markup is only hidden on lines without the cursor, so moving
    // onto a line reveals it and every position stays reachable.
    return [field];
}
