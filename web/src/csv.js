// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// CSV files as Markdown tables and database blocks (docs/attachments.md, "CSV
// files"). The desktop does the same (src/csv.cpp), checked against the same
// cases (src/autotests/data/csv.json).

import * as Database from './database.js';

/** More does not fit a note: every edit of it would take long. */
export const MAX_ROWS = 2000;
export const MAX_COLUMNS = 200;
export const MAX_CELLS = 40000;
export const MAX_BYTES = 8 * 1024 * 1024;

export const isCsvName = (name) => /\.(csv|tsv|tab)$/i.test(name);

/** The text of a file: UTF-8, UTF-16 with its mark, or else Windows-1252 (Excel's). */
export function decode(bytes) {
    if (bytes[0] === 0xff && bytes[1] === 0xfe) return new TextDecoder('utf-16le').decode(bytes);
    if (bytes[0] === 0xfe && bytes[1] === 0xff) return new TextDecoder('utf-16be').decode(bytes);
    try {
        return new TextDecoder('utf-8', { fatal: true }).decode(bytes);
    } catch {
        return new TextDecoder('windows-1252').decode(bytes);
    }
}

/**
 * The records of a text: [[field]], at most `most`. A field in quotes can hold
 * the delimiter, line ends and quotes (""). A quote that is not closed is text.
 */
function records(text, delimiter, most = Infinity) {
    const out = [];
    const lastQuote = text.lastIndexOf('"');
    let row = [];
    let at = 0;
    const atEnd = () => at >= text.length || text[at] === '\n' || text[at] === '\r' || text[at] === delimiter;
    while (at < text.length && out.length < most) {
        let value = '';
        if (text[at] === '"' && at < lastQuote) {
            let from = at + 1;
            let close = text.indexOf('"', from);
            let quoted = '';
            while (close >= 0 && text[close + 1] === '"') {
                quoted += text.slice(from, close + 1);
                from = close + 2;
                close = text.indexOf('"', from);
            }
            if (close >= 0) {
                value = quoted + text.slice(from, close);
                at = close + 1;
            }
        }
        const from = at;
        while (!atEnd()) at += 1;
        row.push(value + text.slice(from, at));
        if (at < text.length && text[at] === delimiter) {
            at += 1;
            if (at < text.length) continue;
            row.push('');
        }
        if (text[at] === '\r' && text[at + 1] === '\n') at += 1;
        at += 1;
        out.push(row);
        row = [];
    }
    return out;
}

/** What is between the values: the one that makes most of the first lines as wide as the first one ('' when nothing does). */
function delimiterOf(text, tabs) {
    let best = { delimiter: '', same: 0, width: 1 };
    for (const delimiter of tabs ? ['\t', ',', ';', '|'] : [',', ';', '\t', '|']) {
        const rows = records(text, delimiter, 30).filter((r) => r.length > 1 || r[0].trim());
        const width = rows[0]?.length ?? 0;
        if (width < 2) continue;
        const same = rows.filter((r) => r.length === width).length / rows.length;
        if (same > best.same || (same === best.same && width > best.width)) best = { delimiter, same, width };
    }
    return best.delimiter;
}

/** One line, as a cell of a table is. */
const clean = (v) => v.replaceAll('\0', '').split(/[\t\n\v\f\r\u0085\u2028\u2029]+/).map((part) => part.trim()).filter(Boolean).join(' ');

const isDay = (y, m, d) => m >= 1 && m <= 12 && d >= 1 && d <= new Date(Date.UTC(y, m, 0)).getUTCDate();
const MONTHS = ['january', 'february', 'march', 'april', 'may', 'june', 'july', 'august', 'september', 'october', 'november', 'december'];
const monthOf = (word) => {
    const w = word.toLowerCase();
    return MONTHS.findIndex((m) => m === w || m.slice(0, 3) === w || (w === 'sept' && m === 'september')) + 1;
};

