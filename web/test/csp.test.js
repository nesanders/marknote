// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, readdirSync, statSync } from 'node:fs';
import { join } from 'node:path';

// Every Google API host the app calls must be allowed by the page's
// Content-Security-Policy (connect-src), or the browser blocks the request.
test('connect-src allows every API host the app uses', () => {
    const html = readFileSync(new URL('../public/index.html', import.meta.url), 'utf8');
    const csp = /connect-src ([^;"]+)/.exec(html)[1].split(/\s+/);
    const hosts = new Set();
    const walk = (dir) => {
        for (const f of readdirSync(dir)) {
            const p = join(dir, f);
            if (statSync(p).isDirectory()) walk(p);
            else if (/\.(js|jsx)$/.test(f) && !/fake/.test(f)) {
                for (const m of readFileSync(p, 'utf8').matchAll(/https:\/\/([a-z0-9.-]+\.googleapis\.com)/g)) hosts.add(`https://${m[1]}`);
            }
        }
    };
    walk(new URL('../src', import.meta.url).pathname);
    assert.ok(hosts.has('https://docs.googleapis.com'));
    for (const h of hosts) assert.ok(csp.includes(h), `${h} missing from connect-src`);
});
