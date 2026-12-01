// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

/** A relative link from one note to another, encoded like the desktop's (only what breaks a Markdown link). */
export function noteLinkHref(fromPath, toPath) {
    const from = fromPath.split('/').slice(0, -1);
    const to = toPath.split('/');
    let i = 0;
    while (i < from.length && i < to.length - 1 && from[i] === to[i]) ++i;
    const rel = [...from.slice(i).map(() => '..'), ...to.slice(i)].join('/');
    return rel.replace(/[%() <>]/g, (c) => '%' + c.charCodeAt(0).toString(16).toUpperCase().padStart(2, '0'));
}
