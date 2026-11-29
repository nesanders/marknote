// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Dragging open to-do items in the rendered note by their grip (mouse, pen or
// touch): within a to-do block to reorder, or onto another block to move the
// item there. The caller turns the result into a to-do op (../todo.js).

/** The open list's rows of a rendered to-do block. */
const rowsOf = (block) => [...(block.querySelector(':scope > ul.todo-list')?.children ?? [])];

/** The gap (0 = above the first row) a pointer at client `y` would drop into. */
function slotAt(block, y) {
    let n = 0;
    rowsOf(block).forEach((li, i) => {
        const r = li.querySelector('.todo-row')?.getBoundingClientRect() ?? li.getBoundingClientRect();
        if (y > r.top + r.height / 2) n = i + 1;
    });
    return n;
}

function scrollParent(el) {
    for (let p = el.parentElement; p; p = p.parentElement) {
        if (/(auto|scroll)/.test(getComputedStyle(p).overflowY) && p.scrollHeight > p.clientHeight) return p;
    }
    return document.scrollingElement;
}

/**
 * Starts a drag from a pointerdown on `.todo-grip`. When it ends over a to-do
 * block, calls onDrop({ line, from, block, to, same }): `line` is the item's
 * line, `from` its index, `block` the target's marker line, `to` the gap.
 * Returns false when the event is not on a grip.
 */
export function startTodoDrag(e, article, onDrop) {
    const grip = e.target.closest?.('.todo-grip');
    if (!grip || (e.pointerType === 'mouse' && e.button !== 0)) return false;
    const li = grip.closest('li.todo-item');
    const source = li?.closest('.todo-block');
    if (!source) return false;
    e.preventDefault();
    const from = rowsOf(source).indexOf(li);
    const line = Number(grip.dataset.dragLine);
    const pointer = e.pointerId;
    try {
        grip.setPointerCapture(pointer);
    } catch {
        // (synthetic events in tests)
    }
    li.classList.add('dragging');
    const marker = document.createElement('div');
    marker.className = 'todo-drop-line';
    marker.hidden = true;
    document.body.appendChild(marker);
    const scroller = scrollParent(article);
    let target = null;
    let slot = -1;
    let last = { x: e.clientX, y: e.clientY };
    let edge = 0;

    const place = () => {
        const under = document.elementFromPoint(last.x, last.y)?.closest('.todo-block');
        target = under && article.contains(under) ? under : null;
        slot = target ? slotAt(target, last.y) : -1;
        const same = target === source;
        if (!target || (same && (slot === from || slot === from + 1))) {
            marker.hidden = true;
            return;
        }
        const rows = rowsOf(target);
        const list = target.querySelector(':scope > ul.todo-list') ?? target;
        const lr = list.getBoundingClientRect();
        const ref = rows.length ? (slot < rows.length ? rows[slot].getBoundingClientRect().top : rows[rows.length - 1].getBoundingClientRect().bottom) : lr.top;
        Object.assign(marker.style, { left: `${lr.left}px`, width: `${lr.width}px`, top: `${ref - 1}px` });
        marker.hidden = false;
    };
    // Near the top or bottom of the scrolling note: scroll, so far blocks can be reached.
    const timer = setInterval(() => {
        if (!edge || !scroller) return;
        scroller.scrollTop += edge;
        place();
    }, 30);

    const move = (ev) => {
        if (ev.pointerId !== pointer) return;
        ev.preventDefault();
        last = { x: ev.clientX, y: ev.clientY };
        const box = scroller === document.scrollingElement ? { top: 0, bottom: window.innerHeight } : scroller.getBoundingClientRect();
        edge = last.y < box.top + 40 ? -12 : last.y > box.bottom - 40 ? 12 : 0;
        place();
    };
    const end = (ev) => {
        if (ev.pointerId !== pointer) return;
        clearInterval(timer);
        window.removeEventListener('pointermove', move);
        window.removeEventListener('pointerup', end);
        window.removeEventListener('pointercancel', end);
        li.classList.remove('dragging');
        marker.remove();
        if (ev.type === 'pointercancel' || !target) return;
        const same = target === source;
        if (same && (slot === from || slot === from + 1)) return;
        onDrop({ line, from, block: Number(target.dataset.todoLine), to: same && slot > from ? slot - 1 : slot, same });
    };
    window.addEventListener('pointermove', move, { passive: false });
    window.addEventListener('pointerup', end);
    window.addEventListener('pointercancel', end);
    return true;
}
