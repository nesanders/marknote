// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { Component } from 'preact';
import { useEffect, useRef, useState } from 'preact/hooks';
import { Icon, ItemIcon } from './icons.jsx';
import { formatCreated } from './NoteView.jsx';
import { sortManual } from '../library.js';

const titles = new Intl.Collator(undefined, { numeric: true, sensitivity: 'base' }); // (one for all: much faster than localeCompare)

function sortItems(items, sort, order) {
    if (sort === 'manual') return sortManual(items, order);
    return [...items].sort((a, b) => {
        if (a.isFolder !== b.isFolder) return a.isFolder ? -1 : 1;
        if (!a.isFolder && sort === 'created') return (b.created ?? 0) - (a.created ?? 0);
        if (!a.isFolder && sort === 'modified') return (b.modified ?? 0) - (a.modified ?? 0);
        return titles.compare(a.title, b.title);
    });
}

const LONG_PRESS = 500;
const MOUSE_SLOP = 6;
const TOUCH_SLOP = 10;

/**
 * Drag and drop, like the desktop tree: onto a folder moves into it, onto a
 * note moves under it (a sub-page), onto empty space moves to the top level.
 * Mouse: press and move. Touch: hold, then move (hold and release = menu).
 */
function useDrag({ library, onMove, onPlace, onMenu, expand, manual }) {
    const [drag, setDrag] = useState(null); // { item, x, y, target: {parentId, rowId, label} | null }
    const press = useRef(null);
    const suppressClick = useRef(false);
    const treeRef = useRef(null);
    const hoverTimer = useRef(null);

    const targetAt = (x, y, item) => {
        const el = document.elementFromPoint(x, y);
        if (!el || !treeRef.current?.contains(el)) return null;
        const row = el.closest('.row');
        let parentId;
        let rowId = null;
        if (!row) {
            parentId = null;
        } else {
            const over = library.items.get(row.dataset.id);
            if (!over) return null;
            // Manual order: the upper or lower part of a row places before or after it.
            // A note can't go under itself or its own sub-pages.
            const ownSub = library.subpagesFolder(item.id);
            const underSelf = over.id === item.id || (ownSub && library.isInside(ownSub.id, over.id)) || (item.isFolder && library.isInside(item.id, over.id));
            if (manual && !underSelf) {
                const r = row.getBoundingClientRect();
                const rel = (y - r.top) / r.height;
                // The middle of a row: into the folder, or under the note (a sub-page).
                const zone = rel < 0.25 ? 'before' : rel > 0.75 ? 'after' : null;
                if (zone) {
                    const where = over.parentId ? library.items.get(over.parentId).title : library.notebook.name;
                    return { parentId: over.parentId, rowId: over.id, place: zone, overId: over.id,
                        label: `${zone === 'before' ? 'above' : 'below'} “${over.title}”${over.parentId !== item.parentId ? ` in ${where}` : ''}` };
                }
            }
            if (!over.isFolder) {
                // Onto a note: under it, as a sub-page (docs/pages.md).
                if (underSelf) return null;
                const sub = library.subpagesFolder(over.id);
                if (sub && sub.id === item.parentId) return { parentId: sub.id, rowId: over.id, same: true };
                return { parentId: sub?.id ?? null, rowId: over.id, intoNote: over.id, label: over.title };
            }
            parentId = over.id;
            rowId = over.id;
        }
        if (parentId === item.parentId) return { parentId, rowId, same: true };
        if (item.isFolder && parentId && library.isInside(item.id, parentId)) return null;
        const label = parentId ? library.items.get(parentId).title : library.notebook.name;
        return { parentId, rowId, label };
    };

    const autoScroll = (y) => {
        const tree = treeRef.current;
        if (!tree) return;
        const r = tree.getBoundingClientRect();
        if (y < r.top + 40) tree.scrollTop -= 12;
        else if (y > r.bottom - 40) tree.scrollTop += 12;
    };

    const start = (p, x, y) => {
        p.dragging = true;
        setDrag({ item: p.item, x, y, target: null });
        navigator.vibrate?.(15);
    };

    const move = (x, y) => {
        setDrag((d) => {
            if (!d) return d;
            const target = targetAt(x, y, d.item);
            if (target?.rowId !== d.target?.rowId) {
                clearTimeout(hoverTimer.current);
                const folder = target?.rowId && library.items.get(target.rowId);
                if (folder?.isFolder || target?.intoNote) hoverTimer.current = setTimeout(() => expand(folder.id), 700);
            }
            return { ...d, x, y, target };
        });
        autoScroll(y);
    };

    const finish = (commit) => {
        clearTimeout(hoverTimer.current);
        setDrag((d) => {
            if (d && commit && d.target?.place) onPlace(d.item, d.target.overId, d.target.place === 'after');
            else if (d && commit && d.target?.intoNote) onMove(d.item, null, d.target.intoNote);
            else if (d && commit && d.target && !d.target.same) onMove(d.item, d.target.parentId);
            return null;
        });
    };

    useEffect(() => {
        const onPointerMove = (e) => {
            const p = press.current;
            if (!p || e.pointerId !== p.id) return;
            const dist = Math.hypot(e.clientX - p.x, e.clientY - p.y);
            if (!p.dragging) {
                if (p.touch) {
                    if (!p.armed && dist > TOUCH_SLOP) {
                        clearTimeout(p.timer); // a scroll, not a press
                        press.current = null;
                    } else if (p.armed && dist > TOUCH_SLOP) {
                        start(p, e.clientX, e.clientY);
                    }
                } else if (dist > MOUSE_SLOP) {
                    start(p, e.clientX, e.clientY);
                }
                return;
            }
            move(e.clientX, e.clientY);
        };
        // The click that follows a drag or a long press must not reach what
        // is under the finger now (e.g. the backdrop of the menu just opened).
        const swallowNextClick = () => {
            const swallow = (ev) => {
                ev.stopPropagation();
                ev.preventDefault();
            };
            addEventListener('click', swallow, { capture: true, once: true });
            setTimeout(() => removeEventListener('click', swallow, { capture: true }), 400);
        };
        const onPointerUp = (e) => {
            const p = press.current;
            if (!p || e.pointerId !== p.id) return;
            clearTimeout(p.timer);
            if (p.armed && !p.dragging && e.type === 'pointercancel') return; // long press; wait for the release
            press.current = null;
            if (p.dragging) {
                swallowNextClick();
                finish(e.type === 'pointerup');
            } else if (p.armed) {
                swallowNextClick();
                onMenu(p.item);
            }
        };
        const onTouchEnd = () => {
            const p = press.current;
            if (p?.armed && !p.dragging) {
                press.current = null;
                swallowNextClick();
                onMenu(p.item);
            }
        };
        // While a touch drag is armed, the page must not scroll.
        const onTouchMove = (e) => {
            if (press.current?.armed || press.current?.dragging) e.preventDefault();
        };
        const onKey = (e) => {
            if (e.key === 'Escape' && press.current?.dragging) {
                press.current = null;
                finish(false);
            }
        };
        addEventListener('pointermove', onPointerMove);
        addEventListener('pointerup', onPointerUp);
        addEventListener('pointercancel', onPointerUp);
        addEventListener('touchmove', onTouchMove, { passive: false });
        addEventListener('touchend', onTouchEnd);
        addEventListener('keydown', onKey);
        return () => {
            removeEventListener('pointermove', onPointerMove);
            removeEventListener('pointerup', onPointerUp);
            removeEventListener('pointercancel', onPointerUp);
            removeEventListener('touchmove', onTouchMove);
            removeEventListener('touchend', onTouchEnd);
            removeEventListener('keydown', onKey);
        };
    }, [library, manual]);

    const rowHandlers = (item) => ({
        onPointerDown: (e) => {
            if (e.button !== 0 || e.target.closest('.row-menu')) return;
            const p = { id: e.pointerId, item, x: e.clientX, y: e.clientY, touch: e.pointerType !== 'mouse', armed: false, dragging: false };
            if (p.touch) {
                p.timer = setTimeout(() => {
                    p.armed = true;
                    navigator.vibrate?.(10);
                }, LONG_PRESS);
            }
            press.current = p;
        },
        onContextMenu: (e) => {
            e.preventDefault();
            const p = press.current;
            if (p?.touch) {
                p.armed = true; // the browser saw a long press too
                return;
            }
            onMenu(item);
        },
        onClickCapture: (e) => {
            if (suppressClick.current) {
                e.stopImmediatePropagation();
                e.stopPropagation();
                e.preventDefault();
            }
        },
    });

    return { drag, treeRef, rowHandlers };
}

