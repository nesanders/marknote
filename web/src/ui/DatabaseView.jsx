// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The interactive table of a database block (docs/database.md), used in the
// rendered note and in the live editor. It never edits the note itself: every
// change is an operation (../database.js) handed to `onOp`, which rewrites the
// block; the note then re-renders and the view is mounted again, so the place
// being edited is remembered across that (see `restore`).

import { render } from 'preact';
import { useEffect, useLayoutEffect, useRef, useState } from 'preact/hooks';
import * as Database from '../database.js';
import { Icon } from './icons.jsx';
import { decorateChips } from './pagechips.js';
import { renderInlineMarkdown } from '../markdown.js';

export const TYPE_LABELS = { text: 'Text', number: 'Number', select: 'Select', date: 'Date', checkbox: 'Checkbox' };
const TYPE_GLYPHS = { text: 'Aa', number: '#', select: '▾', date: '📅', checkbox: '☑' };
const OP_LABELS = {
    contains: 'contains', not_contains: 'does not contain', is: 'is', is_not: 'is not', empty: 'is empty', not_empty: 'is not empty',
    eq: '=', ne: '≠', lt: '<', lte: '≤', gt: '>', gte: '≥',
    before: 'is before', after: 'is after', on_or_before: 'is on or before', on_or_after: 'is on or after',
};
const NO_VALUE = new Set(['empty', 'not_empty']);

// Open panel and collapsed groups of each block (by its line) in this note.
const uiState = new Map();
/** Forgets the open panels and collapsed groups (another note was opened). */
export const resetDatabaseState = () => uiState.clear();

// Where to put the cursor after the note re-renders: {line, key, sel}.
let pendingFocus = null;
const remember = (line, el) => {
    const key = el?.dataset?.key;
    pendingFocus = key ? { line, key, sel: typeof el.selectionStart === 'number' ? el.selectionStart : null } : null;
};

function formatDate(v) {
    if (!/^\d{4}-\d{2}-\d{2}$/.test(v)) return v;
    const [y, m, d] = v.split('-').map(Number);
    return new Date(y, m - 1, d).toLocaleDateString(undefined, { year: 'numeric', month: 'short', day: 'numeric' });
}

/** A group's title: "Status: Doing", "Urgent: ✓", "Due: (empty)". */
function groupLabel(col, value) {
    if (!col) return value;
    if (col.type === 'checkbox') return Database.isChecked(value) ? '✓ Checked' : '☐ Unchecked';
    if (value === '') return `No ${col.name}`;
    return col.type === 'date' ? formatDate(value) : value;
}

function Cell({ db, col, k, row, line, onOp }) {
    const value = db.rows[row][k];
    const key = `${row}:${k}`;
    const commit = (v) => v !== value && onOp({ type: 'cell', row, col: col.name, value: v });
    const blur = (e) => {
        // (Also fired when the note re-renders and the field goes: keep the place being moved to.)
        if (e.target.value === value || !e.relatedTarget) {
            if (e.target.value !== value) commit(e.target.value);
            return;
        }
        remember(line, e.relatedTarget);
        commit(e.target.value);
    };
    const enter = (e) => {
        if (e.key === 'Escape') {
            e.preventDefault(); // (the note stays in the editor)
            e.target.value = value;
            e.target.blur();
        }
    };
    switch (col.type) {
    case 'checkbox':
        return <input type="checkbox" class="db-check" data-key={key} checked={Database.isChecked(value)} aria-label={col.name}
            onChange={(e) => {
                remember(line, e.target);
                onOp({ type: 'cell', row, col: col.name, value: e.target.checked });
            }} />;
    case 'select': {
        const opts = col.options.includes(value) || value === '' ? col.options : [...col.options, value];
        return (
            <select class={'db-select' + (value ? ' has-value' : '')} data-key={key} value={value} aria-label={col.name}
                onChange={(e) => {
                    remember(line, e.target);
                    commit(e.target.value);
                }}>
                <option value="">—</option>
                {opts.map((o) => <option value={o}>{o}</option>)}
            </select>
        );
    }
    case 'date':
        return <input type="date" class="db-input" data-key={key} value={/^\d{4}-\d{2}-\d{2}$/.test(value) ? value : ''} aria-label={col.name}
            onChange={(e) => {
                remember(line, e.target);
                commit(e.target.value);
            }} />;
    case 'number':
        return <input type="text" inputMode="decimal" class="db-input db-number" data-key={key} data-saved={value} value={value} aria-label={col.name} onBlur={blur} onKeyDown={enter} />;
    default:
        return <TextCell key={key} k={key} value={value} label={col.name} blur={blur} enter={enter} />;
    }
}

