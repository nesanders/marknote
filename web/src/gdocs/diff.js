// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Text diff and three-way merge for the Google Docs sync (docs/gdocs.md).

/**
 * The edits turning a into b, as hunks {from, to, text}: replace a[from, to)
 * with text. Ascending, not touching. Myers' O(ND) diff after trimming the
 * common prefix and suffix; by UTF-16 unit, or by word (`words`: runs of
 * letters/digits, of spaces, and single other characters) so that merges
 * never splice parts of words.
 */
export function diff(a, b, { words = false } = {}) {
    const split = (s) => (words ? tokens(s) : s.split(''));
    const ta = split(a);
    const tb = split(b);
    const offA = offsets(ta);
    let far = false;
    const hunks = myers(ta, tb, () => (far = true));
    if (!far) return hunks.map((h) => ({ from: offA[h.from], to: offA[h.to], text: tb.slice(h.bFrom, h.bTo).join('') }));
    // Very different texts: by lines first, then inside each run of changed lines.
    const la = lines(a);
    const lb = lines(b);
    const offL = offsets(la);
    return myers(la, lb).flatMap((l) => {
        const fa = split(la.slice(l.from, l.to).join(''));
        const fb = split(lb.slice(l.bFrom, l.bTo).join(''));
        const offF = offsets(fa);
        return myers(fa, fb).map((h) => ({ from: offL[l.from] + offF[h.from], to: offL[l.from] + offF[h.to], text: fb.slice(h.bFrom, h.bTo).join('') }));
    });
}

const TOKEN = /[\p{L}\p{N}_]+|[ \t]+|[\s\S]/gu;
const tokens = (s) => s.match(TOKEN) ?? [];
const lines = (s) => s.match(/[^\n]*\n|[^\n]+$/g) ?? [];
function offsets(t) {
    const o = [0];
    for (const x of t) o.push(o[o.length - 1] + x.length);
    return o;
}

// More edits than this: too far apart to compare token by token (the trace grows with their square).
const MAX_EDITS = 3000;

/** Myers on arrays: hunks {from, to, bFrom, bTo} in token indices. tooFar is called when it gives up: one hunk for everything between the common ends. */
export function myers(A0, B0, tooFar = () => {}) {
    let pre = 0;
    while (pre < A0.length && pre < B0.length && A0[pre] === B0[pre]) ++pre;
    let suf = 0;
    while (suf < A0.length - pre && suf < B0.length - pre && A0[A0.length - 1 - suf] === B0[B0.length - 1 - suf]) ++suf;
    const A = A0.slice(pre, A0.length - suf);
    const B = B0.slice(pre, B0.length - suf);
    if (!A.length && !B.length) return [];
    const whole = [{ from: pre, to: pre + A.length, bFrom: pre, bTo: pre + B.length }];
    if (!A.length || !B.length) return whole;
    const n = A.length;
    const m = B.length;
    const max = n + m;
    const v = new Int32Array(2 * max + 2);
    const trace = [];
    let found = false;
    for (let d = 0; d <= max && !found; ++d) {
        if (d > MAX_EDITS) {
            tooFar();
            return whole;
        }
        // Only the diagonals step d reads: k from -d-1 to d+1.
        trace.push(v.slice(Math.max(0, max - d - 1), max + d + 2));
        for (let k = -d; k <= d; k += 2) {
            let x = k === -d || (k !== d && v[max + k - 1] < v[max + k + 1]) ? v[max + k + 1] : v[max + k - 1] + 1;
            let y = x - k;
            while (x < n && y < m && A[x] === B[y]) {
                ++x;
                ++y;
            }
            v[max + k] = x;
            if (x >= n && y >= m) {
                found = true;
                break;
            }
        }
    }
    const ops = [];
    let x = n;
    let y = m;
    for (let d = trace.length - 1; d > 0; --d) {
        const vv = trace[d];
        const mid = max - Math.max(0, max - d - 1);
        const k = x - y;
        const prevK = k === -d || (k !== d && vv[mid + k - 1] < vv[mid + k + 1]) ? k + 1 : k - 1;
        const px = vv[mid + prevK];
        const py = px - prevK;
        while (x > px && y > py) {
            ops.push('e');
            --x;
            --y;
        }
        if (x === px) {
            ops.push('i');
            --y;
        } else {
            ops.push('d');
            --x;
        }
    }
    while (x > 0 && y > 0) {
        ops.push('e');
        --x;
        --y;
    }
    ops.reverse();
    const hunks = [];
    let ai = pre;
    let bi = pre;
    let cur = null;
    for (const op of ops) {
        if (op === 'e') {
            if (cur) hunks.push(cur);
            cur = null;
            ++ai;
            ++bi;
            continue;
        }
        if (!cur) cur = { from: ai, to: ai, bFrom: bi, bTo: bi };
        if (op === 'd') cur.to = ++ai;
        else cur.bTo = ++bi;
    }
    if (cur) hunks.push(cur);
    return hunks;
}

/** Applies ascending, non-overlapping hunks to a. */
export function patch(a, hunks) {
    let out = '';
    let at = 0;
    for (const h of hunks) {
        out += a.slice(at, h.from) + h.text;
        at = h.to;
    }
    return out + a.slice(at);
}

/** Whether two hunks of the same base clash: they share a base character, or one inserts strictly inside the other. */
function clash(h, g) {
    if (h.from < g.to && g.from < h.to) return true;
    if (h.from === h.to && g.from < h.from && h.from < g.to) return true;
    if (g.from === g.to && h.from < g.from && g.from < h.to) return true;
    return false;
}

// The same edit on both sides; spaces and line breaks aside (a suggestion with a
// line break the note could not show, accepted on both sides, has a space there).
const squash = (t) => t.replace(/\s+/g, ' ').trim();
const same = (h, g) => h.from === g.from && h.to === g.to && (h.text === g.text || (Boolean(squash(h.text)) && squash(h.text) === squash(g.text)));
/** Whether h (theirs) is the start of g (ours): our own text, sent by a sync whose result was lost, typed on since. */
const begins = (g, h) => g.from === h.from && g.to === h.to && Boolean(squash(h.text)) && squash(g.text).startsWith(squash(h.text));

/**
 * Three-way merge: the hunks of theirs (base → theirs) to apply to ours,
 * in ours' coordinates, ascending. Their hunks that clash with one of ours
 * are dropped (ours wins), and those ours already has are skipped. Insertions
 * at the same point keep theirs first. onClash is called for each one dropped.
 */
export function theirsOnto(base, ours, theirs, onClash = () => {}) {
    const mine = diff(base, ours, { words: true });
    const yours = diff(base, theirs, { words: true });
    const out = [];
    for (const h of yours) {
        if (mine.some((g) => same(g, h) || begins(g, h))) continue;
        if (mine.some((g) => clash(g, h))) {
            onClash(h);
            continue;
        }
        // Shift by our hunks before it (an insertion of ours at the same point goes after theirs).
        let shift = 0;
        for (const g of mine) {
            const before = g.to < h.from || (g.to === h.from && (g.from < h.from || (g.from === g.to && h.from !== h.to)));
            if (before) shift += g.text.length - (g.to - g.from);
        }
        out.push({ from: h.from + shift, to: h.to + shift, text: h.text });
    }
    return out;
}
