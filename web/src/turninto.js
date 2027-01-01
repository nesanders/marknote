// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// "Turn into" in a block's menu: a block's Markdown as another kind of block.
// (The desktop has the same: src/turninto.cpp; cases in
// src/autotests/data/turninto.json.)

import { withoutColors } from './colors.js';
import { countWords, textMask } from './words.js';

/** What a block can be turned into, in the menu's order. */
export const KINDS = ['Text', 'Heading 1', 'Heading 2', 'Heading 3', 'Heading 4', 'Bulleted list', 'Numbered list', 'Checklist', 'Quote', 'Callout', 'Toggle', 'Code block'];

const ITEM = /^([-*+]|\d{1,9}[.)])([ \t]+|$)(\[[ xX]\](?:[ \t]+|$))?/;
const CALLOUT = /^>[ \t]?\[!([A-Za-z]+)\][+-]?[ \t]*(.*)$/;
const FENCE = /^(`{3,}|~{3,})/;

const quoted = (lines) => lines.map((l) => (l ? `> ${l}` : '>'));
/** The fence around lines of code: longer than what starts one of them. */
export const fenceFor = (lines) => '`'.repeat(Math.max(3, ...lines.map((l) => (/^ *(`+)/.exec(l)?.[1].length ?? 0) + 1)));
const indented = (lines, by) => lines.map((l) => (l ? ' '.repeat(by) + l : l));
const unquoted = (lines) => lines.map((l) => l.replace(/^[ \t]*>[ ]?/, ''));

/** The kind of a block, or null for one that stays what it is (a table, a line, a card, a formula, an image …). */
export function kindOf(text) {
    const lines = text.split('\n');
    const first = lines[0];
    if (FENCE.test(first)) return /^(`{3,}|~{3,})[ \t]*mermaid\b/i.test(first) ? null : 'Code block';
    const heading = /^(#{1,6})(?:[ \t]|$)/.exec(first);
    if (heading) return `Heading ${heading[1].length}`;
    const callout = CALLOUT.exec(first);
    if (callout) return callout[1].toLowerCase() === 'toggle' ? 'Toggle' : 'Callout';
    if (/^>/.test(first)) return 'Quote';
    if (/^([-*_])[ \t]*(?:\1[ \t]*){2,}$/.test(first)) return null;
    const item = ITEM.exec(first);
    if (item) return item[3] ? 'Checklist' : /\d/.test(item[1]) ? 'Numbered list' : 'Bulleted list';
    if (/^(<|\$\$|\||\[📎|!\[)/u.test(first) || (lines.length > 1 && /^[ \t]*\|?[ \t]*:?-+:?[ \t]*(\|[ \t]*:?-*:?[ \t]*)*$/.test(lines[1]) && first.includes('|'))) return null;
    // (A heading with a line of "=" or "-" under it.)
    if (lines.length > 1 && /^(=+|-+)[ \t]*$/.test(lines.at(-1))) return lines.at(-1)[0] === '=' ? 'Heading 1' : 'Heading 2';
    return 'Text';
}

/** What is in a block: {text: its lines, more: the lines of the blocks in it}. */
function contentOf(lines, kind) {
    if (kind === 'Code block') {
        const closed = lines.length > 1 && FENCE.test(lines.at(-1).trim());
        return { text: lines.slice(1, closed ? -1 : undefined), more: [] };
    }
    if (kind.startsWith('Heading')) return { text: /^#/.test(lines[0]) ? [lines[0].replace(/^#+[ \t]*/, ''), ...lines.slice(1)] : lines.slice(0, -1), more: [] };
    if (kind === 'Quote' || kind === 'Callout' || kind === 'Toggle') {
        let inner = unquoted(lines);
        if (kind !== 'Quote') {
            const title = CALLOUT.exec(lines[0])[2].replace(/^#{1,6}[ \t]+/, '');
            inner = title ? [title, '', ...inner.slice(1)] : inner.slice(1);
        }
        while (inner.length && !inner[0].trim()) inner.shift();
        const end = inner.findIndex((l) => !l.trim());
        return end < 0 ? { text: inner, more: [] } : { text: inner.slice(0, end), more: inner.slice(end + 1) };
    }
    const item = ITEM.exec(lines[0]);
    if (!item) return { text: lines, more: [] };
    // (What comes with an item is as far in as its text.)
    const by = item[1].length + (item[2].length > 4 ? 1 : Math.max(1, item[2].length));
    const rest = lines.slice(1).map((l) => l.slice(Math.min(by, /^ */.exec(l)[0].length)));
    const at = rest.findIndex((l) => !l.trim() || ITEM.test(l) || /^(>|`{3}|~{3}|#{1,6} )/.test(l));
    const text = [lines[0].slice(item[0].length), ...(at < 0 ? rest : rest.slice(0, at))];
    const more = at < 0 ? [] : rest.slice(at);
    while (more.length && !more[0].trim()) more.shift();
    return { text, more };
}

/** A block (its Markdown, not indented) as another kind; null when it cannot be one, or is that already. */
export function turnInto(markdown, kind) {
    const now = kindOf(markdown);
    if (!now || now === kind || !KINDS.includes(kind)) return null;
    const { text, more } = contentOf(markdown.split('\n'), now);
    if (!text.length) text.push('');
    const after = more.length ? ['', ...more] : [];
    // (What comes after an item's text in it stays a list right under it.)
    const under = (by) => (more.length ? [...(ITEM.test(more[0]) ? [] : ['']), ...indented(more, by)] : []);
    const line = () => text.map((l) => l.replace(/(?: {2,}|\\)$/, '').trim()).filter(Boolean).join(' ');
    const item = (mark, by) => [mark + text[0], ...indented(text.slice(1), by), ...under(by)];
    let out;
    if (kind === 'Text') out = [...text, ...after];
    else if (kind.startsWith('Heading')) out = [`${'#'.repeat(Number(kind.at(-1)))} ${line()}`, ...after];
    else if (kind === 'Bulleted list') out = item('- ', 2);
    else if (kind === 'Numbered list') out = item('1. ', 3);
    else if (kind === 'Checklist') out = item('- [ ] ', 2);
    else if (kind === 'Quote') out = quoted([...text, ...after]);
    else if (kind === 'Callout') out = ['> [!NOTE]', ...quoted([...text, ...after])];
    else if (kind === 'Toggle') out = [`> [!toggle]- ${line()}`, ...quoted(more)];
    else {
        const lines = withoutColors([...text, ...after].join('\n')).split('\n'); // (code has none)
        const fence = fenceFor(lines);
        out = [fence, ...lines, fence];
    }
    return out.map((l) => (l.trim() ? l : l.trimEnd())).join('\n').replace(/^(#+|[-*+]|\d+\.|- \[ \]|> \[!toggle\]-)$/, '$1 ');
}

/**
 * What a link to a block ends with: its first words ("#shopping-for-the-week"), as
 * nothing else in Markdown names a block. Empty for one without words.
 */
export function blockSlug(markdown) {
    const words = [];
    for (const line of textMask(markdown).split('\n')) {
        words.push(...line.replaceAll('\0', '').toLowerCase().split(/[^\p{L}\p{N}\p{M}]+/u).filter(Boolean));
        if (words.length) break;
    }
    return words.slice(0, 8).join('-');
}

/** The line (from 0) of the block a link names; -1: it is not there (anymore). */
export function findSlug(body, slug) {
    const lines = textMask(body).split('\n');
    const want = slug.toLowerCase();
    let near = -1;
    for (let n = 0; n < lines.length; ++n) {
        if (!countWords(lines[n])) continue;
        const words = lines[n].replaceAll('\0', '').toLowerCase().split(/[^\p{L}\p{N}\p{M}]+/u).filter(Boolean);
        const all = words.join('-');
        if (words.slice(0, 8).join('-') === want || all === want) return n;
        if (near < 0 && all.startsWith(want)) near = n;
    }
    return near;
}
