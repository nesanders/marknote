// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// What of MathJax goes into mathjax_bundle.js (see README.md and
// update-mathjax.sh): TeX in, one self-contained SVG and its size out.

import { mathjax } from 'mathjax-full/js/mathjax.js';
import { TeX } from 'mathjax-full/js/input/tex.js';
import { SVG } from 'mathjax-full/js/output/svg.js';
import { liteAdaptor } from 'mathjax-full/js/adaptors/liteAdaptor.js';
import { RegisterHTMLHandler } from 'mathjax-full/js/handlers/html.js';
import 'mathjax-full/js/input/tex/base/BaseConfiguration.js';
import 'mathjax-full/js/input/tex/ams/AmsConfiguration.js';
import 'mathjax-full/js/input/tex/newcommand/NewcommandConfiguration.js';
import 'mathjax-full/js/input/tex/boldsymbol/BoldsymbolConfiguration.js';
import 'mathjax-full/js/input/tex/braket/BraketConfiguration.js';
import 'mathjax-full/js/input/tex/cancel/CancelConfiguration.js';
import 'mathjax-full/js/input/tex/color/ColorConfiguration.js';
import 'mathjax-full/js/input/tex/mhchem/MhchemConfiguration.js';
const adaptor = liteAdaptor();
RegisterHTMLHandler(adaptor);
const packages = ['base', 'ams', 'newcommand', 'boldsymbol', 'braket', 'cancel', 'color', 'mhchem'];
/** The smallest and largest coordinates of a glyph's outline (the fonts only use M, L, H, V, Q, T and Z, absolute). */
function bounds(d) {
    const xs = [];
    const ys = [];
    for (const part of d.match(/[MLHVQTZ][^MLHVQTZ]*/g) ?? []) {
        const cmd = part[0];
        const n = (part.match(/-?\d+(?:\.\d+)?/g) ?? []).map(Number);
        if (cmd === 'H') xs.push(...n);
        else if (cmd === 'V') ys.push(...n);
        else n.forEach((v, i) => (i % 2 ? ys : xs).push(v));
    }
    return [Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)];
}

/**
 * The straight middle of a tall brace or a long arrow is a glyph stretched to
 * more than its length, and cut off by an <svg> around it. Qt draws no <svg>
 * in another: here it is stretched to just the length it should have.
 */
function unnest(node) {
    for (const child of [...adaptor.childNodes(node)]) {
        if (adaptor.kind(child) === 'path' && !adaptor.getAttribute(child, 'd')) { // a space
            adaptor.remove(child);
            continue;
        }
        if (adaptor.kind(child) !== 'svg') {
            if (adaptor.kind(child) !== '#text') unnest(child);
            continue;
        }
        const num = (name) => parseFloat(adaptor.getAttribute(child, name) ?? '0');
        const [vx, vy, vw, vh] = adaptor.getAttribute(child, 'viewBox').split(' ').map(Number);
        const glyph = adaptor.lastChild(child);
        const path = glyph && (adaptor.kind(glyph) === 'path' ? glyph : adaptor.tags(glyph, 'path')[0]);
        if (!path) continue;
        const [x0, y0, x1, y1] = bounds(adaptor.getAttribute(path, 'd'));
        const upright = /^scale\(1,/.test(adaptor.getAttribute(glyph, 'transform') ?? '');
        adaptor.setAttribute(path, 'transform', upright
            ? `translate(${num('x') - vx},${num('y')}) scale(1,${vh / (y1 - y0)}) translate(0,${-y0})`
            : `translate(${num('x')},${num('y') - vy}) scale(${vw / (x1 - x0)},1) translate(${-x0},0)`);
        adaptor.replace(path, child);
    }
}

globalThis.renderMath = (source, display) => {
    // (A document each: macros and equation numbers of one formula are not another's.)
    const doc = mathjax.document('', { InputJax: new TeX({ packages, formatError: (jax, err) => { throw err; } }), OutputJax: new SVG({ fontCache: 'none' }) });
    const svg = adaptor.firstChild(doc.convert(source, { display, em: 16, ex: 8, containerWidth: 1e6 }));
    const px = (name) => parseFloat(adaptor.getAttribute(svg, name)) * 8 / 16; // ex → em
    const align = /vertical-align:\s*(-?[\d.]+)ex/.exec(adaptor.getAttribute(svg, 'style') ?? '');
    const out = { width: px('width'), height: px('height'), depth: align ? -parseFloat(align[1]) / 2 : 0 };
    adaptor.removeAttribute(svg, 'width'); adaptor.removeAttribute(svg, 'height'); adaptor.removeAttribute(svg, 'style'); adaptor.removeAttribute(svg, 'role'); adaptor.removeAttribute(svg, 'focusable');
    unnest(svg);
    out.svg = adaptor.outerHTML(svg);
    return out;
};
