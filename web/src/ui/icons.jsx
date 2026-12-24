// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { paths } from './iconpaths.js';

export function Icon({ name, size = 20, label }) {
    return (
        <svg class="icon" width={size} height={size} viewBox="0 0 24 24" fill="none" stroke="currentColor"
            stroke-width={name === 'menu' ? 3 : 1.6} stroke-linecap="round" stroke-linejoin="round"
            aria-hidden={label ? undefined : 'true'} role={label ? 'img' : undefined} aria-label={label}>
            <path d={paths[name] ?? paths.note} />
        </svg>
    );
}

/** A note or folder icon: emoji if set, else a line icon. */
export function ItemIcon({ item, size = 18 }) {
    const icon = item.icon ?? '';
    if (icon && !/^[a-z0-9-]+$/i.test(icon)) {
        return <span class="emoji" style={{ fontSize: `${size * 0.95}px`, width: `${size}px` }} aria-hidden="true">{icon}</span>;
    }
    if (item.isFolder) return <Icon name="folder" size={size} />;
    // A note without an icon: a plain grey box, as on the desktop.
    const box = Math.round(size * 0.72);
    return <span class="note-box" style={{ width: `${size}px`, height: `${size}px`, '--box': `${box}px` }} aria-hidden="true" />;
}