/** The values as dates (YYYY-MM-DD), or null. "3/4/2026" is one only if another value tells whether the day or the month is first. */
function dates(values) {
    const slashed = values.map((v) => /^(\d{1,2})([/-])(\d{1,2})\2(\d{4})$/.exec(v)).filter(Boolean);
    const dayFirst = slashed.some((m) => Number(m[1]) > 12);
    const monthFirst = slashed.some((m) => Number(m[3]) > 12);
    if (slashed.length && dayFirst === monthFirst) return null;
    const out = [];
    for (const v of values) {
        let m;
        let y;
        let mo;
        let d;
        if ((m = /^(\d{4})([-/.])(\d{1,2})\2(\d{1,2})(?:[T ]00:00(?::00(?:\.0+)?)?Z?)?$/.exec(v))) [y, mo, d] = [m[1], m[3], m[4]];
        else if ((m = /^(\d{1,2})\.(\d{1,2})\.(\d{4})$/.exec(v))) [d, mo, y] = [m[1], m[2], m[3]];
        else if ((m = /^(\d{1,2})[/-](\d{1,2})[/-](\d{4})$/.exec(v))) [d, mo, y] = dayFirst ? [m[1], m[2], m[3]] : [m[2], m[1], m[3]];
        else if ((m = /^(\d{1,2})[ -]([A-Za-z]{3,9})\.?,?[ -](\d{4})$/.exec(v))) [d, mo, y] = [m[1], monthOf(m[2]), m[3]];
        else if ((m = /^([A-Za-z]{3,9})\.? (\d{1,2}),? (\d{4})$/.exec(v))) [mo, d, y] = [monthOf(m[1]), m[2], m[3]];
        else return null;
        [y, mo, d] = [Number(y), Number(mo), Number(d)];
        if (!isDay(y, mo, d)) return null;
        out.push(`${String(y).padStart(4, '0')}-${String(mo).padStart(2, '0')}-${String(d).padStart(2, '0')}`);
    }
    return out;
}

/**
 * The values as numbers ("1234.5"), or null. Not those that only look like
 * numbers: with zeros in front (007), more digits than a number keeps, or a
 * plus. `comma`: the file has ";" between values, as where 1,5 is a number.
 */
function numbers(values, comma) {
    const PLAIN = /^-?(?:0|[1-9]\d{0,14})(?:\.\d+)?(?:[eE][+-]?\d{1,3})?$/;
    if (comma && values.some((v) => /^-?\d[\d.]*,\d+$/.test(v))) {
        return values.every((v) => /^-?(?:0|[1-9]\d{0,14}|[1-9]\d{0,2}(?:\.\d{3})+)(?:,\d+)?$/.test(v)) ? values.map((v) => v.replaceAll('.', '').replace(',', '.')) : null;
    }
    // (1.234 is a thousand and more there, or not.)
    if (comma && values.some((v) => /\.\d{3}$/.test(v)) && values.every((v) => /^-?[1-9]\d{0,2}(?:\.\d{3})*$/.test(v))) return null;
    if (!values.every((v) => PLAIN.test(v) || /^-?[1-9]\d{0,2}(?:,\d{3})+(?:\.\d+)?$/.test(v))) return null;
    return values.map((v) => v.replaceAll(',', ''));
}

const CHECKED = new Set(['true', 'yes', '[x]', 'x', '✓', '✔', '☑']);
const UNCHECKED = new Set(['false', 'no', '[ ]', '[]', '☐']);
const MARKS = new Set(['x', '✓', '✔', '[x]', '☑']);

/** The values of a column ('' for empty ones) as ticks, or null: yes and no, or a mark in some and nothing in the others. */
function ticks(values) {
    const low = values.map((v) => v.toLowerCase());
    const filled = low.filter(Boolean);
    const all = filled.length === low.length && low.every((v) => CHECKED.has(v) || UNCHECKED.has(v)) && low.some((v) => UNCHECKED.has(v) || v === 'true' || v === 'yes');
    const marks = filled.length < low.length && filled.every((v) => MARKS.has(v));
    return all || marks ? low.map((v) => (CHECKED.has(v) ? '[x]' : '[ ]')) : null;
}

/** What a column is: {type, values, options?}. */
function columnOf(values, comma) {
    const filled = values.filter(Boolean);
    const put = (made) => {
        let k = 0;
        return values.map((v) => (v ? made[k++] : ''));
    };
    if (!filled.length) return { type: 'text', values };
    const ticked = ticks(values);
    if (ticked) return { type: 'checkbox', values: ticked };
    const numeric = numbers(filled, comma);
    if (numeric) return { type: 'number', values: put(numeric) };
    const dated = dates(filled);
    if (dated) return { type: 'date', values: put(dated) };
    // The same few words again and again.
    const options = [...new Set(filled)];
    if (filled.length >= 4 && options.length <= 12 && options.length * 2 <= filled.length && options.every((o) => o.length <= 40)) return { type: 'select', values, options };
    return { type: 'text', values };
}