/** What a row shows of an item, to tell when it has to be drawn again (the items themselves are changed in place). */
function rowKey(item, now, today) {
    const made = item.created?.getTime?.() ?? item.created ?? '';
    // (A date reads "Just now" for a while, then "Today at …" until the day ends.)
    const age = made ? (now - made < 3600000 ? Math.floor(now / 10000) : today) : '';
    return [item.title, item.pending ? 1 : 0, item.isFolder ? 1 : 0, item.icon ?? '', item.tags?.join('\t') ?? '', made, age].join('\n');
}

/**
 * A row of the tree. With thousands of notes, drawing them all took longer than a key should, on every change in the
 * notebook: one that shows the same as before is left alone. (`act` has the functions to call, which are new each time.)
 */
class Row extends Component {
    shouldComponentUpdate(next) {
        for (const k in next) if (next[k] !== this.props[k]) return true;
        return false;
    }

    render({ item, act, depth, expanded, selected, canAdd, showTags, showCreated, filtering, dropTarget, dropPlace, dragging, hasSubpages }) {
        const isOpen = filtering || expanded;
        const expandable = item.isFolder || hasSubpages;
        return (
            <div role="treeitem" aria-expanded={expandable ? isOpen : undefined} aria-selected={selected} data-id={item.id}
                class={'row' + (selected ? ' selected' : '') + (item.isFolder ? ' folder' : '') + (dropTarget ? ' drop-target' : '') + (dropPlace ? ' drop-' + dropPlace : '') + (dragging ? ' dragging' : '')}
                style={{ '--depth': depth }} tabIndex={0}
                onClick={() => (item.isFolder ? act.current.toggle(item) : act.current.onOpen(item))}
                onKeyDown={(e) => {
                    if (e.key === 'Enter') item.isFolder ? act.current.toggle(item) : act.current.onOpen(item);
                    if (hasSubpages && (e.key === 'ArrowRight' || e.key === 'ArrowLeft') && (e.key === 'ArrowRight') !== isOpen) act.current.toggle(item);
                    if (e.key === 'F2' || e.key === 'ContextMenu') act.current.onMenu(item);
                }}
                onPointerDown={(e) => act.current.rowHandlers(item).onPointerDown(e)}
                onContextMenu={(e) => act.current.rowHandlers(item).onContextMenu(e)}
                onClickCapture={(e) => act.current.rowHandlers(item).onClickCapture(e)}>
                {hasSubpages
                    ? <button class="twisty twisty-button" aria-label={isOpen ? `Hide the sub-pages of ${item.title}` : `Show the sub-pages of ${item.title}`} tabIndex={-1}
                        onPointerDown={(e) => e.stopPropagation()}
                        onClick={(e) => {
                            e.stopPropagation();
                            act.current.toggle(item);
                        }}><span class={'chev' + (isOpen ? ' open' : '')}><Icon name="chevron" size={14} /></span></button>
                    : <span class="twisty" aria-hidden="true">{item.isFolder && <span class={'chev' + (isOpen ? ' open' : '')}><Icon name="chevron" size={14} /></span>}</span>}
                <span class="row-icon"><ItemIcon item={item} /></span>
                <span class="row-text">
                    <span class="row-title">{item.title}{item.pending && <span class="pending-dot" title="Waiting to upload" />}</span>
                    {!item.isFolder && (showTags || showCreated) && (
                        <span class="row-sub">
                            {showCreated && item.created && <span class="row-date">{formatCreated(item.created)}</span>}
                            {showTags && item.tags.slice(0, 3).map((t) => <span class="chip tiny">{t}</span>)}
                            {showTags && item.tags.length > 3 && <span class="chip tiny">+{item.tags.length - 3}</span>}
                        </span>
                    )}
                </span>
                {item.isFolder && canAdd && (
                    <button class="icon-button row-menu row-new" aria-label={`New note in ${item.title}`} title="New note (named by today's date)"
                        onPointerDown={(e) => e.stopPropagation()}
                        onClick={(e) => {
                            e.stopPropagation();
                            act.current.onNewNote(item);
                        }}><Icon name="plus" size={18} /></button>
                )}
                <button class="icon-button row-menu" aria-label={`Actions for ${item.title}`} onClick={(e) => {
                    e.stopPropagation();
                    act.current.onMenu(item);
                }}><Icon name="menu" size={18} /></button>
            </div>
        );
    }
}

