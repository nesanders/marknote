// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Markdown to safe HTML. The lines of a paragraph stay lines, as in the editor
// (text pasted from a PDF has many). Raw HTML in notes is not rendered, output is
// sanitized, and "- [ ]" items become checkboxes that know their source line.

import { splitAlt } from './images.js';
import MarkdownIt from 'markdown-it';
import DOMPurify from 'dompurify';
import { findBlocks, dueInfo, localToday } from './todo.js';
import { parseAttachment, isEmptyAttachment } from './attachments.js';
import * as Database from './database.js';
import { findCards } from './actions.js';
import * as Review from './review.js';
import * as Callouts from './callouts.js';
import { strikethroughRule } from './tildes.js';
import * as Colors from './colors.js';

const md = new MarkdownIt({ html: false, linkify: true, typographer: false, breaks: true });
md.use(strikethroughRule);

// Desktop Marknote links images as file:///…; those are resolved to the copy in
// Drive, never opened. Script-like schemes stay blocked.
md.validateLink = (url) => {
    const s = url.trim().toLowerCase();
    if (/^(javascript|vbscript):/.test(s)) return false;
    if (s.startsWith('data:')) return /^data:image\/(gif|png|jpeg|webp);/.test(s);
    return true;
};

// Source lines of text blocks ("first,end" in the body), so a selection in the
// rendered note can be found in the Markdown (comments, suggested edits).
md.core.ruler.push('marknote_source_lines', (state) => {
    const off = state.env?.lineOffset ?? 0;
    for (const t of state.tokens) {
        if (t.map && t.nesting === 1 && /^(paragraph|heading|th|td|callout_title)_open$/.test(t.type)) t.attrSet('data-sl', `${t.map[0] + off},${t.map[1] + off}`);
    }
});

