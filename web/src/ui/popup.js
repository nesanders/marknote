// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { iconSvg } from './iconpaths.js';

let close = null;

/** A small menu at a button: [[label, icon, run]]. A press elsewhere or Escape closes it. */
export function popupMenu(anchor, items) {
    close?.();
    const menu = document.createElement('div');
    menu.className = 'cm-block-menu popup-menu';
    menu.setAttribute('role', 'menu');
    for (const [label, icon, run] of items) {
        const b = document.createElement('button');
        b.type = 'button';
        b.setAttribute('role', 'menuitem');
        b.innerHTML = `${iconSvg(icon, 18)}<span></span>`;
        b.lastChild.textContent = label;
        b.addEventListener('mousedown', (e) => e.preventDefault());
        b.addEventListener('click', () => {
            close?.();
            run();
        });
        menu.append(b);
    }
    document.body.append(menu);
    const at = anchor.getBoundingClientRect();
    menu.style.left = `${Math.max(8, Math.min(at.left, innerWidth - menu.offsetWidth - 8))}px`;
    menu.style.top = `${at.bottom + 4 + menu.offsetHeight > innerHeight ? Math.max(8, at.top - menu.offsetHeight - 4) : at.bottom + 4}px`;
    const outside = (e) => {
        if (e.type === 'keydown' ? e.key === 'Escape' : !menu.contains(e.target) && !anchor.contains(e.target)) close?.();
    };
    for (const type of ['pointerdown', 'keydown', 'wheel']) document.addEventListener(type, outside, true);
    close = () => {
        close = null;
        menu.remove();
        for (const type of ['pointerdown', 'keydown', 'wheel']) document.removeEventListener(type, outside, true);
    };
    menu.querySelector('button')?.focus({ preventScroll: true });
}
