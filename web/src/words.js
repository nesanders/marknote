// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The words of a note, without its Markdown: for the word count, and for changing
// the case of the text but not of what is around it. The desktop does the same
// (src/words.cpp; cases in src/autotests/data/words.json).

const DEST = String.raw`(?:<[^>\n]*>|[^\s()]*(?:\([^\s()]*\)[^\s()]*)*)`;
const TITLE = String.raw`(?:[ \t]+(?:"(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)*'))?`;
const LABEL = String.raw`(?:[^\]\\\n]|\\.)*`;

/** Fenced code (its content is text, a diagram is not), then what is no text elsewhere, by what is left of it. */
const FENCE = /^([ \t>]*(?:(?:[-*+]|\d{1,9}[.)])[ \t]+)?)(`{3,}|~{3,})([^`\n]*)$/;
const MARKUP = new RegExp([
    // What a line begins with: quote, list, checkbox, heading, callout.
    String.raw`(?<start>^(?:[ \t]*(?:>|(?:[-*+]|\d{1,9}[.)])(?=[ \t]|$)(?:[ \t]+\[[ xX]\](?=[ \t]|$))?|#{1,6}(?=[ \t]|$)|\[![A-Za-z]+\][+-]?))+)`,
    String.raw`(?<comment><!--[\s\S]*?(?:-->|$(?![\s\S])))`,
    String.raw`(?<escape>\\[!-/:-@\[-\x60{-~])`,
    String.raw`(?<code>(?<!\x60)(?<ticks>\x60+)(?!\x60)[^\n]*?[^\x60\n]\k<ticks>(?!\x60))`,
    String.raw`(?<math>\$\$[\s\S]+?\$\$|\$(?=[^\s$])[^$\n]*?(?<=[^\s\\])\$(?![0-9]))`,
    String.raw`(?<image>!\[${LABEL}\]\([ \t]*${DEST}(?<caption>${TITLE})[ \t]*\))`,
    String.raw`(?<file>\[📎${LABEL}\]\([ \t]*${DEST}${TITLE}[ \t]*\))`,
    String.raw`(?<link>\]\([ \t]*${DEST}${TITLE}[ \t]*\)|\]\[[^\]\n]*\]|\[|\])`,
    // Suggestions and comments (docs/review.md): the text as it would be.
    String.raw`(?<review>\{--[\s\S]*?--\}|\{~~[\s\S]*?~>|~~\}|\{\+\+|\+\+\}|\{==|==\}|\{>>[\s\S]*?<<\}|\{#[A-Za-z0-9_-]+\})`,
    String.raw`(?<address><?(?:https?|ftp|mailto|file):[^\s<>)\]]+>?)`,
    String.raw`(?<span><\/?span(?=[ \t>])[^<>\n]*>)`, // colors (docs/colors.md)
    String.raw`(?<tag><\/?[A-Za-z][^<>\n]*>|&(?:[A-Za-z][A-Za-z0-9]*|#[0-9]+|#[xX][0-9A-Fa-f]+);)`,
    String.raw`(?<mark>\*+|~+|(?<![\p{L}\p{N}])_+|_+(?![\p{L}\p{N}]))`,
].join('|'), 'gmu');

/** In place of markup in the middle of a word ("un**believ**able"); a space is in place of any other. */
const NOTHING = '\0';

function maskText(md) {
    return md.replace(MARKUP, (all, ...rest) => {
        const g = rest.at(-1);
        if (g.code !== undefined) return NOTHING.repeat(g.ticks.length) + all.slice(g.ticks.length, -g.ticks.length) + NOTHING.repeat(g.ticks.length);
        if (g.caption) { // the caption is text
            const at = all.lastIndexOf(g.caption) + g.caption.length - g.caption.trimStart().length + 1;
            const text = g.caption.trimStart().slice(1, -1);
            return ' '.repeat(at) + text + ' '.repeat(all.length - at - text.length);
        }
        if (g.escape !== undefined) return NOTHING + all[1];
        return (g.link ?? g.review ?? g.span ?? g.mark) !== undefined ? NOTHING.repeat(all.length) : ' '.repeat(all.length);
    });
}

/** The text of a note, as long as the note: what is markup is blank. */
export function textMask(md) {
    const lines = md.split('\n');
    let out = '';
    let from = 0; // of the lines not masked yet
    const flush = (to) => {
        if (to > from) out += `${maskText(lines.slice(from, to).join('\n'))}\n`;
    };
    for (let i = 0; i < lines.length; ++i) {
        const open = FENCE.exec(lines[i]);
        if (!open) continue;
        let end = i + 1;
        const closes = (line) => {
            const close = /^[ \t>]*(`{3,}|~{3,})[ \t]*$/.exec(line);
            return close && close[1][0] === open[2][0] && close[1].length >= open[2].length;
        };
        while (end < lines.length && !closes(lines[end])) ++end;
        flush(i);
        const drawn = /^[ \t]*mermaid\b/i.test(open[3]);
        for (let n = i; n <= Math.min(end, lines.length - 1); ++n) out += `${n === i || n === end || drawn ? ' '.repeat(lines[n].length) : lines[n]}\n`;
        i = end;
        from = end + 1;
    }
    flush(lines.length);
    return out.slice(0, -1);
}

// (Chinese and Japanese are written without spaces: each character counts, as in other word processors.)
const CJK = String.raw`[\p{Script=Han}\p{Script=Hiragana}\p{Script=Katakana}]`;
const LETTERS = String.raw`(?:(?!${CJK})[\p{L}\p{N}\p{M}])+`;
const WORD = new RegExp(`${CJK}|${LETTERS}(?:['’.,_\\-]${LETTERS})*`, 'gu');

/** The words in a text mask, or in a part of one. */
export function countWords(mask) {
    return mask.replaceAll(NOTHING, '').match(WORD)?.length ?? 0;
}

const isLetter = (ch) => /[\p{L}\p{N}\p{M}'’]/u.test(ch);

/**
 * The changes that put the text from `from` to `to`, or the word at the caret, in
 * another case ("upper", "lower" or "capital": each word's first letter): [{from, to, insert}].
 */
export function caseChanges(md, from, to, how, mask = textMask(md)) {
    if (from === to) {
        const inWord = (i) => i >= 0 && i < mask.length && (isLetter(mask[i]) || mask[i] === NOTHING);
        while (inWord(from - 1)) --from;
        while (inWord(to)) ++to;
    }
    const changes = [];
    let start = !/[\p{L}\p{N}\p{M}'’]$/u.test(mask.slice(0, from).replaceAll(NOTHING, '')); // of a word
    for (let i = from; i < to;) {
        const ch = String.fromCodePoint(mask.codePointAt(i));
        const now = how === 'upper' ? ch.toUpperCase() : how === 'lower' ? ch.toLowerCase() : start ? ch.toUpperCase() : ch;
        if (now !== ch) changes.push({ from: i, to: i + ch.length, insert: now });
        if (ch !== NOTHING) start = !isLetter(ch);
        i += ch.length;
    }
    // (Letters side by side are one change.)
    const joined = [];
    for (const c of changes) {
        const last = joined.at(-1);
        if (last?.to === c.from) {
            last.to = c.to;
            last.insert += c.insert;
        } else joined.push(c);
    }
    return joined;
}
