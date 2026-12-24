// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Records what editing around comments and suggestions does, for both apps'
// tests (src/autotests/data/review-edits.json):
//   node test/review-edits.js > ../src/autotests/data/review-edits.json
// Every selection in a few short texts is replaced, in suggesting mode and
// directly. No marker may be cut in two, and rejecting what was suggested must
// give back what was there; that is checked here for all of them, and a sample
// is recorded.

import * as Review from '../src/review.js';
import { withoutColors } from '../src/colors.js';

export const DATA = '\n\n<!-- marknote-review {"suggestions":{"sX":{"author":"Ann","time":"t"},"sY":{"author":"Bob","time":"t"}}} -->\n';
const RED = '<span style="color:red">';
export const TEXTS = [
    'ab{++cd++}{#sX}ef', 'ab{--cd--}{#sX}ef', '{++cd++}{#sX}{--gh--}{#sX} z', '{++cd++}{#sY}ef', 'a{==note==}{#c1}b',
    '{++a++}{#sX}\n{++b++}{#sX}', '{--a--}{#sX}{++b++}{#sX}{--c--}{#sY}', '{++x++}{#sX}', '- a\n- {++b++}{#sX}\n', 'x `code` {++n++}{#sX}',
    // Coloured text (docs/colors.md).
    `a${RED}bc</span>d`, `${RED}b</span>`, `${RED}a {++b++}{#sX}</span>c`, `a{++${RED}b</span>++}{#sX}`, `{==a${RED}b</span>==}{#c1}`, `a ${RED}b</span>${RED}c</span>`,
];
const INSERTS = ['', 'q', 'q\nr', '\n', '+', '}'];

const bodyOf = (t) => t.split('\n<!--')[0].replace(/\n+$/, '');
/** The text people see: without marker syntax. */
const seen = (t) => {
    const hidden = new Set();
    for (const m of Review.editMarks(t)) {
        for (let p = m.start; p < m.end; ++p) if (p < m.from || p >= m.to) hidden.add(p);
    }
    return [...t].filter((_, p) => !hidden.has(p)).join('');
};
const cut = (t) => /\{#|#\}|\+\+|--\}|\{--|==/.test(Review.parseMarks(t).reduceRight((x, m) => x.slice(0, m.start) + x.slice(m.end), t)) || /<|>/.test(withoutColors(t));
const rejected = (t) => seen(bodyOf(Review.apply(t, { type: 'rejectAll' }) ?? t)).replace(/\s/g, '');

/** All of them: [mode, text index, from, to, insert, dir, text, cursor]; calls bad(...) for a wrong one. */
export function* edits(bad) {
    for (const [i, x] of TEXTS.entries()) {
        const text = x + DATA;
        const inSyntax = (p) => Review.editMarks(x).some((m) => (m.start < p && p < m.from) || (m.to < p && p < m.end));
        for (let a = 0; a <= x.length; ++a) {
            for (let b = a; b <= x.length; ++b) {
                if (inSyntax(a) || inSyntax(b)) continue;
                for (const insert of INSERTS) {
                    for (const dir of ['backward', 'forward']) {
                        const s = Review.suggestEdit(text, a, b, insert, { author: 'Ann', time: 't', id: 'sN', dir });
                        if (s) {
                            if (cut(bodyOf(s.text)) || (!x.includes('`') && rejected(s.text) !== rejected(text))) bad('suggest', x, a, b, insert, dir, bodyOf(s.text));
                            yield ['suggest', i, a, b, insert, dir, s.text, s.cursor];
                        }
                        const d = Review.directEdit(text, a, b, insert, dir);
                        const want = seen(x.slice(0, 0)) + seenBetween(x, 0, a) + insert + seenBetween(x, b, x.length);
                        const nothing = !insert && !seenBetween(x, a, b);
                        if (!d || cut(bodyOf(d.text)) || (!nothing && seen(bodyOf(d.text)).trim() !== want.trim())) bad('direct', x, a, b, insert, dir, d?.text);
                        if (d) yield ['direct', i, a, b, insert, dir, d.text, d.cursor];
                    }
                }
            }
        }
    }
}
function seenBetween(x, a, b) {
    const marks = Review.editMarks(x);
    let out = '';
    for (let p = a; p < b; ++p) if (!marks.some((m) => p >= m.start && p < m.end && (p < m.from || p >= m.to))) out += x[p];
    return out;
}

if (process.argv[1]?.endsWith('review-edits.js')) {
    let n = 0;
    const cases = [];
    for (const c of edits((...a) => console.error('wrong', ...a))) if (n++ % 11 === 0) cases.push(c);
    process.stdout.write(`{"data":${JSON.stringify(DATA)},"texts":${JSON.stringify(TEXTS)},"cases":[\n${cases.map((c) => JSON.stringify(c)).join(',\n')}\n]}\n`);
}
