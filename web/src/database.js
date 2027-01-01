// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Database blocks (see docs/database.md): a Markdown table with typed columns
// and a saved view (nested filters, sorts, group-bys), described by a JSON
// comment just above it. Everything works on note bodies as plain text, by
// line number; the desktop app has a port of the same rules, checked against
// the same fixtures (src/autotests/data/database.json).

export const TYPES = ['text', 'number', 'select', 'date', 'checkbox'];
/** What a column can be resized to, in pixels (at the normal size of text). */
export const MIN_WIDTH = 40;
export const MAX_WIDTH = 2000;
const MARKER_RE = /^<!--\s*marknote-db\s+(\{.*\})\s*-->\s*$/;
const ROW_RE = /^ {0,3}\|/;
const DELIM_CELL_RE = /^:?-+:?$/;
const DATE_RE = /^\d{4}-\d{2}-\d{2}$/;
const NUMBER_RE = /^[+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?$/;

export const OPS = {
    text: ['contains', 'not_contains', 'is', 'is_not', 'empty', 'not_empty'],
    number: ['eq', 'ne', 'lt', 'lte', 'gt', 'gte', 'empty', 'not_empty'],
    select: ['is', 'is_not', 'empty', 'not_empty'],
    date: ['is', 'before', 'after', 'on_or_before', 'on_or_after', 'empty', 'not_empty'],
    checkbox: ['is'],
};

/** Bodies with Windows line ends are worked on with "\n" and written back with "\r\n". */
function withLf(body, fn) {
    if (!body.includes('\r\n')) return fn(body);
    const out = fn(body.replace(/\r\n/g, '\n'));
    return typeof out === 'string' ? out.replace(/\n/g, '\r\n') : out;
}

// ---------------------------------------------------------------------------
// JSON written the same way by both apps: keys sorted, no spaces, "<" and ">"
// escaped (so the comment cannot be closed early), other characters as is.

function jsonString(s) {
    let out = '"';
    for (const ch of s) {
        const c = ch.codePointAt(0);
        if (ch === '"') out += '\\"';
        else if (ch === '\\') out += '\\\\';
        else if (ch === '\n') out += '\\n';
        else if (ch === '\r') out += '\\r';
        else if (ch === '\t') out += '\\t';
        else if (ch === '\b') out += '\\b';
        else if (ch === '\f') out += '\\f';
        else if (c < 0x20 || ch === '<' || ch === '>') out += '\\u' + c.toString(16).padStart(4, '0');
        else out += ch;
    }
    return out + '"';
}

export function stringify(v) {
    if (v === null || v === undefined) return 'null';
    if (typeof v === 'string') return jsonString(v);
    if (typeof v === 'number') return Number.isFinite(v) ? String(v) : 'null';
    if (typeof v === 'boolean') return v ? 'true' : 'false';
    if (Array.isArray(v)) return '[' + v.map(stringify).join(',') + ']';
    const keys = Object.keys(v).filter((k) => v[k] !== undefined).sort();
    return '{' + keys.map((k) => jsonString(k) + ':' + stringify(v[k])).join(',') + '}';
}

// ---------------------------------------------------------------------------
// Table cells

/** Splits a table row into cells: outer pipes dropped, "\|" is a pipe inside a cell. */
export function splitRow(line) {
    let s = line.trim();
    if (s.startsWith('|')) s = s.slice(1);
    if (s.endsWith('|') && !s.endsWith('\\|')) s = s.slice(0, -1);
    const cells = [];
    let cur = '';
    for (let i = 0; i < s.length; ++i) {
        if (s[i] === '\\' && s[i + 1] === '|') {
            cur += '|';
            i += 1;
        } else if (s[i] === '|') {
            cells.push(cur.trim());
            cur = '';
        } else {
            cur += s[i];
        }
    }
    cells.push(cur.trim());
    return cells;
}

const escapeCell = (v) => String(v ?? '').replace(/\s*\n\s*/g, ' ').trim().replace(/\|/g, '\\|');

/** A cell's value as stored: checkboxes as "[x]"/"[ ]", the rest as typed (one line). */
export function normalizeCell(type, value) {
    if (type === 'checkbox') return isChecked(value) ? '[x]' : '[ ]';
    return String(value ?? '').replace(/\s*\n\s*/g, ' ').trim();
}

export const isChecked = (v) => v === true || /^\[[xX]\]$/.test(String(v ?? '').trim()) || String(v).trim().toLowerCase() === 'true';

// ---------------------------------------------------------------------------
// Parsing

function parseMeta(json) {
    let meta;
    try {
        meta = JSON.parse(json);
    } catch {
        return null;
    }
    return meta && typeof meta === 'object' && !Array.isArray(meta) ? meta : null;
}

/** A column's width as stored: whole pixels, 0 for none (as wide as its type is). */
const cleanWidth = (v) => (typeof v === 'number' && Number.isFinite(v) && v > 0 ? Math.min(MAX_WIDTH, Math.max(MIN_WIDTH, Math.round(v))) : 0);

function cleanView(v) {
    const view = v && typeof v === 'object' && !Array.isArray(v) ? { ...v } : {};
    view.sort = Array.isArray(view.sort) ? view.sort.filter((s) => s && typeof s.col === 'string').map((s) => ({ col: s.col, dir: s.dir === 'desc' ? 'desc' : 'asc' })) : [];
    view.group = Array.isArray(view.group) ? view.group.filter((g) => typeof g === 'string') : [];
    view.filter = cleanFilter(view.filter);
    return view;
}

function cleanFilter(f) {
    if (!f || typeof f !== 'object') return null;
    const key = Array.isArray(f.and) ? 'and' : Array.isArray(f.or) ? 'or' : null;
    if (!key) return null;
    const items = f[key].map((c) => (c && (Array.isArray(c.and) || Array.isArray(c.or)) ? cleanFilter(c) : c && typeof c.col === 'string' && typeof c.op === 'string' ? { col: c.col, op: c.op, value: c.value === undefined || c.value === null ? '' : String(c.value) } : null)).filter(Boolean);
    return { [key]: items };
}

/** The database block starting at line i (its marker), or null. */
function parseBlockAt(lines, i) {
    const m = MARKER_RE.exec(lines[i]);
    if (!m) return null;
    const meta = parseMeta(m[1]);
    if (!meta) return null;
    if (i + 2 >= lines.length || !ROW_RE.test(lines[i + 1])) return null;
    const header = splitRow(lines[i + 1]);
    const delim = splitRow(lines[i + 2]);
    if (!ROW_RE.test(lines[i + 2]) || !delim.every((c) => DELIM_CELL_RE.test(c)) || delim.length !== header.length) return null;
    const metaCols = meta.columns && typeof meta.columns === 'object' ? meta.columns : {};
    const seen = new Set();
    const columns = header.map((raw) => {
        let name = raw || 'Column';
        for (let n = 2; seen.has(name); ++n) name = `${raw || 'Column'} ${n}`;
        seen.add(name);
        const c = metaCols[raw] && typeof metaCols[raw] === 'object' ? metaCols[raw] : {};
        const type = TYPES.includes(c.type) ? c.type : 'text';
        const col = { name, type };
        if (type === 'select') col.options = Array.isArray(c.options) ? c.options.map(String) : [];
        const width = cleanWidth(c.width);
        if (width) col.width = width;
        return col;
    });
    let end = i + 3;
    const rows = [];
    while (end < lines.length && ROW_RE.test(lines[end])) {
        const cells = splitRow(lines[end]);
        const row = columns.map((c, k) => normalizeCell(c.type, cells[k] ?? ''));
        // More cells than columns (a "|" typed by hand, not written "\\|"): they stay, in the last text column.
        const more = cells.slice(columns.length).filter(Boolean);
        const last = columns.findLastIndex((c) => c.type === 'text');
        if (more.length && last >= 0) row[last] = [row[last], ...more].filter(Boolean).join(' | ');
        rows.push(row);
        end += 1;
    }
    const extra = {};
    for (const k of Object.keys(meta)) if (k !== 'columns' && k !== 'view') extra[k] = meta[k];
    return { start: i, end, columns, rows, view: cleanView(meta.view), extra };
}

/** All database blocks in a body: [{start, end, columns, rows, view, extra}], lines [start, end). */
export function findBlocks(body) {
    const lines = body.replace(/\r\n/g, '\n').split('\n');
    const blocks = [];
    let fence = null; // {ch, len} of the open code fence (CommonMark rules)
    for (let i = 0; i < lines.length; ++i) {
        const f = /^ {0,3}(`{3,}|~{3,})(.*)$/.exec(lines[i]);
        if (fence) {
            if (f && f[1][0] === fence.ch && f[1].length >= fence.len && !f[2].trim()) fence = null;
            continue;
        }
        if (f && !(f[1][0] === '`' && f[2].includes('`'))) {
            fence = { ch: f[1][0], len: f[1].length };
            continue;
        }
        const block = parseBlockAt(lines, i);
        if (block) {
            blocks.push(block);
            i = block.end - 1;
        }
    }
    return blocks;
}

/** The database block containing a line, or null. */
export function locate(body, line) {
    return findBlocks(body).find((b) => line >= b.start && line < b.end) ?? null;
}

/** Parses one block's own markdown (as the desktop app holds it). */
export function parse(markdown) {
    return findBlocks(markdown)[0] ?? null;
}

// ---------------------------------------------------------------------------
// Writing

/** The block's lines. */
export function serialize(db) {
    const columns = {};
    for (const c of db.columns) columns[c.name] = { ...(c.type === 'select' ? { options: c.options ?? [] } : {}), type: c.type, ...(c.width ? { width: c.width } : {}) };
    const view = {};
    if (db.view.filter && (db.view.filter.and ?? db.view.filter.or).length) view.filter = db.view.filter;
    if (db.view.sort.length) view.sort = db.view.sort;
    if (db.view.group.length) view.group = db.view.group;
    for (const k of Object.keys(db.view)) if (!['filter', 'sort', 'group'].includes(k)) view[k] = db.view[k];
    const meta = { ...db.extra, columns, view };
    const row = (cells) => '| ' + cells.map(escapeCell).join(' | ') + ' |';
    return [
        `<!-- marknote-db ${stringify(meta)} -->`,
        row(db.columns.map((c) => c.name)),
        '| ' + db.columns.map((c) => (c.type === 'number' ? '---:' : '---')).join(' | ') + ' |',
        ...db.rows.map((r) => row(db.columns.map((c, k) => normalizeCell(c.type, r[k])))),
    ];
}

function replaceBlock(body, db) {
    const lines = body.split('\n');
    const out = serialize(db);
    // A line right after the table would join it.
    if (db.end < lines.length && lines[db.end].trim() !== '') out.push('');
    lines.splice(db.start, db.end - db.start, ...out);
    return lines.join('\n');
}

/** Markdown for a new database block. */
export function newBlock() {
    const db = {
        start: 0,
        end: 0,
        columns: [{ name: 'Name', type: 'text' }, { name: 'Status', type: 'select', options: ['To do', 'Doing', 'Done'] }, { name: 'Date', type: 'date' }],
        rows: [['', '', '']],
        view: { filter: null, sort: [], group: [] },
        extra: {},
    };
    return serialize(db).join('\n');
}

// ---------------------------------------------------------------------------
// Edits

const colIndex = (db, name) => db.columns.findIndex((c) => c.name === name);

/** The value a cell keeps when its column changes type. */
function convert(value, from, to) {
    if (from === to) return value;
    if (to === 'checkbox') return isChecked(value) || (from !== 'checkbox' && /^(x|yes|y|true|1|done)$/i.test(value)) ? '[x]' : '[ ]';
    if (from === 'checkbox') return to === 'text' || to === 'select' ? (isChecked(value) ? 'Yes' : '') : '';
    if (to === 'number') return NUMBER_RE.test(value) ? value : '';
    if (to === 'date') return DATE_RE.test(value) ? value : '';
    return value;
}

/** Renames column references in a filter tree; drops conditions on `from` when `to` is null. */
function renameInFilter(f, from, to) {
    if (!f) return null;
    const key = f.and ? 'and' : 'or';
    const items = [];
    for (const c of f[key]) {
        if (c.and || c.or) {
            const sub = renameInFilter(c, from, to);
            if (sub) items.push(sub);
        } else if (c.col !== from) items.push(c);
        else if (to !== null) items.push({ ...c, col: to });
    }
    return { [key]: items };
}

function renameInView(view, from, to) {
    view.filter = renameInFilter(view.filter, from, to);
    view.sort = view.sort.flatMap((s) => (s.col !== from ? [s] : to === null ? [] : [{ ...s, col: to }]));
    view.group = view.group.flatMap((g) => (g !== from ? [g] : to === null ? [] : [to]));
}

/** A free column name based on `name`. */
function freeName(db, name) {
    const base = name.trim() || 'Column';
    let out = base;
    for (let n = 2; colIndex(db, out) >= 0; ++n) out = `${base} ${n}`;
    return out;
}

/**
 * Applies an operation to the database block containing `op.line` and returns
 * the new body, or null when it does not apply. Rows are numbered in file order.
 *
 *   {type: 'cell', line, row, col, value}
 *   {type: 'addRow', line, values?: {col: value}}      (at the end)
 *   {type: 'deleteRow', line, row}
 *   {type: 'moveRow', line, row, to}
 *   {type: 'addColumn', line, name, colType, options?}  (at the end; a taken name gets a number)
 *   {type: 'deleteColumn', line, col}
 *   {type: 'renameColumn', line, col, name}             (the view follows)
 *   {type: 'moveColumn', line, col, to}
 *   {type: 'columnType', line, col, colType, options?}  (values are converted)
 *   {type: 'options', line, col, options}               (a select column's choices, in order)
 *   {type: 'columnWidths', line, widths: {col: pixels}} (0: as wide as its type is again)
 *   {type: 'view', line, view}                          ({filter, sort, group})
 */
export function apply(body, op) {
    return withLf(body, (b) => applyLf(b, op));
}

function applyLf(body, op) {
    const db = locate(body, op.line);
    if (!db) return null;
    const rowOk = (r) => Number.isInteger(r) && r >= 0 && r < db.rows.length;
    const ci = op.col === undefined ? -1 : colIndex(db, op.col);
    switch (op.type) {
    case 'cell':
        if (!rowOk(op.row) || ci < 0) return null;
        db.rows[op.row][ci] = normalizeCell(db.columns[ci].type, op.value);
        break;
    case 'addRow':
        db.rows.push(db.columns.map((c) => normalizeCell(c.type, Object.hasOwn(op.values ?? {}, c.name) ? op.values[c.name] ?? '' : '')));
        break;
    case 'insertRow':
        // An empty row above row N, or below it.
        if (!rowOk(op.row)) return null;
        db.rows.splice(op.row + (op.below ? 1 : 0), 0, db.columns.map((c) => normalizeCell(c.type, '')));
        break;
    case 'duplicateRow':
        if (!rowOk(op.row)) return null;
        db.rows.splice(op.row + 1, 0, [...db.rows[op.row]]);
        break;
    case 'deleteRow':
        if (!rowOk(op.row)) return null;
        db.rows.splice(op.row, 1);
        break;
    case 'moveRow': {
        if (!rowOk(op.row) || !rowOk(op.to)) return null;
        const [r] = db.rows.splice(op.row, 1);
        db.rows.splice(op.to, 0, r);
        break;
    }
    case 'addColumn': {
        const type = TYPES.includes(op.colType) ? op.colType : 'text';
        const col = { name: freeName(db, op.name ?? ''), type };
        if (type === 'select') col.options = (op.options ?? []).map(String);
        db.columns.push(col);
        for (const r of db.rows) r.push(normalizeCell(type, ''));
        break;
    }
    case 'deleteColumn':
        if (ci < 0 || db.columns.length === 1) return null;
        db.columns.splice(ci, 1);
        for (const r of db.rows) r.splice(ci, 1);
        renameInView(db.view, op.col, null);
        break;
    case 'renameColumn': {
        const name = (op.name ?? '').replace(/\s+/g, ' ').trim();
        if (ci < 0 || !name || (name !== op.col && colIndex(db, name) >= 0)) return null;
        db.columns[ci].name = name;
        renameInView(db.view, op.col, name);
        break;
    }
    case 'moveColumn': {
        if (ci < 0 || !(op.to >= 0 && op.to < db.columns.length)) return null;
        const [c] = db.columns.splice(ci, 1);
        db.columns.splice(op.to, 0, c);
        for (const r of db.rows) {
            const [v] = r.splice(ci, 1);
            r.splice(op.to, 0, v);
        }
        break;
    }
    case 'columnType': {
        if (ci < 0 || !TYPES.includes(op.colType)) return null;
        const col = db.columns[ci];
        const from = col.type;
        for (const r of db.rows) r[ci] = convert(r[ci], from, op.colType);
        col.type = op.colType;
        if (op.colType === 'select') {
            // Choices: those given, else the values in use (in order of appearance).
            const opts = op.options ? op.options.map(String) : [];
            if (!op.options) for (const r of db.rows) if (r[ci] && !opts.includes(r[ci])) opts.push(r[ci]);
            col.options = opts;
        } else delete col.options;
        // Conditions that no longer fit the type go.
        db.view.filter = dropBadConditions(db.view.filter, col.name, op.colType);
        break;
    }
    case 'options':
        if (ci < 0 || db.columns[ci].type !== 'select' || !Array.isArray(op.options)) return null;
        db.columns[ci].options = [...new Set(op.options.map((o) => String(o).trim()).filter(Boolean))];
        break;
    case 'columnWidths': {
        const known = Object.keys(op.widths ?? {}).filter((name) => colIndex(db, name) >= 0);
        if (!known.length) return null;
        for (const name of known) {
            const width = cleanWidth(op.widths[name]);
            const col = db.columns[colIndex(db, name)];
            if (width) col.width = width;
            else delete col.width;
        }
        break;
    }
    case 'view':
        db.view = cleanView(op.view);
        for (const name of viewColumns(db.view)) if (colIndex(db, name) < 0) renameInView(db.view, name, null);
        break;
    default:
        return null;
    }
    return replaceBlock(body, db);
}

function dropBadConditions(f, col, type) {
    if (!f) return null;
    const key = f.and ? 'and' : 'or';
    return { [key]: f[key].flatMap((c) => (c.and || c.or ? [dropBadConditions(c, col, type)] : c.col === col && !OPS[type].includes(c.op) ? [] : [c])) };
}

function viewColumns(view) {
    const out = new Set([...view.sort.map((s) => s.col), ...view.group]);
    const walk = (f) => f && (f.and ?? f.or).forEach((c) => (c.and || c.or ? walk(c) : out.add(c.col)));
    walk(view.filter);
    return out;
}

// ---------------------------------------------------------------------------
// The view: filter, sort, group

const isEmptyValue = (type, v) => (type === 'checkbox' ? false : type === 'number' ? !NUMBER_RE.test(v) : type === 'date' ? !DATE_RE.test(v) : v === '');
const lower = (s) => s.toLowerCase();

function test(db, row, cond) {
    const k = colIndex(db, cond.col);
    if (k < 0) return true; // a condition on a missing column does not filter
    const { type } = db.columns[k];
    const v = row[k];
    const want = cond.value ?? '';
    if (cond.op === 'empty') return isEmptyValue(type, v);
    if (cond.op === 'not_empty') return !isEmptyValue(type, v);
    switch (type) {
    case 'checkbox':
        return cond.op === 'is' ? isChecked(v) === isChecked(want) : true;
    case 'number': {
        if (!NUMBER_RE.test(want)) return true; // an unfinished condition
        if (isEmptyValue(type, v)) return cond.op === 'ne';
        const a = Number(v);
        const b = Number(want);
        return { eq: a === b, ne: a !== b, lt: a < b, lte: a <= b, gt: a > b, gte: a >= b }[cond.op] ?? true;
    }
    case 'date': {
        if (!DATE_RE.test(want)) return true;
        if (isEmptyValue(type, v)) return false;
        return { is: v === want, before: v < want, after: v > want, on_or_before: v <= want, on_or_after: v >= want }[cond.op] ?? true;
    }
    case 'select':
        return { is: v === want, is_not: v !== want }[cond.op] ?? true;
    default:
        if (cond.op === 'contains') return lower(v).includes(lower(want));
        if (cond.op === 'not_contains') return !lower(v).includes(lower(want));
        if (cond.op === 'is') return lower(v) === lower(want);
        if (cond.op === 'is_not') return lower(v) !== lower(want);
        return true;
    }
}

/** Whether a row passes a filter tree ({and: [...]} or {or: [...]}, nested). */
export function matches(db, row, f) {
    if (!f) return true;
    const items = f.and ?? f.or;
    if (!items.length) return true;
    const one = (c) => (c.and || c.or ? matches(db, row, c) : test(db, row, c));
    return f.and ? items.every(one) : items.some(one);
}

/** Compares two values of a column; empty values sort last (whatever the direction). */
function compareValues(col, a, b) {
    if (col.type === 'checkbox') return Number(isChecked(a)) - Number(isChecked(b));
    if (col.type === 'number') return Number(a) - Number(b);
    if (col.type === 'select') {
        const ia = col.options.indexOf(a);
        const ib = col.options.indexOf(b);
        if (ia >= 0 || ib >= 0) return (ia < 0 ? Infinity : ia) - (ib < 0 ? Infinity : ib) || 0;
    }
    const la = lower(a);
    const lb = lower(b);
    return la < lb ? -1 : la > lb ? 1 : a < b ? -1 : a > b ? 1 : 0;
}

function cmpEmptyLast(col, a, b, dir) {
    const ea = isEmptyValue(col.type, a);
    const eb = isEmptyValue(col.type, b);
    if (ea || eb) return ea === eb ? 0 : ea ? 1 : -1;
    const c = compareValues(col, a, b);
    return dir === 'desc' ? -c : c;
}

/** A group's key: the value as written (checkboxes as "[x]"/"[ ]", empty as ""). */
function groupKey(col, v) {
    return isEmptyValue(col.type, v) ? '' : v;
}

/**
 * Runs the view: row numbers (in file order) that pass the filter, sorted, and
 * grouped level by level. Returns {rows: [...]} without groups, else
 * {groups: [{col, value, count, rows | groups}]}. Groups are ordered like a
 * sort on their column (select columns by their choices), empty last.
 */
export function query(db, view = db.view) {
    let rows = db.rows.map((_, i) => i).filter((i) => matches(db, db.rows[i], view.filter));
    const sorts = view.sort.map((s) => ({ ...s, k: colIndex(db, s.col) })).filter((s) => s.k >= 0);
    rows.sort((a, b) => {
        for (const s of sorts) {
            const c = cmpEmptyLast(db.columns[s.k], db.rows[a][s.k], db.rows[b][s.k], s.dir);
            if (c) return c;
        }
        return a - b;
    });
    const levels = view.group.map((g) => colIndex(db, g)).filter((k) => k >= 0);
    const group = (list, depth) => {
        if (depth >= levels.length) return { rows: list };
        const k = levels[depth];
        const col = db.columns[k];
        const keys = [];
        const by = new Map();
        for (const i of list) {
            const key = groupKey(col, db.rows[i][k]);
            if (!by.has(key)) {
                by.set(key, []);
                keys.push(key);
            }
            by.get(key).push(i);
        }
        keys.sort((a, b) => cmpEmptyLast(col, a, b, 'asc'));
        return {
            groups: keys.map((key) => ({ col: col.name, value: key, count: by.get(key).length, ...group(by.get(key), depth + 1) })),
        };
    };
    return group(rows, 0);
}
