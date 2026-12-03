// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Emoji shortcodes (docs/pages.md): the shared list and the matching the
// ":" pop-up uses. The list is loaded on first use.

let list = null;
let loading = null;
let byCode = null;

/** Loads shared/emoji.json once: [[emoji, shortcodes, name, keywords]]. */
export function loadEmoji() {
    if (list) return Promise.resolve(list);
    loading ??= import('../../shared/emoji.json').then((m) => {
        setEmoji(m.default ?? m);
        return list;
    });
    return loading;
}

/** For tests and the desktop-shared fixtures: sets the list directly. */
export function setEmoji(data) {
    list = data.map(([emoji, codes, name, keywords]) => ({ emoji, codes: codes.split(' '), name: name.toLowerCase(), keywords: keywords ? keywords.split(' ') : [] }));
    byCode = new Map();
    for (const e of list) for (const c of e.codes) if (!byCode.has(c)) byCode.set(c, e);
}

/** The emoji for an exact shortcode (without colons), once loaded; else null. */
export function emojiFor(code) {
    return byCode?.get(code.toLowerCase())?.emoji ?? null;
}

/**
 * Up to `max` matches for what was typed after ":": shortcodes that start with
 * it (exact first, then shorter ones), then contain it, then names, then keywords; list order within each.
 * [{emoji, code, name}] (code: the shortcode shown).
 */
export function matchEmoji(query, max = 8) {
    if (!list) return [];
    const q = query.toLowerCase();
    if (q.length < 2) return [];
    const tiers = [[], [], [], []];
    for (const e of list) {
        const pre = e.codes.find((c) => c.startsWith(q));
        if (pre) tiers[0].push({ e, code: pre });
        else if (e.codes.some((c) => c.includes(q))) tiers[1].push({ e, code: e.codes.find((c) => c.includes(q)) });
        else if (e.name.split(' ').some((w) => w.startsWith(q)) || e.name.includes(q)) tiers[2].push({ e, code: e.codes[0] });
        else if (e.keywords.some((k) => k.startsWith(q))) tiers[3].push({ e, code: e.codes[0] });
    }
    // Starting with it: an exact shortcode first, then shorter ones (":fire" → 🔥).
    tiers[0].sort((a, b) => (b.code === q) - (a.code === q) || a.code.length - b.code.length);
    return tiers.flat().slice(0, max).map(({ e, code }) => ({ emoji: e.emoji, code, name: e.name }));
}
