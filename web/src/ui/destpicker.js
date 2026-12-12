// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The destination dropdown of actions (docs/todo.md): a popover listing every
// to-do block of the notebook, "Inbox" first, with search when the list is
// long. The list is asked for (load) only when the popover opens. Plain DOM,
// styled like the /page picker, so the dialog and the cards in both editors
// can use it.

let current = null;
const SEARCH_FROM = 8; // search-as-you-type when there are more entries than this

export function closeDestinationPicker() {
    current?.();
    current = null;
}

export const destinationPickerOpen = () => current !== null;

/** "Trip › Packing (2 open)" → ["Trip › Packing", "2 open"]. */
function splitLabel(entry) {
    const m = /^(.*) \((\d+ open)\)$/.exec(entry.label);
    return m ? [m[1], m[2]] : [entry.label, entry.open ? `${entry.open} open` : ''];
}

/**
 * Opens the dropdown under `anchor`. load() gives {entries, skipped};
 * isCurrent(entry) marks where the action is now; onPick(entry) is called
 * with the chosen entry (not for the current one).
 */
export function openDestinationPicker(anchor, { load, isCurrent = () => false, onPick }) {
    closeDestinationPicker();
    const { entries, skipped } = load();
    const pop = document.createElement('div');
    pop.className = 'dest-picker';
    pop.setAttribute('role', 'dialog');
    pop.setAttribute('aria-label', 'Destination');
    pop.tabIndex = -1;
    let search = null;
    if (entries.length > SEARCH_FROM) {
        search = document.createElement('input');
        search.type = 'search';
        search.placeholder = 'Find a list';
        search.setAttribute('aria-label', 'Find a list');
        pop.appendChild(search);
    }
    const list = document.createElement('div');
    list.className = 'note-pick dest-list';
    list.setAttribute('role', 'listbox');
    pop.appendChild(list);
    if (skipped) {
        const note = document.createElement('p');
        note.className = 'hint dest-skipped';
        note.textContent = `${skipped} note${skipped === 1 ? ' is' : 's are'} not loaded or locked and ${skipped === 1 ? 'is' : 'are'} not listed.`;
        pop.appendChild(note);
    }

    let shown = [];
    let active = 0;
    const choose = (entry) => {
        closeDestinationPicker();
        if (!isCurrent(entry)) onPick(entry);
    };
    const paint = () => {
        [...list.children].forEach((el, i) => el.classList.toggle('active', i === active));
        list.children[active]?.scrollIntoView?.({ block: 'nearest' });
    };
    const fill = () => {
        const q = search?.value.trim().toLowerCase() ?? '';
        shown = entries.filter((e) => !q || e.label.toLowerCase().includes(q));
        active = 0;
        list.replaceChildren();
        for (const entry of shown) {
            const [main, hint] = splitLabel(entry);
            const b = document.createElement('button');
            b.type = 'button';
            b.className = 'sheet-item' + (isCurrent(entry) ? ' on' : '');
            b.setAttribute('role', 'option');
            if (isCurrent(entry)) b.setAttribute('aria-selected', 'true');
            const label = document.createElement('span');
            label.className = 'sheet-label';
            label.textContent = main;
            if (hint) {
                const small = document.createElement('small');
                small.className = 'sheet-hint';
                small.textContent = hint;
                label.appendChild(small);
            }
            b.appendChild(label);
            b.addEventListener('click', () => choose(entry));
            list.appendChild(b);
        }
        if (!shown.length) {
            const none = document.createElement('p');
            none.className = 'hint';
            none.textContent = 'No list matches.';
            list.appendChild(none);
        }
        paint();
    };
    fill();
    search?.addEventListener('input', fill);
    pop.addEventListener('keydown', (e) => {
        if (e.key === 'Escape') {
            // Not the dialog or editor behind it as well.
            e.stopPropagation();
            closeDestinationPicker();
            anchor.focus?.();
        } else if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
            e.preventDefault();
            active = Math.max(0, Math.min(shown.length - 1, active + (e.key === 'ArrowDown' ? 1 : -1)));
            paint();
        } else if (e.key === 'Enter' && shown[active]) {
            e.preventDefault();
            e.stopPropagation();
            choose(shown[active]);
        }
    });
    pop.addEventListener('mousedown', (e) => e.target !== search && e.preventDefault());

    document.body.appendChild(pop);
    const r = anchor.getBoundingClientRect();
    const w = pop.offsetWidth;
    const h = pop.offsetHeight;
    const left = Math.max(8, Math.min(r.left, window.innerWidth - w - 8));
    const below = r.bottom + 4 + h < window.innerHeight - 8;
    pop.style.left = `${left}px`;
    pop.style.top = `${below ? r.bottom + 4 : Math.max(8, r.top - h - 4)}px`;
    (search ?? pop).focus({ preventScroll: true });

    const outside = (e) => !pop.contains(e.target) && !anchor.contains(e.target) && closeDestinationPicker();
    const scrolled = (e) => !pop.contains(e.target) && closeDestinationPicker();
    let closed = false;
    const later = setTimeout(() => !closed && document.addEventListener('pointerdown', outside, true));
    document.addEventListener('scroll', scrolled, true);
    window.addEventListener('resize', closeDestinationPicker);
    current = () => {
        closed = true;
        clearTimeout(later);
        pop.remove();
        document.removeEventListener('pointerdown', outside, true);
        document.removeEventListener('scroll', scrolled, true);
        window.removeEventListener('resize', closeDestinationPicker);
    };
}
