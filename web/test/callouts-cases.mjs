// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Marker lines and notes with what both apps read from them (docs/callouts.md).
// `node test/callouts-cases.mjs > ../src/autotests/data/callouts.json` records
// them again after a deliberate change.

import { findCallouts, foldKeys, parseMarker } from '../src/callouts.js';

const MARKERS = [
    '[!NOTE]', '[!note]', '[!Tip]  ', '[!IMPORTANT]', '[!WARNING]', '[!CAUTION]', '[!toggle]- What if it rains?', '[!toggle]+', '[!toggle]',
    '[!toggle]- ## A **heading**', '[!note]- Folded', '[!note]+  Two spaces ', '[!NOTE] A title [with a link](x.md)', '[!hint]', '[!danger]- Ouch', '[!faq] Why?',
    '[!anything-else]', '[!note|wide] Title', '[!TOGGLE]- Loud', '[!warning]\tTab',
    '[!note]text', '[!note]-text', '[! note]', '[!]', '[!1note]', '[note]', 'text [!note]', '[!note', '\\[!note]', '[!note](x.md)', '[!note]: x', '',
];

const BODIES = [
    '# T\n\n> [!NOTE]\n> Text\n> more\n\nAfter',
    '> [!toggle]- One\n> a\n\n> [!toggle]- One\n> b\n\n> [!toggle]+ **One**!\n> c',
    '> plain\n> [!NOTE]\n> no marker here',
    'text\n> [!TIP]\n> right under a paragraph',
    '> [!NOTE]\n> outer\n>\n> > [!toggle]- Inner\n> > inside\n>\n> after',
    '> > [!WARNING]\n> > two deep',
    '```\n> [!NOTE]\n> code\n```\n\n> [!NOTE]\n> ```\n> > [!TIP]\n> ```\n> x',
    '> ```\n> code\n\n> [!NOTE]\n> the code ended with its quote',
    '- item\n  > [!TIP]\n  > in a list\n- next',
    '> [!NOTE]',
    '>[!NOTE]\n>tight',
    'no callouts, but [!x]',
];

console.log(JSON.stringify({
    markers: MARKERS.map((text) => [text, parseMarker(text)]),
    notes: BODIES.map((body) => {
        const found = findCallouts(body);
        const keys = foldKeys(found);
        return { body, callouts: found.map((c, i) => ({ line: c.line, end: c.end, depth: c.depth, at: c.at, kind: c.kind, key: keys[i] })) };
    }),
}, null, 1));