/**
 * A text cell: a link to a note shows as a page chip (docs/pages.md) until
 * the cell is edited. Click the chip to open the note, elsewhere to edit.
 */
function TextCell({ k, value, label, blur, enter }) {
    const [editing, setEditing] = useState(false);
    const shown = useRef(null);
    const rich = !editing && /\[[^\]\n]*\]\([^)\n]+\)/.test(value);
    useLayoutEffect(() => {
        if (rich && shown.current) decorateChips(shown.current, { clicks: true });
    });
    const field = useRef(null);
    useLayoutEffect(() => {
        if (editing) field.current?.focus(); // (the browser's autofocus is for the first one on a page only)
    }, [editing]);
    if (rich) {
        return (
            <div class="db-input db-rich" tabIndex={0} role="textbox" aria-label={label} data-key={k}
                onClick={(e) => !e.target.closest('a') && setEditing(true)}
                onKeyDown={(e) => {
                    if (e.key === 'Enter' || e.key === 'F2' || (e.key.length === 1 && !e.ctrlKey && !e.metaKey)) {
                        if (e.key !== 'Enter' && e.key !== 'F2') return setEditing(true);
                        e.preventDefault();
                        e.stopPropagation();
                        setEditing(true);
                    }
                }}
                ref={shown} dangerouslySetInnerHTML={{ __html: renderInlineMarkdown(value) }} />
        );
    }
    return <input type="text" class="db-input" data-key={k} data-saved={value} value={value} aria-label={label} ref={field}
        onBlur={(e) => {
            blur(e);
            setEditing(false);
        }} onKeyDown={enter} />;
}

const cellAt = (el) => {
    const m = /^(\d+):(\d+)$/.exec(el?.dataset?.key ?? '');
    return m ? { row: Number(m[1]), k: Number(m[2]) } : null;
};

/** The value a cell's editor holds now (typed text may not be saved yet). */
function editorValue(el, db, at) {
    if (el.type === 'checkbox') return el.checked ? '[x]' : '[ ]';
    return 'value' in el ? el.value : db.rows[at.row][at.k];
}

/**
 * Enter: on to the same column in the next row shown, or a new row after the
 * last one (with the values of its groups). Ctrl/Cmd+C on a cell with no text
 * selected copies the whole value.
 */
function onTableKey(e, db, order, groupOf, line, onOp) {
    const at = cellAt(e.target);
    if (!at) return;
    if ((e.ctrlKey || e.metaKey) && e.key === 'c' && !e.shiftKey) {
        const el = e.target;
        const selected = typeof el.selectionStart === 'number' && el.selectionStart !== el.selectionEnd;
        if (!selected) {
            e.preventDefault();
            navigator.clipboard?.writeText(Database.normalizeCell(db.columns[at.k].type, editorValue(el, db, at)));
        }
        return;
    }
    if (e.key !== 'Enter' || e.isComposing || e.shiftKey || e.target.tagName === 'SELECT') return;
    e.preventDefault();
    const ops = [];
    const col = db.columns[at.k];
    const now = editorValue(e.target, db, at);
    if (col.type !== 'checkbox' && now !== db.rows[at.row][at.k]) ops.push({ type: 'cell', row: at.row, col: col.name, value: now });
    const i = order.indexOf(at.row);
    let next = i >= 0 && i + 1 < order.length ? order[i + 1] : null;
    if (next === null) {
        const values = groupOf.get(at.row) ?? {};
        const cells = db.columns.map((c) => Database.normalizeCell(c.type, Object.hasOwn(values, c.name) ? values[c.name] : ''));
        if (Database.matches(db, cells, db.view.filter)) {
            ops.push({ type: 'addRow', values });
            next = db.rows.length;
        } else next = at.row; // (the filter would hide a new one)
    }
    pendingFocus = { line, key: `${next}:${at.k}`, sel: null };
    if (ops.length) onOp(ops);
    else document.querySelector(`.db-block [data-key="${next}:${at.k}"]`)?.focus();
}

