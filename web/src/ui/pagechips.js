// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Page chips (docs/pages.md): links to notes, drawn with the note's icon.
// The open note sets the context (how to find and open a linked note), so
// chips work wherever its text is drawn: the rendered note, database cells,
// rendered blocks in the editor.

let context = { find: () => null, open: () => {} };

/** Sets how to find a linked note ({icon} or null) and open it, for the note on screen. */
export function setPageContext(ctx) {
    context = ctx;
}

/** Whether an href (a link's target as written) is a link to a note. */
export function isPageHref(href) {
    if (!href || /^[a-z][a-z0-9+.-]*:/i.test(href) || href.startsWith('#')) return false;
    let path = href.split('#')[0];
    try {
        path = decodeURIComponent(path);
    } catch {
        // as written
    }
    return /\.md$/i.test(path);
}

/** Turns the note links under root into chips; `clicks` also opens them on click (outside the rendered note). */
export function decorateChips(root, { clicks = false } = {}) {
    for (const a of root.querySelectorAll('a[data-note-link]:not([data-chip]), a[href]:not([data-chip])')) {
        const href = a.getAttribute('data-note-link') ?? a.getAttribute('href') ?? '';
        if (!isPageHref(href) || a.querySelector('img')) continue;
        a.dataset.chip = '1';
        const target = context.find(href);
        a.classList.add('page-chip');
        const icon = document.createElement('span');
        icon.className = 'page-chip-icon';
        icon.setAttribute('aria-hidden', 'true');
        const emoji = target?.icon && !/^[a-z0-9-]+$/i.test(target.icon) ? target.icon : '';
        if (emoji) icon.textContent = emoji;
        else icon.classList.add('note-box');
        a.prepend(icon);
        if (!target) {
            a.classList.add('missing');
            a.title = 'Note not found';
        }
        if (clicks) {
            a.addEventListener('click', (e) => {
                e.preventDefault();
                e.stopPropagation();
                if (target) context.open(href);
            });
        }
    }
}
