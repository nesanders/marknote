// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Ctrl+J: the lines of a paragraph become one (text pasted from a PDF has a line
// end for every line of the page). The desktop does the same (src/joinlines.cpp;
// cases in src/autotests/data/joinlines.json).

/**
 * The changes that join the lines of a paragraph, for its line ends from `from` up to
 * `to`: [{from, to, insert}]. `lead` is what a further line may begin with. A formula
 * ("$$") keeps its lines, and is on lines of its own.
 */
export function joinChanges(text, from = 0, to = text.length, lead = /\s*/y) {
    const changes = [];
    let formula = false; // between the "$$" of a formula over several lines
    let at = 0;
    for (let end = text.indexOf('\n'); end >= 0; end = text.indexOf('\n', at)) {
        if ((text.slice(at, end).match(/\$\$/g) ?? []).length % 2) formula = !formula;
        at = end + 1;
        if (formula || end < from || end >= to) continue;
        lead.lastIndex = at;
        const next = at + lead.exec(text)[0].length;
        let last = text.slice(0, end).trimEnd().length;
        if (text.endsWith('$$', last) || text.startsWith('$$', next)) continue;
        // A backslash at the end is a line break (two are one backslash).
        if (/(?:^|[^\\])(?:\\\\)*\\$/.test(text.slice(0, last))) last = text.slice(0, last - 1).trimEnd().length;
        let insert = last > 0 && next < text.length ? ' ' : '';
        if (text[last - 1] === '\u00ad') {
            last -= 1; // a word split at the end of the line
            insert = '';
        } else if (/\p{L}-$/u.test(text.slice(0, last)) && /^\p{Ll}/u.test(text.slice(next))) {
            insert = ''; // "well-" and "known"
        }
        changes.push({ from: last, to: next, insert });
        at = Math.max(at, next);
    }
    return changes;
}