/** Ctrl+Z and Ctrl+Shift+Z (or Ctrl+Y) in a cell: what is typed there and not in the note yet, then what was done to the note. */
function onUndoKey(e, onUndo) {
    const key = e.key.toLowerCase();
    if (!(e.ctrlKey || e.metaKey) || e.altKey || (key !== 'z' && key !== 'y') || !cellAt(e.target)) return false;
    const { saved } = e.target.dataset;
    if (saved !== undefined && e.target.value !== saved) return true; // (the browser's own)
    e.preventDefault();
    onUndo(key === 'y' || e.shiftKey);
    return true;
}

/** Splits pasted text into rows of cells (tabs between cells, as spreadsheets and Notion copy them). */
export function parseCells(text) {
    const lines = text.replace(/\r\n?/g, '\n').replace(/\n$/, '').split('\n');
    return lines.map((l) => l.split('\t'));
}

/**
 * Pasting several cells (or into a cell that is not a text field) fills the
 * table from the focused cell: right across the columns, down the rows shown,
 * adding rows past the end. One undo step.
 */
function onTablePaste(e, db, order, groupOf, line, onOp) {
    const at = cellAt(e.target);
    if (!at) return;
    const text = e.clipboardData?.getData('text/plain') ?? '';
    const grid = parseCells(text);
    const single = grid.length === 1 && grid[0].length === 1;
    const textField = e.target.tagName === 'INPUT' && e.target.type === 'text';
    if (single && textField) return; // typed into the field as usual
    e.preventDefault();
    const ops = [];
    let start = order.indexOf(at.row);
    if (start < 0) start = order.length;
    let added = 0;
    grid.forEach((cells, i) => {
        let row = order[start + i];
        if (row === undefined) {
            ops.push({ type: 'addRow', values: groupOf.get(order[order.length - 1]) ?? {} });
            row = db.rows.length + added;
            added += 1;
        }
        cells.forEach((v, j) => {
            const col = db.columns[at.k + j];
            if (col) ops.push({ type: 'cell', row, col: col.name, value: v.trim() });
        });
    });
    pendingFocus = { line, key: `${at.row}:${at.k}`, sel: null };
    onOp(ops);
}

/** Escape closes the menu, and nothing else: the note stays in the editor. */
const closeOnEscape = (close) => (e) => {
    if (e.key !== 'Escape') return;
    e.preventDefault();
    close();
};

/** A row's menu (docs/database.md): insert above or below, duplicate, delete. */
function RowMenu({ menu, onOp, close }) {
    const ref = useRef(null);
    useEffect(() => {
        const away = (e) => !ref.current?.contains(e.target) && close();
        const key = closeOnEscape(close);
        document.addEventListener('pointerdown', away);
        document.addEventListener('keydown', key);
        ref.current?.querySelector('button')?.focus();
        return () => {
            document.removeEventListener('pointerdown', away);
            document.removeEventListener('keydown', key);
        };
    }, []);
    const run = (op) => {
        close();
        onOp(op);
    };
    // On screen, whatever the scroll position (fixed, kept inside the window).
    const x = Math.min(menu.x, window.innerWidth - 200);
    const y = Math.min(menu.y, window.innerHeight - 170);
    return (
        <div class="db-row-menu" role="menu" aria-label="Row actions" ref={ref} style={{ left: `${Math.max(4, x)}px`, top: `${Math.max(4, y)}px` }}>
            <button type="button" role="menuitem" onClick={() => run({ type: 'insertRow', row: menu.row, below: false })}>Insert Row Above</button>
            <button type="button" role="menuitem" onClick={() => run({ type: 'insertRow', row: menu.row, below: true })}>Insert Row Below</button>
            <button type="button" role="menuitem" onClick={() => run({ type: 'duplicateRow', row: menu.row })}>Duplicate Row</button>
            <hr />
            <button type="button" role="menuitem" class="danger-text" onClick={() => run({ type: 'deleteRow', row: menu.row })}>Delete Row</button>
        </div>
    );
}

