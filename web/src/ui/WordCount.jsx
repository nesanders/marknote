// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { useEffect, useRef, useState } from 'preact/hooks';
import { countWords, textMask } from '../words.js';

const words = (n) => `${n.toLocaleString()} ${n === 1 ? 'word' : 'words'}`;

/** "312 words" of a note, or "12 of 312 words" with some of it selected; a moment after the last key. */
export function WordCount({ body, viewRef, articleRef }) {
    const [count, setCount] = useState(null); // {all, some}
    const mask = useRef({ text: null, mask: '', all: 0 });
    const timer = useRef(null);
    const latest = useRef(body);
    latest.current = body;
    const look = () => {
        timer.current = null;
        const view = viewRef.current;
        const text = view ? view.state.doc.toString() : latest.current;
        if (mask.current.text !== text) {
            const made = textMask(text);
            mask.current = { text, mask: made, all: countWords(made) };
        }
        let some = 0;
        if (view) {
            for (const { from, to } of view.state.selection.ranges) if (to > from) some += countWords(mask.current.mask.slice(from, to));
        } else {
            const sel = getSelection();
            if (sel && !sel.isCollapsed && articleRef.current?.contains(sel.anchorNode)) some = countWords(sel.toString());
        }
        setCount((c) => (c?.all === mask.current.all && c.some === some ? c : { all: mask.current.all, some }));
    };
    const soon = (after) => {
        clearTimeout(timer.current);
        timer.current = setTimeout(look, after);
    };
    useEffect(() => soon(count ? 300 : 0), [body]);
    useEffect(() => {
        const on = () => soon(150);
        document.addEventListener('selectionchange', on);
        return () => {
            document.removeEventListener('selectionchange', on);
            clearTimeout(timer.current);
        };
    }, []);
    if (!count) return null;
    return <span class="word-count" title={count.some ? 'Words selected, and in the whole note' : 'Words in this note'}>{count.some ? `${count.some.toLocaleString()} of ${words(count.all)}` : words(count.all)}</span>;
}
