// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Struck-through text is written with one tilde on each side (as the desktop's button
// did) or two (as both apps' buttons do); GitHub reads both as well. The libraries used here
// know only two, so what a tilde does is decided here, for all of them.

const SPACE = /[\s\u00a0]/u;
const MARK = /[\p{P}\p{S}]/u;

/**
 * The tildes that start at i: {length, open, close}, whether they can begin and end
 * struck-through text. Null if they are part of a longer row, which is only text.
 */
export function tildesAt(s, i) {
    if (s[i] !== '~' || s[i - 1] === '~') return null;
    const length = s[i + 1] === '~' ? 2 : 1;
    const before = s[i - 1] ?? ' ';
    const after = s[i + length] ?? ' ';
    if (after === '~') return null;
    const open = !SPACE.test(after) && (!MARK.test(after) || SPACE.test(before) || MARK.test(before));
    const close = !SPACE.test(before) && (!MARK.test(before) || SPACE.test(after) || MARK.test(after));
    return { length, open, close };
}

/** For markdown-it. */
export function strikethroughRule(md) {
    md.inline.ruler.at('strikethrough', (state, silent) => {
        const at = state.pos;
        const tildes = silent ? null : tildesAt(state.src, at);
        if (!tildes) return false;
        const text = '~'.repeat(tildes.length);
        state.push('text', '', 0).content = text;
        // (Named by their number: one tilde is never closed by two.)
        state.delimiters.push({ marker: text, length: 0, token: state.tokens.length - 1, end: -1, open: tildes.open, close: tildes.close });
        state.pos += tildes.length;
        return true;
    });
    const pair = (state, delimiters) => {
        for (const from of delimiters) {
            if (from.end < 0 || (from.marker !== '~' && from.marker !== '~~')) continue;
            for (const [delimiter, type, nesting] of [[from, 's_open', 1], [delimiters[from.end], 's_close', -1]]) {
                Object.assign(state.tokens[delimiter.token], { type, tag: 's', nesting, markup: from.marker, content: '' });
            }
        }
    };
    md.inline.ruler2.at('strikethrough', (state) => {
        pair(state, state.delimiters);
        for (const meta of state.tokens_meta) if (meta?.delimiters) pair(state, meta.delimiters);
    });
}

const PAIRS = [1, 2].map(() => ({ resolve: 'Strikethrough', mark: 'StrikethroughMark' }));

/** For the editor's parser (@lezer/markdown), in place of its own rule and of ~subscript~. */
export const strikethroughSyntax = {
    remove: ['Subscript', 'Strikethrough'],
    parseInline: [{
        name: 'Tildes',
        parse(cx, next, pos) {
            const tildes = next === 126 ? tildesAt(cx.text, pos - cx.offset) : null;
            return tildes ? cx.addDelimiter(PAIRS[tildes.length - 1], pos, pos + tildes.length, tildes.open, tildes.close) : -1;
        },
        after: 'Emphasis',
    }],
};