// Callouts and toggles (docs/callouts.md): a quote whose first line is a marker
// ("[!NOTE]") becomes a box with an icon, or a line that folds what is under it.
md.core.ruler.after('block', 'marknote_callouts', (state) => {
    const { tokens } = state;
    for (let i = 0; i + 2 < tokens.length; ++i) {
        const open = tokens[i];
        const inline = tokens[i + 2];
        if (open.type !== 'blockquote_open' || tokens[i + 1].type !== 'paragraph_open') continue;
        const [first, ...rest] = inline.content.split('\n');
        const marker = Callouts.parseMarker(first);
        if (!marker) continue;
        const close = tokens.findIndex((t, k) => k > i && t.type === 'blockquote_close' && t.level === open.level);
        const line = inline.map[0];
        const meta = { ...marker, line: line + (state.env?.lineOffset ?? 0) };
        open.type = 'callout_open';
        tokens[close].type = 'callout_close';
        open.meta = tokens[close].meta = meta;
        const head = [];
        if (marker.titled) {
            const heading = /^(#{1,6})[ \t]+(.*)$/.exec(marker.title);
            const start = new state.Token('callout_title_open', '', 1);
            const text = new state.Token('inline', '', 0);
            const end = new state.Token('callout_title_close', '', -1);
            start.map = text.map = [line, line + 1];
            text.content = heading ? heading[2] : marker.title;
            text.children = [];
            if (!text.content && marker.kind !== 'toggle') text.content = Callouts.nameOf(marker.kind);
            start.meta = end.meta = { ...meta, level: heading?.[1].length ?? 0 };
            head.push(start, text, end);
        }
        // What follows in the same paragraph may be anything ("- a list").
        const body = [];
        if (rest.length) md.block.parse(rest.join('\n'), md, state.env, body);
        for (const t of body) {
            t.level += open.level + 1;
            if (t.map) t.map = t.map.map((n) => n + line + 1);
        }
        if (marker.foldable) meta.empty = !body.length && close === i + 4;
        tokens.splice(i + 1, 3, ...head, ...body);
    }
});
const icon = (kind) => `<span class="callout-icon" aria-hidden="true"><svg viewBox="0 0 24 24"><path d="${Callouts.ICONS[kind]}"/></svg></span>`;
md.renderer.rules.callout_open = (tokens, idx) => {
    const { kind, foldable, folded, line, titled } = tokens[idx].meta;
    const at = `data-callout-line="${line}"${folded ? '' : ' open'}`;
    if (kind === 'toggle') return `<details class="toggle-block" ${at}>`;
    if (foldable) return `<details class="callout callout-${kind}" ${at}>`;
    return `<div class="callout callout-${kind}" role="note" aria-label="${Callouts.nameOf(kind)}">${icon(kind)}${titled ? '' : '<div class="callout-body">\n'}`;
};
md.renderer.rules.callout_title_open = (tokens, idx) => {
    const { kind, foldable, level } = tokens[idx].meta;
    const cls = `callout-title${level ? ` callout-h${level}` : ''}`;
    const sl = tokens[idx].attrGet('data-sl');
    return `${foldable ? `<summary class="${cls}">${kind === 'toggle' ? '' : icon(kind)}` : `<div class="${cls}">`}<span class="callout-text"${sl ? ` data-sl="${sl}"` : ''}>`;
};
md.renderer.rules.callout_title_close = (tokens, idx) => `</span></${tokens[idx].meta.foldable ? 'summary' : 'div'}><div class="callout-body">\n`;
md.renderer.rules.callout_close = (tokens, idx) => {
    const { foldable, empty } = tokens[idx].meta;
    return `${empty ? '<p class="callout-empty">Empty</p>\n' : ''}</div></${foldable ? 'details' : 'div'}>\n`;
};

md.core.ruler.after('inline', 'marknote_tasks', (state) => {
    const tokens = state.tokens;
    for (let i = 2; i < tokens.length; ++i) {
        const t = tokens[i];
        if (t.type !== 'inline' || tokens[i - 1].type !== 'paragraph_open' || tokens[i - 2].type !== 'list_item_open') continue;
        const m = /^\[([ xX])\][ \t]/.exec(t.content);
        if (!m || !t.children?.length || t.children[0].type !== 'text') continue;
        t.children[0].content = t.children[0].content.replace(/^\[[ xX]\][ \t]/, '');
        const box = new state.Token('html_inline', '', 0);
        const line = tokens[i - 2].map ? tokens[i - 2].map[0] + (state.env?.lineOffset ?? 0) : -1;
        box.content = `<input type="checkbox" class="task" data-line="${line}"${m[1] === ' ' ? '' : ' checked'}>`;
        t.children.unshift(box);
        tokens[i - 2].attrJoin('class', 'task-item');
    }
});

// html: false escapes raw HTML, but our own checkbox tokens must pass through.
md.renderer.rules.html_inline = (tokens, idx) => tokens[idx].content;

// Attachments (docs/attachments.md): a paragraph that is only "[📎 Name](file)"
// becomes a placeholder that extras.enhance() turns into a card.
md.core.ruler.after('inline', 'marknote_attachments', (state) => {
    const tokens = state.tokens;
    for (let i = 0; i + 2 < tokens.length; ++i) {
        // Top-level paragraphs only (not in a quote or list), as on the desktop.
        if (tokens[i].type !== 'paragraph_open' || tokens[i].level !== 0 || tokens[i + 1].type !== 'inline' || tokens[i + 2].type !== 'paragraph_close') continue;
        const line = tokens[i].map ? tokens[i].map[0] + (state.env?.lineOffset ?? 0) : -1;
        if (isEmptyAttachment(tokens[i + 1].content)) {
            const t = new state.Token('html_block', '', 0);
            t.content = `<div class="attachment attachment-empty" data-line="${line}" role="button">📎 Drop a file here, or click to choose a file</div>\n`;
            tokens.splice(i, 3, t);
            continue;
        }
        const att = parseAttachment(tokens[i + 1].content);
        if (!att) continue;
        const t = new state.Token('html_block', '', 0);
        t.content = `<div class="attachment" data-attachment="${md.utils.escapeHtml(att.href)}" data-name="${md.utils.escapeHtml(att.name)}" data-line="${line}">📎 ${md.utils.escapeHtml(att.name)}</div>\n`;
        tokens.splice(i, 3, t);
    }
});

// ---- Math: $inline$, $$display$$ (same syntax md4qt parses on desktop) ----

function mathInline(state, silent) {
    const src = state.src;
    const start = state.pos;
    if (src[start] !== '$') return false;
    const display = src[start + 1] === '$';
    const open = display ? 2 : 1;
    const first = src[start + open];
    if (first === undefined || (!display && /\s/.test(first))) return false;
    let pos = start + open;
    while (pos < state.posMax) {
        if (src[pos] === '\\') {
            pos += 2;
            continue;
        }
        if (src[pos] === '$' && (!display || src[pos + 1] === '$')) {
            if (!display && (/\s/.test(src[pos - 1]) || /\d/.test(src[pos + 1] ?? ''))) {
                pos += 1;
                continue;
            }
            break;
        }
        pos += 1;
    }
    if (pos >= state.posMax) return false;
    const tex = src.slice(start + open, pos);
    if (!tex.trim()) return false;
    if (!silent) {
        const t = state.push('math_inline', 'span', 0);
        t.content = tex;
        t.meta = { display };
    }
    state.pos = pos + open;
    return true;
}

function mathBlock(state, startLine, endLine, silent) {
    const start = state.bMarks[startLine] + state.tShift[startLine];
    const max = state.eMarks[startLine];
    if (state.src.slice(start, start + 2) !== '$$') return false;
    let firstLine = state.src.slice(start + 2, max);
    let next = startLine;
    let lastLine = '';
    let found = false;
    if (firstLine.trim().endsWith('$$') && firstLine.trim().length > 2) {
        firstLine = firstLine.trim().slice(0, -2);
        found = true;
    }
    while (!found) {
        next += 1;
        if (next >= endLine) return false;
        const s = state.bMarks[next] + state.tShift[next];
        const line = state.src.slice(s, state.eMarks[next]);
        if (line.trim().endsWith('$$')) {
            lastLine = line.trim().slice(0, -2);
            found = true;
        }
    }
    if (silent) return true;
    const t = state.push('math_block', 'div', 0);
    t.block = true;
    t.content = (firstLine.trim() ? firstLine + '\n' : '')
        + (next > startLine ? state.getLines(startLine + 1, next, state.tShift[startLine], true) : '')
        + (lastLine.trim() ? lastLine : '');
    t.map = [startLine, next + 1];
    state.line = next + 1;
    return true;
}

md.inline.ruler.after('escape', 'math_inline', mathInline);
md.block.ruler.before('fence', 'math_block', mathBlock, { alt: ['paragraph', 'reference', 'blockquote', 'list'] });
md.renderer.rules.math_inline = (tokens, idx) => {
    const t = tokens[idx];
    const cls = t.meta?.display ? 'math display' : 'math';
    return `<span class="${cls}" data-tex="${encodeURIComponent(t.content)}">${md.utils.escapeHtml(t.content)}</span>`;
};
md.renderer.rules.math_block = (tokens, idx) => {
    const tex = tokens[idx].content.trim();
    return `<div class="math display" data-tex="${encodeURIComponent(tex)}">${md.utils.escapeHtml(tex)}</div>\n`;
};

// Coloured text (docs/colors.md): spans with the colours of the palette, and no other
// HTML. They get classes, not the colour itself, which would not suit light and dark.
md.inline.ruler.after('escape', 'marknote_colors', (state, silent) => {
    const tag = Colors.tagAt(state.src, state.pos);
    if (!tag || state.pos + tag.length > state.posMax) return false;
    const span = Colors.colorMarks(state.src.slice(state.pos, state.posMax))[0];
    if (span?.start !== 0) return false;
    const { pos, posMax } = state;
    if (!silent) {
        const open = state.push('color_open', 'span', 1);
        for (const [css, part] of [[tag.color, 'text'], [tag.back, 'back']]) if (css) open.attrJoin('class', `md-${part}-${Colors.nameOf(css)}`);
        state.pos = pos + span.from;
        state.posMax = pos + span.to;
        state.md.inline.tokenize(state);
        state.push('color_close', 'span', -1);
    }
    state.pos = pos + span.end;
    state.posMax = posMax;
    return true;
});

// ("https://a.b/c.<span …>": the full stop is not of the address.)
const { matchAtStart } = md.linkify;
md.linkify.matchAtStart = (text) => matchAtStart.call(md.linkify, text.split('<', 1)[0]);

// Images are filled in later (from Drive, or the web for http links).
md.renderer.rules.image = (tokens, idx) => {
    const t = tokens[idx];
    const { alt, width } = splitAlt(t.children ? md.renderer.renderInlineAsText(t.children, md.options, {}) : t.content);
    const title = md.utils.escapeHtml(t.attrGet('title') ?? '');
    const alone = tokens.length === 1 && title; // its title is a caption (docs/images.md)
    return `<img data-src="${md.utils.escapeHtml(t.attrGet('src') ?? '')}" alt="${md.utils.escapeHtml(alt)}"${title && !alone ? ` title="${title}"` : ''}${width ? ` width="${width}"` : ''} loading="lazy">`
        + (alone ? `<span class="image-caption">${title}</span>` : '');
};

md.renderer.rules.fence = (tokens, idx) => {
    const t = tokens[idx];
    const lang = (t.info || '').trim().split(/\s+/)[0];
    if (lang === 'mermaid') {
        // Encoded: the sanitizer drops attribute values containing "-->".
        return `<div class="mermaid-block" data-src="${encodeURIComponent(t.content)}"><pre class="code"><code>${md.utils.escapeHtml(t.content)}</code></pre></div>\n`;
    }
    const label = lang ? `<span class="code-lang">${md.utils.escapeHtml(lang)}</span>` : '';
    const copy = '<button type="button" class="code-copy" title="Copy the code">Copy</button>';
    return `<pre class="code">${label}${copy}<code>${md.utils.escapeHtml(t.content)}</code></pre>\n`;
};

const esc = (t) => md.utils.escapeHtml(t);

function dueChip(item, line, today) {
    if (!item.due) {
        return item.checked ? '' : `<button type="button" class="due-add" data-due-line="${line}" aria-label="Add due date" title="Add due date">📅</button>`;
    }
    const { label } = dueInfo(item.due, today);
    const state = item.checked ? '' : dueInfo(item.due, today).state;
    return `<button type="button" class="due-chip${state ? ' ' + state : ''}" data-due-line="${line}" data-due="${item.due}" title="Due ${item.due}">📅 ${esc(label)}</button>`;
}

function todoItem(item, today) {
    const extra = item.extra.length ? md.render(item.extra.map((l) => l.replace(/^ {1,4}|^\t/, '')).join('\n'), { lineOffset: item.line + 1, references: noteRefs }) : '';
    const done = item.done ? `<span class="done-date" title="Completed ${item.done}">✓ ${esc(dueInfo(item.done, today).label)}</span>` : '';
    return `<li class="task-item todo-item${item.checked ? ' checked' : ''}"><div class="todo-row">`
        + (item.checked ? '' : `<span class="todo-grip" data-drag-line="${item.line}" title="Drag to reorder, or onto another to-do list" aria-hidden="true">⠿</span>`)
        + `<input type="checkbox" class="task" data-line="${item.line}"${item.checked ? ' checked' : ''}> `
        + `<span class="todo-text">${md.renderInline(item.text, { references: noteRefs })}</span>${dueChip(item, item.line, today)}${done}</div>${extra}</li>`;
}

/** HTML for one to-do block (docs/todo.md); data-line attributes point into the body. */
function renderTodo(block, today) {
    const sort = block.options.sort === 'due';
    let html = `<div class="todo-block" data-todo-line="${block.start}">`
        + `<div class="todo-head"><span class="block-label">To-do</span><button type="button" class="todo-sort" data-todo-sort="${sort ? 'manual' : 'due'}" data-line="${block.start}" `
        + `title="Change the order">${sort ? 'By due date' : 'Manual order'}</button></div>`
        + `<ul class="todo-list">${block.open.map((it) => todoItem(it, today)).join('')}</ul>`
        + `<div class="todo-add"><input type="text" class="todo-new" data-todo-add="${block.start}" placeholder="Add item" aria-label="Add item" enterkeyhint="done"></div>`;
    if (block.done.length) {
        html += `<details class="todo-done" data-done-line="${block.start}"><summary>Done (${block.done.length})</summary>`
            + `<ul class="todo-list">${block.done.map((it) => todoItem(it, today)).join('')}</ul></details>`;
    }
    return html + '</div>\n';
}

/** An action card (docs/todo.md): a placeholder the note view draws the live card into (ui/actioncards.js). */
function renderCard(card) {
    return `<div class="action-card-host" data-action-line="${card.start}"></div>\n`;
}

/**
 * A database block: a placeholder the note view mounts the interactive table
 * into (ui/DatabaseView.jsx), holding the rows as a plain table until then.
 */
function renderDatabase(db) {
    const head = db.columns.map((c) => `<th>${esc(c.name)}</th>`).join('');
    const body = db.rows.map((r) => `<tr>${r.map((v) => `<td>${esc(v)}</td>`).join('')}</tr>`).join('');
    return `<div class="db-block" data-db-line="${db.start}"><table class="db-static"><thead><tr>${head}</tr></thead><tbody>${body}</tbody></table></div>\n`;
}

/** Renders the body, with to-do blocks drawn by renderTodo and the rest by markdown-it. */
// Link reference definitions of the note being rendered ("[x]: https://…"),
// shared by all its parts: to-do blocks split the note into several renders.
let noteRefs;

function renderWithTodos(text, today = localToday()) {
    // Comments and suggested edits (docs/review.md): the data line is not
    // shown, and the markers left in the HTML become <ins>/<del>/<mark>.
    const { body, data } = Review.split(text);
    return Review.renderHtml(renderBody(body, today), data);
}

function renderBody(body, today) {
    const cards = body.includes('marknote-action') ? findCards(body).map((c) => ({ start: c.start, end: c.end, card: true })) : [];
    const blocks = [...findBlocks(body), ...Database.findBlocks(body).map((b) => ({ ...b, database: true })), ...cards].sort((a, b) => a.start - b.start);
    if (!blocks.length) return md.render(body);
    const env = {};
    md.parse(body, env);
    noteRefs = env.references ?? {};
    try {
        return renderParts(body, blocks, today);
    } finally {
        noteRefs = undefined;
    }
}

function renderParts(body, blocks, today) {
    const lines = body.split('\n');
    let html = '';
    let at = 0;
    for (const b of blocks) {
        if (b.start < at) continue; // inside the block before (cannot be drawn twice)
        if (b.start > at) html += md.render(lines.slice(at, b.start).join('\n'), { lineOffset: at, references: noteRefs });
        html += b.card ? renderCard(b) : b.database ? renderDatabase(b) : renderTodo(b, today);
        at = b.end;
    }
    if (at < lines.length) html += md.render(lines.slice(at).join('\n'), { lineOffset: at, references: noteRefs });
    return html;
}

let hooked = false;

/** One line of Markdown as inline HTML (a database cell), sanitized like a note. */
export function renderInlineMarkdown(text) {
    ensureHook();
    return DOMPurify.sanitize(md.renderInline(text, { references: {} }), { ADD_ATTR: ['target'], FORBID_TAGS: ['style', 'form'] });
}

export function renderMarkdown(body) {
    ensureHook();
    return DOMPurify.sanitize(renderWithTodos(body), { ADD_ATTR: ['data-rv', 'data-sl', 'data-line', 'target', 'data-src', 'data-tex', 'loading', 'data-attachment', 'data-name'], FORBID_TAGS: ['style', 'form'] });
}

function ensureHook() {
    if (!hooked && typeof window !== 'undefined') {
        DOMPurify.addHook('afterSanitizeAttributes', (node) => {
            if (node.tagName === 'A') {
                const href = node.getAttribute('href') ?? '';
                if (/^[a-z][a-z0-9+.-]*:/i.test(href)) {
                    node.setAttribute('target', '_blank');
                    node.setAttribute('rel', 'noopener noreferrer');
                } else {
                    node.setAttribute('data-note-link', href);
                }
            }
        });
        hooked = true;
    }
}

/** Toggle the checkbox of the list item starting at a body line. */
export function toggleTask(body, line, checked) {
    const lines = body.split('\n');
    if (line < 0 || line >= lines.length) return body;
    lines[line] = lines[line].replace(/^(\s*(?:[-*+]|\d+[.)])\s+)\[[ xX]\]/, `$1[${checked ? 'x' : ' '}]`);
    return lines.join('\n');
}

/** Unsanitized HTML, for tests. */
export function renderUnsafeForTests(body) {
    return renderWithTodos(body, '2026-11-25');
}
