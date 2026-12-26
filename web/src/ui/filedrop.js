// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Files dropped on the editor (docs/attachments.md): a mark shows where they go
// while they are dragged, between two blocks or in place of a new one with
// nothing in it. The desktop does the same (CommandManager::filePlace).

import { isolateHistory } from '@codemirror/commands';
import { syntaxTree } from '@codemirror/language';
import { ViewPlugin } from '@codemirror/view';
import { isEmptyAttachment } from '../attachments.js';

/** The top-level blocks: [{from, to}] in whole lines. A to-do list or database is one with the comment line above it. */
function topBlocks(state) {
    const { doc } = state;
    const out = [];
    for (let node = syntaxTree(state).topNode.firstChild; node; node = node.nextSibling) {
        const first = doc.lineAt(node.from);
        let last = doc.lineAt(node.to);
        if (last.from === node.to && last.number > first.number) last = doc.line(last.number - 1);
        while (last.number > first.number && !last.text.trim()) last = doc.line(last.number - 1);
        if (!first.text.trim() && last.number === first.number) continue;
        const before = out.at(-1);
        if (before && first.from <= before.to + 1) before.to = Math.max(before.to, last.to);
        else out.push({ from: first.from, to: last.to });
    }
    return out;
}

/**
 * Where files dropped at `pos` go: {place: 'into' | 'above' | 'below', pos}.
 * 'into': the empty line (or empty attachment block) at pos becomes them;
 * else above or below the block that begins or ends at pos. `upper`: pos is in
 * the upper half of its block, as a function of the block.
 */
export function spotAt(state, pos, upper = () => false) {
    const line = state.doc.lineAt(pos);
    if (!line.text.trim() || isEmptyAttachment(line.text)) return { place: 'into', pos: line.from };
    const blocks = topBlocks(state);
    const k = blocks.findIndex((b) => pos >= b.from && pos <= b.to);
    if (k < 0) return { place: 'below', pos: line.to };
    // (Not above the first: that is the title.)
    return k > 0 && upper(blocks[k]) ? { place: 'above', pos: blocks[k].from } : { place: 'below', pos: blocks[k].to };
}

/** The change that puts `text` there as a block of its own, and the end of the new text. */
export function spotChange(state, spot, text) {
    const { doc } = state;
    const line = doc.lineAt(Math.min(spot.pos, doc.length));
    const blank = (n) => n < 1 || n > doc.lines || !doc.line(n).text.trim();
    const { number: n } = line;
    let place = spot.place;
    if (place === 'into' && line.text.trim() && !isEmptyAttachment(line.text)) place = 'below'; // (typed in meanwhile)
    const [from, to, pre, post] = place === 'into' ? [line.from, line.to, blank(n - 1) ? '' : '\n', blank(n + 1) ? '' : '\n']
        : place === 'above' ? [line.from, line.from, blank(n - 1) ? '' : '\n', '\n\n']
            : [line.to, line.to, '\n\n', blank(n + 1) ? '' : '\n'];
    return { changes: { from, to, insert: pre + text + post }, end: from + pre.length + text.length };
}

const drops = ViewPlugin.fromClass(class {
    constructor(view) {
        this.view = view;
        this.waiting = new Set(); // spots of files on their way: they move along with what is typed meanwhile
        this.mark = document.createElement('div');
        this.mark.className = 'cm-file-drop';
        view.scrollDOM.append(this.mark);
        this.over = (e) => {
            if (!e.dataTransfer?.types?.includes('Files') || view.state.readOnly) return;
            e.preventDefault();
            e.dataTransfer.dropEffect = 'copy';
            this.show(this.spot(e));
        };
        this.leave = (e) => {
            if (!view.scrollDOM.contains(e.relatedTarget)) this.show(null);
        };
        view.scrollDOM.addEventListener('dragover', this.over);
        view.scrollDOM.addEventListener('dragleave', this.leave);
    }

    update(u) {
        if (!u.docChanged) return;
        for (const spot of this.waiting) spot.pos = u.changes.mapPos(spot.pos, spot.place === 'below' ? -1 : 1);
    }

    spot(e) {
        const { view } = this;
        const pos = view.posAtCoords({ x: e.clientX, y: e.clientY }, false);
        return spotAt(view.state, pos, (b) => {
            const [top, bottom] = this.edges(b);
            return e.clientY < (top + bottom) / 2;
        });
    }

    /** Top and bottom of a block, on the screen. */
    edges(b) {
        const { view } = this;
        return [view.lineBlockAt(b.from).top + view.documentTop, view.lineBlockAt(b.to).bottom + view.documentTop];
    }

    show(spot) {
        const { view, mark } = this;
        mark.classList.toggle('visible', Boolean(spot));
        if (!spot) return;
        const scroller = view.scrollDOM.getBoundingClientRect();
        const content = view.contentDOM.getBoundingClientRect();
        const line = view.state.doc.lineAt(spot.pos);
        const [top, bottom] = this.edges(line);
        const at = spot.place === 'below' ? bottom : top;
        mark.classList.toggle('into', spot.place === 'into');
        const room = getComputedStyle(view.contentDOM);
        const [left, right] = [parseFloat(room.paddingLeft) - 6, parseFloat(room.paddingRight) - 6];
        mark.style.left = `${content.left + left - scroller.left + view.scrollDOM.scrollLeft}px`;
        mark.style.width = `${content.width - left - right}px`;
        mark.style.top = `${at - scroller.top + view.scrollDOM.scrollTop}px`;
        mark.style.height = spot.place === 'into' ? `${bottom - top}px` : '';
    }

    destroy() {
        this.mark.remove();
        this.view.scrollDOM.removeEventListener('dragover', this.over);
        this.view.scrollDOM.removeEventListener('dragleave', this.leave);
    }
});

export const fileDrops = () => drops;

/** The spot of a drop event. It stays right while its files are uploaded; release it with doneWith(). */
export function takeSpot(view, e) {
    const plugin = view.plugin(drops);
    const spot = plugin.spot(e);
    plugin.show(null);
    plugin.waiting.add(spot);
    return spot;
}

/** Puts a file's Markdown there; the next one goes below it. A caret in the new block it takes the place of gets another one below, to go on writing. */
export function fillSpot(view, spot, text) {
    const { state } = view;
    const { changes, end } = spotChange(state, spot, text);
    const line = state.doc.lineAt(Math.min(spot.pos, state.doc.length));
    const { head } = state.selection.main;
    const stays = !line.text.trim() && head >= line.from && head <= line.to;
    if (stays) changes.insert = `${changes.insert.slice(0, end - changes.from)}\n\n${changes.insert.slice(end - changes.from)}`;
    view.dispatch({ changes, ...(stays ? { selection: { anchor: end + 2 } } : {}), annotations: isolateHistory.of('full') });
    Object.assign(spot, { pos: end, place: 'below' });
}

export function doneWith(view, spot) {
    view?.plugin(drops)?.waiting.delete(spot);
}