export function Tree({ library, visible, selectedId, settings, setSettings, onOpen, onMenu, onNewNote, onMove, onPlace }) {
    const expanded = settings.expanded ?? {};
    const toggle = (folder) => setSettings((s) => ({ ...s, expanded: { ...s.expanded, [folder.id]: !s.expanded?.[folder.id] } }));
    const expand = (id) => setSettings((s) => ({ ...s, expanded: { ...s.expanded, [id]: true } }));
    const manual = settings.sort === 'manual' && !visible;
    const { drag, treeRef, rowHandlers } = useDrag({ library, onMove, onPlace, onMenu, expand, manual });

    const act = useRef(null);
    act.current = { toggle, onOpen, onMenu, onNewNote, rowHandlers };
    const now = Date.now();
    const today = new Date(now).toDateString();
    const rows = [];
    const walk = (parentId, depth) => {
        // Sub-pages folders are shown as their note's children, not as folders.
        const hiddenInbox = library.hiddenInboxId();
        const items = library.children(parentId).filter((c) => !library.isSubpagesFolder(c) && c.id !== hiddenInbox);
        for (const item of sortItems(items, settings.sort, library.orderOf(parentId))) {
            const sub = item.isFolder ? null : library.subpagesFolder(item.id);
            const hasSubpages = Boolean(sub && library.children(sub.id).length);
            if (visible && !visible.has(item.id) && !(sub && visible.has(sub.id))) continue;
            const target = drag?.target;
            rows.push(<Row key={item.id} item={item} shows={rowKey(item, now, today)} act={act} depth={depth} expanded={!!expanded[item.id]} selected={item.id === selectedId}
                canAdd={!!onNewNote} showTags={!!settings.showTags} showCreated={!!settings.showCreated} filtering={!!visible}
                dropTarget={!!target && !target.same && !target.place && target.rowId === item.id}
                dropPlace={target?.place && target.overId === item.id ? target.place : null}
                dragging={drag?.item.id === item.id} hasSubpages={hasSubpages} />);
            if (item.isFolder && (visible || expanded[item.id])) walk(item.id, depth + 1);
            else if (hasSubpages && (visible ? visible.has(sub.id) : expanded[item.id])) walk(sub.id, depth + 1);
        }
    };
    library.withIndex(() => walk(null, 0));
    const toRoot = drag?.target && !drag.target.same && !drag.target.place && drag.target.parentId === null;
    return (
        <div class={'tree' + (toRoot ? ' drop-root' : '') + (drag ? ' is-dragging' : '')} role="tree" aria-label="Notes" ref={treeRef}>
            {rows}
            {!rows.length && <p class="hint pad">{visible ? 'No notes match the filter.' : 'No notes yet. Use + to create one.'}</p>}
            {drag && (
                <div class="drag-ghost" style={{ left: `${drag.x + 14}px`, top: `${drag.y + 10}px` }} aria-hidden="true">
                    <ItemIcon item={drag.item} size={16} /> {drag.item.title}
                    <span class="drag-hint">{drag.target && !drag.target.same ? (drag.target.place ? drag.target.label : `→ ${drag.target.label}`) : drag.target?.same ? 'already here' : 'can’t drop here'}</span>
                </div>
            )}
        </div>
    );
}
