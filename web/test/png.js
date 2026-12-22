// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { deflateSync, crc32 } from 'node:zlib';

/** A checkered PNG file of w by h pixels in one colour ([r, g, b]). */
export function png(w, h, colour = [40, 120, 220]) {
    const chunk = (type, data) => {
        const body = Buffer.concat([Buffer.from(type), data]);
        const out = Buffer.alloc(body.length + 8);
        out.writeUInt32BE(data.length, 0);
        body.copy(out, 4);
        out.writeUInt32BE(crc32(body), body.length + 4);
        return out;
    };
    const head = Buffer.alloc(13);
    head.writeUInt32BE(w, 0);
    head.writeUInt32BE(h, 4);
    head[8] = 8; // bits
    head[9] = 2; // RGB
    const rows = Buffer.alloc((w * 3 + 1) * h);
    for (let y = 0; y < h; ++y) {
        for (let x = 0; x < w; ++x) for (let c = 0; c < 3; ++c) rows[y * (w * 3 + 1) + 1 + x * 3 + c] = colour[c] * (((x >> 4) + (y >> 4)) & 1 ? 1 : 0.6);
    }
    return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', head), chunk('IDAT', deflateSync(rows)), chunk('IEND', Buffer.alloc(0))]);
}