/**
 * {header, rows, comma} of a CSV text: as many cells in each row, without empty
 * rows and columns. The first line is the header, unless it has only numbers,
 * dates and ticks (then `header` is null).
 */
export function read(text, name = '') {
    let t = text.replace(/^\uFEFF/, '');
    const sep = /^sep=([^\r\n])\r?\n/i.exec(t); // (Excel's)
    if (sep) t = t.slice(sep[0].length);
    const delimiter = sep ? sep[1] : delimiterOf(t, /\.(tsv|tab)$/i.test(name));
    let rows = records(t, delimiter).map((r) => r.map(clean)).filter((r) => r.some(Boolean));
    const width = rows.reduce((n, r) => Math.max(n, r.length), 0);
    const used = Array.from({ length: width }, (_, k) => k).filter((k) => rows.some((r) => r[k]));
    rows = rows.map((r) => used.map((k) => r[k] ?? ''));
    const comma = delimiter === ';';
    const isData = (v) => !v || Boolean(numbers([v], comma) ?? dates([v]) ?? (['true', 'false'].includes(v.toLowerCase()) || null));
    const header = rows.length > 1 && rows[0].every(isData) ? null : rows.shift() ?? null;
    return { header, rows, comma };
}

/** Text that a table shows as it is: what Markdown would take for markup is escaped. */
function literal(v) {
    const pair = (c) => v.indexOf(c) !== v.lastIndexOf(c); // (one of them alone is no markup)
    const [strikes, formulas] = [pair('~'), pair('$')];
    return v.replace(/\\(?=[!-/:-@[-`{-~])|[*`[\]|~$]|<(?=[A-Za-z/!?])|(?<![\p{L}\p{N}])_|_(?![\p{L}\p{N}])/gu, (c) => ((c === '~' && !strikes) || (c === '$' && !formulas) ? c : `\\${c}`));
}

/** Throws with a message for the user when it cannot be done. Returns {markdown, rows, columns}. */
export function convert(bytes, name, kind) {
    if (bytes.length > MAX_BYTES) throw new Error(`“${name}” is too large to be put in a note.`);
    const { header, rows, comma } = read(decode(bytes), name);
    const columns = header?.length ?? rows[0]?.length ?? 0;
    if (!columns) throw new Error(`“${name}” is empty.`);
    if (columns > MAX_COLUMNS) throw new Error(`“${name}” has ${columns} columns, which is more than a note can hold (${MAX_COLUMNS}).`);
    if (rows.length > MAX_ROWS || rows.length * columns > MAX_CELLS) throw new Error(`“${name}” has ${rows.length} rows, which is more than a note can hold (${Math.min(MAX_ROWS, Math.floor(MAX_CELLS / columns))} with ${columns} columns).`);
    const made = Array.from({ length: columns }, (_, k) => columnOf(rows.map((r) => r[k]), comma));
    if (kind === 'database') {
        const taken = new Set();
        const named = made.map((c, k) => {
            const base = header?.[k] || `Column ${k + 1}`;
            let unique = base;
            for (let n = 2; taken.has(unique); ++n) unique = `${base} ${n}`;
            taken.add(unique);
            return { name: unique, type: c.type, ...(c.options ? { options: c.options } : {}) };
        });
        const db = { start: 0, end: 0, columns: named, rows: rows.map((_, n) => made.map((c) => c.values[n])), view: { filter: null, sort: [], group: [] }, extra: {} };
        return { markdown: Database.serialize(db).join('\n'), rows: rows.length, columns };
    }
    const line = (cells) => `| ${cells.map(literal).join(' | ')} |`;
    return {
        markdown: [line(header ?? made.map((_, k) => `Column ${k + 1}`)), `| ${made.map((c) => (c.type === 'number' ? '---:' : '---')).join(' | ')} |`, ...rows.map(line)].join('\n'),
        rows: rows.length,
        columns,
    };
}
