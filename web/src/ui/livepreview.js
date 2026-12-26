// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Live preview for the Markdown editor: the text stays exactly as written (no
// reformatting, so desktop and web never fight over a note's layout), but
// Markdown syntax is hidden and rendered everywhere except on the lines being
// edited. Checkboxes can be ticked, and images, math, diagrams and tables show
// rendered; click one to edit its source.

import { decorateChips } from './pagechips.js';
import { isolateHistory } from '@codemirror/commands';
import { syntaxTree, ensureSyntaxTree } from '@codemirror/language';
import { RangeSetBuilder, StateField } from '@codemirror/state';
import { Decoration, EditorView, WidgetType } from '@codemirror/view';
import { renderMarkdown } from '../markdown.js';
import { renderMath, renderMermaid } from '../extras.js';
import { toggleInEditor } from './todoedit.js';
import { inDatabase } from './databaseedit.jsx';
import { CalloutHead, CalloutPlaceholder, callouts, lineLooks, textStart } from './calloutedit.js';
import { MIN_WIDTH, imageMarkdown, parseImage } from '../images.js';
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

/** The image at a position: {from, to, image (images.js)}, or null. */
export function imageAt(state, pos) {
    for (let n = syntaxTree(state).resolveInner(pos, 1); n; n = n.parent) {
        const image = n.name === 'Image' && parseImage(state.sliceDoc(n.from, n.to));
        if (image) return { from: n.from, to: n.to, image };
    }
    return null;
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
        return other.kind === this.kind && other.source === this.source && other.extra.display === this.extra.display && other.extra.name === this.extra.name && other.extra.around === this.extra.around
            && other.extra.alt === this.extra.alt && other.extra.width === this.extra.width && other.extra.caption === this.extra.caption;
    }
    /** The same image, of another width or with another caption: not drawn anew (it would be gone for a moment). */
    updateDOM(el) {
        if (this.kind !== 'image' || el.dataset?.src !== this.source || !el.querySelector('img')) return false;
        this.fitImage(el);
        return true;
    }
    fitImage(el) {
        el.fit = () => this.fitImage(el); // (for the handle, which stays while the widgets change)
        const img = el.querySelector('img');
        img.alt = this.extra.alt ?? '';
        if (this.extra.width) img.width = this.extra.width;
        else img.removeAttribute('width');
        let caption = el.querySelector('.image-caption');
        if (this.extra.caption) {
            caption ??= el.appendChild(Object.assign(document.createElement('span'), { className: 'image-caption', title: 'Change the caption' }));
            caption.textContent = this.extra.caption;
        } else caption?.remove();
    }
    /** A handle at the side of an image: dragging it makes the image as wide as that; a double click, its own size again. */
    resizer(view, el, frame, img) {
        const handle = frame.appendChild(document.createElement('span'));
        handle.className = 'image-resize';
        handle.title = 'Drag to resize; double-click for the original size';
        const set = (width) => {
            const at = imageAt(view.state, view.posAtDOM(el));
            if (at && at.image.width !== width) {
                view.dispatch({ changes: { from: at.from, to: at.to, insert: imageMarkdown({ ...at.image, width }) }, userEvent: 'input.resize', annotations: isolateHistory.of('full') });
            }
        };
        const blocked = () => {
            const no = this.extra.blocked?.();
            if (no) el.fit();
            return no;
        };
        handle.addEventListener('mousedown', (e) => {
            e.preventDefault();
            e.stopPropagation();
        });
        handle.addEventListener('dblclick', (e) => {
            e.preventDefault();
            if (!blocked()) set(0);
        });
        handle.addEventListener('pointerdown', (e) => {
            if (e.button !== 0) return;
            e.preventDefault();
            e.stopPropagation();
            handle.setPointerCapture(e.pointerId);
            const start = { x: e.clientX, width: img.getBoundingClientRect().width };
            const most = el.getBoundingClientRect().width;
            let width = null;
            el.classList.add('resizing');
            const move = (ev) => {
                if (width === null && Math.abs(ev.clientX - start.x) < 3) return;
                width = Math.round(Math.max(MIN_WIDTH, Math.min(most, start.width + ev.clientX - start.x)));
                img.width = width;
            };
            const up = (ev) => {
                handle.removeEventListener('pointermove', move);
                handle.removeEventListener('pointerup', up);
                handle.removeEventListener('pointercancel', up);
                el.classList.remove('resizing');
                if (width === null) return;
                if (ev.type === 'pointercancel') el.fit();
                else if (!blocked()) set(width);
            };
            handle.addEventListener('pointermove', move);
            handle.addEventListener('pointerup', up);
            handle.addEventListener('pointercancel', up);
        });
    }
    toDOM(view) {
        const block = this.kind !== 'math' || this.extra.display;
        const el = document.createElement(block ? 'div' : 'span');
        el.className = `cm-rendered cm-rendered-${this.kind}` + (block ? ' cm-rendered-block' : '');
        el.title = 'Click to edit';
        if (this.extra.around) {
            // In a callout or toggle: as far in as its text, and the box goes on around it.
            const [cls, style] = this.extra.around.split('|');
            el.className += ` cm-boxed ${cls}`;
            el.style.cssText = style;
        }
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
                    fillAttachmentCard(card, this.extra.name, info, this.extra.convert && ((button) => this.extra.convert(button, { pos: view.posAtDOM(el) })));
                    after();
                }).catch(() => {});
        } else if (this.kind === 'image') {
            el.dataset.src = this.source;
            const frame = el.appendChild(document.createElement('span'));
            frame.className = 'image-frame';
            const img = frame.appendChild(document.createElement('img'));
            this.resizer(view, el, frame, img);
            this.fitImage(el);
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
            if (e.target.closest?.('a, .att-convert')) return; // an attachment's Drive or download link
            if (this.kind === 'attachment-empty') {
                e.preventDefault();
                this.extra.choose?.(view.posAtDOM(el)); // choose a file for this block
                return;
            }
            e.preventDefault();
            const pos = view.posAtDOM(el);
            if (e.target.closest?.('.image-caption')) return this.extra.editCaption?.(pos);
            view.dispatch({ selection: { anchor: Math.min(pos + (this.kind === 'hr' ? 0 : 1), view.state.doc.length) } });
            view.focus();
        });
        return el;
    }
    ignoreEvent(event) {
        return !!event.target.closest?.('a, .att-convert, .image-resize, .image-caption'); // links in an attachment card work as links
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
        if (text < 0) continue;
        if (ln.text[text] === '>') {
            // (In a quote.)
            const [marks, spaces] = /^[\s>]*>[ \t]?([ \t]*)/.exec(ln.text);
            if (spaces && ln.length > marks.length) add(ln.from + marks.length - spaces.length, ln.from + marks.length, indented(depth));
            continue;
        }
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

/** How many quotes a block is in. */
function quoteDepth(node) {
    let depth = 0;
    for (let p = node.parent; p; p = p.parent) if (p.name === 'Blockquote') depth += 1;
    return depth;
}

/** The lines of a block without the marks of the quotes it is in (its first line has none left). */
const unquoted = (text, depth) => (depth ? text.replace(new RegExp(`\\n(?:[ \\t]*>[ \\t]?){1,${depth}}`, 'g'), '\n') : text);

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

function build(state, resolveImage, resolveAttachment, chooseFile, imageEnv) {
    const decos = [];
    // (An empty mark is an error that would undo the edit being made.)
    const add = (from, to, deco) => (from < to || deco.point) && decos.push(deco.range(from, to));
    const active = activeLines(state);
    const isActive = (pos) => active.has(state.doc.lineAt(pos).number);
    const tree = ensureSyntaxTree(state, state.doc.length, 250) ?? syntaxTree(state);
    const codeRanges = [];
    // Callouts and toggles (./calloutedit.js): their lines are as far in as the
    // box and the arrow want, and their marks are never shown.
    const { items } = state.field(callouts, false) ?? { items: [] };
    const looks = items.length ? lineLooks(state) : null;
    const boxed = (pos) => looks !== null && items.some((i) => pos >= i.lineFrom && pos <= i.to);
    /** Something drawn in place of whole lines. */
    const addBlock = (from, to, kind, source, extra = {}) => {
        const first = state.doc.lineAt(from);
        const last = state.doc.lineAt(to);
        const [a, b] = [looks?.get(first.number), looks?.get(last.number)];
        const around = a && b ? { cls: `${a.cls} ${b.endCls}`, style: `${a.style}; ${b.end}` } : undefined;
        add(around ? first.from : from, around ? last.to : to, Decoration.replace({ widget: new RenderedWidget(kind, source, around ? { ...extra, around: around.cls + '|' + around.style } : extra), block: true }));
    };
    for (const [n, look] of looks ?? []) {
        const ln = state.doc.line(n);
        add(ln.from, ln.from, Decoration.line({ class: `cm-boxed ${look.cls} ${look.endCls}`, attributes: { style: `${look.style}; ${look.end}` } }));
        const item = items.find((i) => i.line === n);
        const start = textStart(state, ln);
        if (item) add(ln.from, start, Decoration.replace({ widget: new CalloutHead(item, look.left) }));
        else if (start > ln.from) add(ln.from, start, hidden);
        if (item && item.textAt === item.lineTo && (item.titled || item.lastLine === n)) add(ln.to, ln.to, Decoration.widget({ widget: new CalloutPlaceholder(item), side: 1 }));
        if (item?.folded && item.to > item.lineTo) add(item.lineTo, item.to, hidden);
    }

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
                if (items.some((i) => i.from === from)) return false; // "[!NOTE]"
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
                    add(ln.from, ln.to, Decoration.replace({ widget: new RenderedWidget('attachment', att.href, { name: att.name, resolve: resolveAttachment, convert: imageEnv.convertCsv }), block: true }));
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
                    add(marks[0].to, marks[1].from, Decoration.mark({ class: page ? 'cm-link cm-page-link' : 'cm-link', attributes: href ? { 'data-href': href, title: `Ctrl+click opens ${page ? 'the note' : href}` } : {} }));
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
                    // Its title is a caption where it is a picture of its own (docs/images.md).
                    const image = parseImage(state.sliceDoc(from, to)) ?? { alt, width: 0, caption: '' };
                    const text = node.node.parent;
                    const alone = /^(Paragraph|Task)$/.test(text?.name) && text.to === to && /^(?:\[[ xX]\][ \t]+|\[![A-Za-z]+\][^\n]*\n[ \t>]*)?$/.test(state.sliceDoc(text.from, from));
                    add(from, to, Decoration.replace({ widget: new RenderedWidget('image', url.replace(/^<|>$/g, ''), { ...image, caption: alone ? image.caption : '', resolve: resolveImage, ...imageEnv }) }));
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
                const start = boxed(from) ? textStart(state, ln) : ln.from;
                if (depth > 0 && from > start && !state.sliceDoc(start, from).trim()) {
                    add(start, from, indented(depth));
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
                    if (boxed(state.doc.line(n).from)) continue;
                    add(state.doc.line(n).from, state.doc.line(n).from, line('cm-quote'));
                }
                return;
            }
            case 'QuoteMark':
                if (boxed(from)) return;
                {
                    // (With nothing after it yet, it is there as typed: the browser would put a letter
                    // typed after a mark in the margin before the mark's space.)
                    const end = state.sliceDoc(to, to + 1) === ' ' ? to + 1 : to;
                    if (!isActive(from)) add(from, end, hidden);
                    else if (end < state.doc.lineAt(from).to) add(from, end, hang);
                }
                return;
            case 'HorizontalRule': {
                if (isActive(from)) return;
                const ln = state.doc.lineAt(from);
                const whole = node.node.parent?.name === 'Document';
                if (whole || boxed(from)) addBlock(ln.from, ln.to, 'hr', '---');
                else add(from, to, Decoration.replace({ widget: new RenderedWidget('hr', '---') }));
                return;
            }
            case 'FencedCode': {
                codeRanges.push([from, to]);
                const info = node.node.getChild('CodeInfo');
                const lang = info ? state.sliceDoc(info.from, info.to).trim() : '';
                const text = node.node.getChild('CodeText');
                if (lang === 'mermaid' && text && !touches(state, from, to)) {
                    addBlock(from, to, 'mermaid', unquoted(state.sliceDoc(text.from, text.to), quoteDepth(node.node)));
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
                    if (closed) add(boxed(from) ? textStart(state, lastLine) : lastLine.from + /^[\s>]*/.exec(lastLine.text)[0].length, lastLine.to, hidden);
                }
                return false;
            }
            case 'Table': {
                codeRanges.push([from, to]);
                if (inDatabase(state, from)) return false; // drawn by ./databaseedit.jsx
                if (!touches(state, from, to)) {
                    addBlock(from, to, 'table', unquoted(state.sliceDoc(from, to), quoteDepth(node.node)));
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
export function livePreview(resolveImage, resolveAttachment, chooseFile, imageEnv = {}) {
    const field = StateField.define({
        create: (state) => build(state, resolveImage, resolveAttachment, chooseFile, imageEnv),
        update(value, tr) {
            if (tr.docChanged || tr.selection || syntaxTree(tr.startState) !== syntaxTree(tr.state) || tr.startState.field(callouts, false) !== tr.state.field(callouts, false)) return build(tr.state, resolveImage, resolveAttachment, chooseFile, imageEnv);
            return value;
        },
        provide: (f) => EditorView.decorations.from(f),
    });
    // Not atomic: markup is only hidden on lines without the cursor, so moving
    // onto a line reveals it and every position stays reachable.
    return [field];
}