/** The menu of a column header: rename, type, choices, move, delete. */
function ColumnMenu({ db, k, onOp, close }) {
    const col = db.columns[k];
    const [name, setName] = useState(col.name);
    const [choices, setChoices] = useState((col.options ?? []).join('\n'));
    const rename = () => name.trim() && name.trim() !== col.name && onOp({ type: 'renameColumn', col: col.name, name });
    return (
        <div class="db-panel db-colmenu" role="dialog" aria-label={`Column ${col.name}`} onKeyDown={closeOnEscape(close)}>
            <label>Name
                <input type="text" value={name} data-key={`colname:${k}`} onInput={(e) => setName(e.target.value)}
                    onKeyDown={(e) => e.key === 'Enter' && (rename(), close())} onBlur={rename} />
            </label>
            <label>Type
                <select value={col.type} onChange={(e) => onOp({ type: 'columnType', col: col.name, colType: e.target.value })}>
                    {Database.TYPES.map((t) => <option value={t}>{TYPE_LABELS[t]}</option>)}
                </select>
            </label>
            {col.type === 'select' && (
                <label>Choices (one per line)
                    <textarea rows={Math.min(8, Math.max(3, col.options.length + 1))} value={choices} onInput={(e) => setChoices(e.target.value)}
                        onBlur={() => choices !== col.options.join('\n') && onOp({ type: 'options', col: col.name, options: choices.split('\n') })} />
                </label>
            )}
            <div class="db-row-buttons">
                <button type="button" disabled={k === 0} onClick={() => onOp({ type: 'moveColumn', col: col.name, to: k - 1 })}>← Move</button>
                <button type="button" disabled={k === db.columns.length - 1} onClick={() => onOp({ type: 'moveColumn', col: col.name, to: k + 1 })}>Move →</button>
                {col.width && <button type="button" key="width" onClick={() => {
                    close(); // (nor is the focus left on the button after it: Delete)
                    onOp({ type: 'columnWidths', widths: { [col.name]: 0 } });
                }}>Default width</button>}
                <button type="button" key="delete" class="danger" disabled={db.columns.length === 1} onClick={() => {
                    close();
                    onOp({ type: 'deleteColumn', col: col.name });
                }}>Delete</button>
            </div>
        </div>
    );
}

const emptyCondition = (db) => {
    const col = db.columns[0];
    return { col: col.name, op: Database.OPS[col.type][0], value: col.type === 'checkbox' ? 'true' : '' };
};

/** One condition of the filter. */
function Condition({ db, cond, set, remove }) {
    const col = db.columns.find((c) => c.name === cond.col) ?? db.columns[0];
    const ops = Database.OPS[col.type];
    const change = (patch) => set({ ...cond, ...patch });
    let input = null;
    if (!NO_VALUE.has(cond.op)) {
        if (col.type === 'checkbox') {
            input = <select value={cond.value === 'false' ? 'false' : 'true'} onChange={(e) => change({ value: e.target.value })}><option value="true">checked</option><option value="false">unchecked</option></select>;
        } else if (col.type === 'select') {
            input = <select value={cond.value} onChange={(e) => change({ value: e.target.value })}><option value="">—</option>{col.options.map((o) => <option value={o}>{o}</option>)}</select>;
        } else if (col.type === 'date') {
            input = <input type="date" value={cond.value} onChange={(e) => change({ value: e.target.value })} />;
        } else {
            input = <input type="text" inputMode={col.type === 'number' ? 'decimal' : undefined} value={cond.value} placeholder="Value" onChange={(e) => change({ value: e.target.value })} />;
        }
    }
    return (
        <div class="db-cond">
            <select value={col.name} aria-label="Column" onChange={(e) => {
                const c = db.columns.find((x) => x.name === e.target.value);
                set({ col: c.name, op: Database.OPS[c.type].includes(cond.op) ? cond.op : Database.OPS[c.type][0], value: c.type === 'checkbox' ? 'true' : '' });
            }}>
                {db.columns.map((c) => <option value={c.name}>{c.name}</option>)}
            </select>
            <select value={cond.op} aria-label="Condition" onChange={(e) => change({ op: e.target.value })}>
                {ops.map((o) => <option value={o}>{OP_LABELS[o]}</option>)}
            </select>
            {input}
            <button type="button" class="db-x" aria-label="Remove condition" onClick={remove}>×</button>
        </div>
    );
}

