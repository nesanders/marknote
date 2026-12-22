// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The colours of code: the same in a note being edited (Editor.jsx) and shown.
// The classes are in app.css (".hl-…").

import { LanguageDescription } from '@codemirror/language';
import { languages } from '@codemirror/language-data';
import { highlightTree, tagHighlighter, tags as t } from '@lezer/highlight';

export const codeTags = [
    { tag: [t.keyword, t.atom, t.bool], class: 'hl-keyword' },
    { tag: [t.string, t.special(t.string)], class: 'hl-string' },
    { tag: t.number, class: 'hl-number' },
    { tag: t.comment, class: 'hl-comment' },
];
const highlighter = tagHighlighter(codeTags);

async function color(code, name) {
    const language = LanguageDescription.matchLanguageName(languages, name, false);
    if (!language) return;
    const { parser } = (await language.load()).language;
    const text = code.textContent;
    if (!code.isConnected || code.childElementCount) return; // shown again meanwhile, or done
    const parts = document.createDocumentFragment();
    let at = 0;
    highlightTree(parser.parse(text), highlighter, (from, to, cls) => {
        if (from > at) parts.append(text.slice(at, from));
        const span = document.createElement('span');
        span.className = cls;
        span.textContent = text.slice(from, to);
        parts.append(span);
        at = to;
    });
    parts.append(text.slice(at));
    code.replaceChildren(parts);
}

/** Colours the code blocks of a rendered note that say their language. */
export function colorCode(root) {
    for (const label of root.querySelectorAll('pre.code > .code-lang')) {
        const code = label.parentElement.querySelector('code');
        if (code) color(code, label.textContent.trim()).catch(() => {}); // (offline: it stays plain)
    }
}
