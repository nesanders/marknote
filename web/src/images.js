// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// An image's width and caption (docs/images.md): ![description|300](image.png "caption").
// The desktop does the same (src/images.cpp; cases in src/autotests/data/images.json).

const IMAGE = /^!\[((?:[^\]\\\n]|\\.)*)\]\([ \t]*(<[^>\n]*>|[^\s()]*(?:\([^\s()]*\)[^\s()]*)*)(?:[ \t]+("(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)*'))?[ \t]*\)$/;
/** At most this wide; less than this is no image to look at. */
export const MIN_WIDTH = 32;
export const MAX_WIDTH = 4000;

/** "description|300" (or "|300x200"): {alt, width (0: its own)}. */
export function splitAlt(alt) {
    const m = /^([\s\S]*?)[ \t]*\\?\|[ \t]*(\d{1,4})(?:x\d{1,4})?[ \t]*$/.exec(alt);
    const width = m ? Number(m[2]) : 0;
    return width >= 1 ? { alt: m[1], width: Math.min(MAX_WIDTH, width) } : { alt, width: 0 };
}

/** The image a text is: {alt, width, dest (as written), caption}; null when it is anything else. */
export function parseImage(markdown) {
    const m = IMAGE.exec(markdown.trim());
    if (!m) return null;
    return { ...splitAlt(m[1]), dest: m[2], caption: (m[3] ?? '').slice(1, -1).replace(/\\([!-/:-@[-`{-~])/g, '$1') };
}

/** The Markdown of an image (as parseImage gives it). */
export function imageMarkdown({ alt, width, dest, caption }) {
    const text = caption.replace(/\s+/g, ' ').trim().replace(/["\\]/g, '\\$&');
    return `![${alt}${width ? `|${Math.round(width)}` : ''}](${dest}${text ? ` "${text}"` : ''})`;
}