/** An and/or group of conditions and groups, to any depth. */
function FilterGroup({ db, group, set, remove, depth = 0 }) {
    const key = group.and ? 'and' : 'or';
    const items = group[key];
    const setItems = (next) => set({ [key]: next });
    return (
        <div class={'db-fgroup' + (depth ? ' nested' : '')}>
            <div class="db-fgroup-head">
                <select value={key} aria-label="Match" onChange={(e) => set({ [e.target.value]: items })}>
                    <option value="and">All of</option>
                    <option value="or">Any of</option>
                </select>
                {remove && <button type="button" class="db-x" aria-label="Remove group" onClick={remove}>×</button>}
            </div>
            {items.map((c, i) => {
                const setOne = (v) => setItems(items.map((x, j) => (j === i ? v : x)));
                const removeOne = () => setItems(items.filter((_, j) => j !== i));
                return c.and || c.or
                    ? <FilterGroup db={db} group={c} set={setOne} remove={removeOne} depth={depth + 1} />
                    : <Condition db={db} cond={c} set={setOne} remove={removeOne} />;
            })}
            <div class="db-row-buttons">
                <button type="button" onClick={() => setItems([...items, emptyCondition(db)])}>+ Condition</button>
                {depth < 3 && <button type="button" onClick={() => setItems([...items, { [key === 'and' ? 'or' : 'and']: [emptyCondition(db)] }])}>+ Group</button>}
            </div>
        </div>
    );
}

/** Sort or group levels: a column (and a direction) per level, in order. */
function Levels({ db, levels, withDir, set, addLabel }) {
    const used = new Set(levels.map((l) => l.col));
    const free = db.columns.filter((c) => !used.has(c.name));
    return (
        <div class="db-levels">
            {levels.map((l, i) => (
                <div class="db-cond">
                    <span class="db-level-n">{i + 1}.</span>
                    <select value={l.col} aria-label="Column" onChange={(e) => set(levels.map((x, j) => (j === i ? { ...x, col: e.target.value } : x)))}>
                        {db.columns.filter((c) => c.name === l.col || !used.has(c.name)).map((c) => <option value={c.name}>{c.name}</option>)}
                    </select>
                    {withDir && (
                        <select value={l.dir} aria-label="Direction" onChange={(e) => set(levels.map((x, j) => (j === i ? { ...x, dir: e.target.value } : x)))}>
                            <option value="asc">Ascending</option>
                            <option value="desc">Descending</option>
                        </select>
                    )}
                    <button type="button" class="db-x" aria-label="Move up" disabled={i === 0} onClick={() => {
                        const next = [...levels];
                        [next[i - 1], next[i]] = [next[i], next[i - 1]];
                        set(next);
                    }}>↑</button>
                    <button type="button" class="db-x" aria-label="Remove" onClick={() => set(levels.filter((_, j) => j !== i))}>×</button>
                </div>
            ))}
            {free.length > 0 && <div class="db-row-buttons"><button type="button" onClick={() => set([...levels, { col: free[0].name, dir: 'asc' }])}>{addLabel}</button></div>}
        </div>
    );
}

function countConditions(f) {
    if (!f) return 0;
    return (f.and ?? f.or).reduce((n, c) => n + (c.and || c.or ? countConditions(c) : 1), 0);
}

// The widths of columns that were given none, once another one was (pixels; at least: they share what is left).
const TYPE_WIDTHS = { text: 198, number: 90, select: 126, date: 146, checkbox: 60 };
const HANDLE = '1.5rem';
const ACTIONS = '1.8rem';

/**
 * How the table is laid out: {cls, width, cols: [css width]}. As its content
 * wants while no column has a width of its own (docs/database.md); else each is
 * as wide as it says, the others share the rest of the note's width, and what
 * is left when all have one is empty.
 */
function layoutOf(types, widths) {
    if (!widths.some(Boolean)) return { cls: '', width: '', cols: ['', ...widths.map(() => ''), ''] };
    const least = widths.reduce((sum, w, k) => sum + (w || TYPE_WIDTHS[types[k]]), 0);
    const all = widths.every(Boolean);
    return {
        cls: all ? ' db-sized db-all-sized' : ' db-sized',
        width: `max(100%, calc(${HANDLE} + ${ACTIONS} + ${least}px))`,
        cols: [HANDLE, ...widths.map((w) => (w ? `${w}px` : '')), all ? '' : ACTIONS],
    };
}

/** Lays the table out like that right away, while an edge is dragged. */
function lay(table, layout) {
    table.className = `db-table${layout.cls}`;
    table.style.width = layout.width;
    [...table.querySelectorAll('col')].forEach((col, k) => {
        col.style.width = layout.cols[k];
    });
}

/** The interactive database. `markdown` is the block; ops are given to onOp (without `line`). `onUndo`: in the editor, (redo) => … */
export function DatabaseView({ markdown, line, onOp, onUndo = null }) {
    const db = Database.parse(markdown);
    // Kept across re-renders of the note (each edit mounts the view again).
    const ui = uiState.get(line) ?? { panel: null, collapsed: new Set() };
    const [panel, setPanelState] = useState(ui.panel); // 'filter' | 'sort' | 'group' | {col: k}
    const [collapsed, setCollapsedState] = useState(ui.collapsed);
    const [rowMenu, setRowMenu] = useState(null); // {row, x, y}
    const setPanel = (p) => {
        uiState.set(line, { ...ui, panel: p, collapsed });
        setPanelState(p);
    };
    const setCollapsed = (c) => {
        uiState.set(line, { ...ui, panel, collapsed: c });
        setCollapsedState(c);
    };
    const root = useRef(null);

    // Back to the cell (or field) that was being edited before the note re-rendered.
    useLayoutEffect(() => {
        const p = pendingFocus;
        if (!p || p.line !== line || !root.current) return;
        const el = root.current.querySelector(`[data-key="${CSS.escape(p.key)}"]`);
        if (!el) return;
        pendingFocus = null;
        el.focus();
        if (p.sel !== null && typeof el.setSelectionRange === 'function' && el.type === 'text') el.setSelectionRange(p.sel, p.sel);
    });
    useEffect(() => {
        if (!panel) return undefined;
        const away = (e) => !root.current?.contains(e.target) && setPanel(null);
        document.addEventListener('pointerdown', away);
        return () => document.removeEventListener('pointerdown', away);
    }, [panel]);

    if (!db) return null;
    const view = db.view;
    const setView = (patch) => onOp({ type: 'view', view: { ...view, ...patch } });
    const result = Database.query(db);
    const nFilter = countConditions(view.filter);
    const toggle = (p) => setPanel(panel === p ? null : p);

    // A row's menu: from its handle, or a right-click on the row.
    const openRowMenu = (r, x, y) => setRowMenu({ row: r, x, y });
    const rowEl = (r, depth) => (
        <tr class={'db-row' + (rowMenu?.row === r ? ' menu-open' : '')} onContextMenu={(e) => {
            if (e.target.closest('input[type="text"]') && e.target.selectionStart !== e.target.selectionEnd) return; // copy/paste a selection as usual
            e.preventDefault();
            openRowMenu(r, e.clientX, e.clientY);
        }}>
            <td class="db-handle">
                <button type="button" class="db-grip" aria-label="Row actions" title="Row actions (or right-click the row)" aria-haspopup="menu"
                    onClick={(e) => {
                        const b = e.currentTarget.getBoundingClientRect();
                        openRowMenu(r, b.left, b.bottom);
                    }}><Icon name="grip" size={16} /></button>
            </td>
            {db.columns.map((c, k) => <td class={'db-cell type-' + c.type} style={k === 0 && depth ? { paddingLeft: `${depth * 1.1 + 0.3}rem` } : undefined}><Cell db={db} col={c} k={k} row={r} line={line} onOp={onOp} /></td>)}
            <td class="db-actions" />
        </tr>
    );
    // Dragging the edge at the end of a column's header. The first time all columns get the width they
    // are shown with, so that the others stay as they are.
    const types = db.columns.map((c) => c.type);
    const widths = db.columns.map((c) => c.width ?? 0);
    const layout = layoutOf(types, widths);
    const startSizing = (e, k) => {
        if (e.button !== 0) return;
        e.preventDefault(); // (the caret stays in the cell being edited)
        const edge = e.currentTarget;
        const table = edge.closest('table');
        const scroller = table.parentElement;
        const at = (ev) => ev.clientX + scroller.scrollLeft;
        const from = at(e);
        const shown = [...table.tHead.rows[0].cells].slice(1, -1).map((th) => Math.round(th.getBoundingClientRect().width));
        let next = null;
        edge.setPointerCapture(e.pointerId);
        const move = (ev) => {
            if (!next && Math.abs(at(ev) - from) < 3) return;
            edge.classList.add('sizing');
            const width = Math.min(Database.MAX_WIDTH, Math.max(Database.MIN_WIDTH, Math.round(shown[k] + at(ev) - from)));
            next = widths.map((w, i) => (i === k ? width : w || shown[i]));
            lay(table, layoutOf(types, next));
        };
        const up = (ev) => {
            for (const type of ['pointermove', 'pointerup', 'pointercancel']) edge.removeEventListener(type, type === 'pointermove' ? move : up);
            edge.classList.remove('sizing');
            if (!next) return;
            lay(table, layout); // (as it was drawn: what changes is drawn from there)
            if (ev.type === 'pointercancel') return;
            const ops = [{ type: 'columnWidths', widths: Object.fromEntries(db.columns.flatMap((c, i) => (next[i] === widths[i] ? [] : [[c.name, next[i]]]))) }];
            // What is typed in a cell and not in the note yet goes along: the table can be drawn anew.
            const el = document.activeElement;
            const cell = table.contains(el) ? cellAt(el) : null;
            if (cell) {
                remember(line, el);
                if (el.dataset.saved !== undefined && el.value !== el.dataset.saved) ops.unshift({ type: 'cell', row: cell.row, col: db.columns[cell.k].name, value: el.value });
            }
            onOp(ops);
        };
        edge.addEventListener('pointermove', move);
        edge.addEventListener('pointerup', up);
        edge.addEventListener('pointercancel', up);
    };
    const body = [];
    const order = []; // rows in the order shown
    const groupOf = new Map(); // row -> values of its groups (for a new row next to it)
    const walk = (node, depth, path, values) => {
        if (node.rows) {
            node.rows.forEach((r) => {
                order.push(r);
                groupOf.set(r, values);
                body.push(rowEl(r, depth));
            });
            return;
        }
        for (const g of node.groups) {
            const key = `${path}/${g.col}=${g.value}`;
            const col = db.columns.find((c) => c.name === g.col);
            const closed = collapsed.has(key);
            const vals = { ...values, [g.col]: col?.type === 'checkbox' ? Database.isChecked(g.value) : g.value };
            body.push(
                <tr class={'db-group depth-' + Math.min(depth, 3)}>
                    <td colSpan={db.columns.length + 2} style={{ paddingLeft: `${depth * 1.1 + 0.3}rem` }}>
                        <button type="button" class="db-group-toggle" aria-expanded={!closed} onClick={() => {
                            const next = new Set(collapsed);
                            if (closed) next.delete(key);
                            else next.add(key);
                            setCollapsed(next);
                        }}>
                            <span class="db-caret">{closed ? '▸' : '▾'}</span>
                            <span class="db-group-col">{g.col}</span> {groupLabel(col, g.value)} <span class="db-count">{g.count}</span>
                        </button>
                        <button type="button" class="db-x db-group-add" title={`New row in ${groupLabel(col, g.value)}`} aria-label="New row in this group"
                            onClick={() => onOp({ type: 'addRow', values: vals })}>+</button>
                    </td>
                </tr>,
            );
            if (!closed) walk(g, depth + 1, key, vals);
        }
    };
    walk(result, 0, '', {});
    const shown = (function count(n) {
        return n.rows ? n.rows.length : n.groups.reduce((s, g) => s + count(g), 0);
    })(result);

    return (
        <div class="db-view" ref={root} onClick={(e) => e.stopPropagation()}>
            <div class="db-bar">
                <span class="block-label">Database <span class="db-shown">· {shown === db.rows.length ? `${db.rows.length} ${db.rows.length === 1 ? 'row' : 'rows'}` : `${shown} of ${db.rows.length} rows`}</span></span>
                <button type="button" class={'db-tool' + (nFilter ? ' active' : '')} aria-expanded={panel === 'filter'} onClick={() => toggle('filter')}>Filter{nFilter ? ` (${nFilter})` : ''}</button>
                <button type="button" class={'db-tool' + (view.sort.length ? ' active' : '')} aria-expanded={panel === 'sort'} onClick={() => toggle('sort')}>Sort{view.sort.length ? ` (${view.sort.length})` : ''}</button>
                <button type="button" class={'db-tool' + (view.group.length ? ' active' : '')} aria-expanded={panel === 'group'} onClick={() => toggle('group')}>Group{view.group.length ? ` (${view.group.length})` : ''}</button>
            </div>
            {panel === 'filter' && (
                <div class="db-panel" aria-label="Filter">
                    <FilterGroup db={db} group={view.filter ?? { and: [] }} set={(f) => setView({ filter: f })} />
                </div>
            )}
            {panel === 'sort' && (
                <div class="db-panel" aria-label="Sort">
                    <Levels db={db} levels={view.sort} withDir set={(sort) => setView({ sort })} addLabel="+ Sort" />
                </div>
            )}
            {panel === 'group' && (
                <div class="db-panel" aria-label="Group">
                    <Levels db={db} levels={view.group.map((col) => ({ col }))} set={(levels) => setView({ group: levels.map((l) => l.col) })} addLabel="+ Group by" />
                </div>
            )}
            {typeof panel?.col === 'number' && db.columns[panel.col] && <ColumnMenu key={panel.col} db={db} k={panel.col} onOp={onOp} close={() => setPanel(null)} />}
            <div class="db-scroll">
                <table class={`db-table${layout.cls}`} style={{ width: layout.width }} onKeyDown={(e) => (onUndo && onUndoKey(e, onUndo)) || onTableKey(e, db, order, groupOf, line, onOp)} onPaste={(e) => onTablePaste(e, db, order, groupOf, line, onOp)}>
                    <colgroup>{layout.cols.map((width) => <col style={{ width }} />)}</colgroup>
                    <thead>
                        <tr>
                            <th class="db-handle" aria-hidden="true" />
                            {db.columns.map((c, k) => (
                                <th class={'type-' + c.type}>
                                    <button type="button" class="db-colhead" aria-expanded={panel?.col === k} onClick={() => setPanel(panel?.col === k ? null : { col: k })} title={`${TYPE_LABELS[c.type]} column`}>
                                        <span class="db-glyph" aria-hidden="true">{TYPE_GLYPHS[c.type]}</span>{c.name}
                                    </button>
                                    <span class="db-edge" title="Drag to resize; double-click for the default width" onPointerDown={(e) => startSizing(e, k)}
                                        onDblClick={(e) => {
                                            e.stopPropagation(); // (the note as shown would open in the editor)
                                            if (c.width) onOp({ type: 'columnWidths', widths: { [c.name]: 0 } });
                                        }} />
                                </th>
                            ))}
                            <th class="db-actions">
                                <button type="button" class="db-x" title="Add a column" aria-label="Add a column" onClick={() => onOp({ type: 'addColumn', name: 'Column', colType: 'text' })}>+</button>
                            </th>
                        </tr>
                    </thead>
                    <tbody>{body}</tbody>
                </table>
            </div>
            <button type="button" class="db-new" onClick={() => {
                pendingFocus = { line, key: `${db.rows.length}:0`, sel: null };
                onOp({ type: 'addRow' });
            }}>+ New row</button>
            {rowMenu && <RowMenu menu={rowMenu} onOp={onOp} close={() => setRowMenu(null)} />}
        </div>
    );
}

/** Applies one op or a list of ops (as one change) to the block at `line`. */
export function applyOps(body, ops, line) {
    let out = body;
    let changed = false;
    for (const op of Array.isArray(ops) ? ops : [ops]) {
        const next = Database.apply(out, { ...op, line });
        if (next === null) continue;
        out = next;
        changed = true;
    }
    return changed ? out : null;
}

/**
 * Mounts the interactive view into each `.db-block` placeholder under `root`.
 * `body()` gives the note's current body and `save(body)` stores a new one.
 * Returns a function that unmounts them.
 */
export function mountDatabases(root, body, save) {
    const els = [...root.querySelectorAll('.db-block[data-db-line]')];
    for (const el of els) {
        const line = Number(el.dataset.dbLine);
        const db = Database.locate(body(), line);
        if (!db) continue;
        const markdown = Database.serialize(db).join('\n');
        el.textContent = '';
        render(<DatabaseView markdown={markdown} line={line} onOp={(op) => {
            const next = applyOps(body(), op, line);
            if (next !== null) save(next);
        }} />, el);
    }
    return () => els.forEach((el) => render(null, el));
}
