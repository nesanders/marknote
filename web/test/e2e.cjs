// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Browser test of the built app (needs Playwright + Chromium):
//   npm run build && node build.mjs --serve &   then   node test/e2e.cjs [screenshot dir]
//
// 1. Demo mode on desktop and phone sizes.
// 2. Real mode: setup link, Google sign-in redirect (intercepted), and the
//    Drive client against a fake googleapis.com served from this test.

const { chromium, devices } = require('playwright');
const assert = require('node:assert/strict');
const path = require('node:path');

const BASE = process.env.MARKNOTE_URL || 'http://localhost:8080/';
const SHOTS = process.argv[2] || '';
const CLIENT = '123456789012-testclientidonly.apps.googleusercontent.com';

async function noteRows(page, expected) {
    const titles = await page.locator('.tree .row:not(.folder) .row-title').allTextContents();
    assert.equal(titles.length, expected, `visible notes: ${JSON.stringify(titles)}`);
}

async function shot(page, name) {
    if (SHOTS) await page.screenshot({ path: path.join(SHOTS, name + '.png') });
}

let lastPage = null;

function watch(page, errors) {
    lastPage = page;
    page.on('pageerror', (e) => errors.push(String(e)));
    page.on('console', (m) => m.type() === 'error' && !/favicon|ERR_FAILED/.test(m.text()) && errors.push(m.text()));
    if (process.env.E2E_WARN) page.on('console', (m) => m.type() === 'warning' && console.log('WARN', m.text().slice(0, 300)));
}

/** A tiny Google Drive v3 + userinfo fake, enough for drive.js. */
function fakeGoogle() {
    let next = 1;
    const nodes = new Map([['root', { id: 'root', name: 'root', mimeType: 'application/vnd.google-apps.folder', parents: [] }]]);
    const add = (parent, name, mimeType, content, id = 'g' + next++) => {
        const now = new Date().toISOString();
        const n = { id, name, mimeType, parents: [parent], createdTime: now, modifiedTime: now, trashed: false };
        if (content !== undefined) {
            n.content = content;
            n.md5Checksum = require('node:crypto').createHash('md5').update(content).digest('hex');
        }
        nodes.set(id, n);
        return n;
    };
    const FOLDER = 'application/vnd.google-apps.folder';
    const root = add('root', 'Marknote', FOLDER);
    const nb = add(root.id, 'Work', FOLDER);
    add(nb.id, '.directory', 'text/plain', '[Desktop Entry]\nX-MarkNote-Color=#3a8a55\nX-Marknote-Emoji=💼\n');
    add(nb.id, 'Plan.md', 'text/markdown', '---\nid: 01ABC\ntags: [work]\n---\n\n# Plan\n\n- [ ] Ship the web app\n\n![chart](Plan_1.svg)\n');
    add(nb.id, 'Plan_1.svg', 'image/svg+xml', '<svg xmlns="http://www.w3.org/2000/svg" width="40" height="20"><rect width="40" height="20" fill="red"/></svg>');
    const view = ({ content, ...rest }) => rest;
    const requests = [];
    async function handle(route) {
        const req = route.request();
        const url = new URL(req.url());
        requests.push(`${req.method()} ${url.pathname}`);
        const auth = req.headers().authorization;
        if (auth !== 'Bearer test-token') return route.fulfill({ status: 401, body: '{}' });
        const json = (o, status = 200) => route.fulfill({ status, contentType: 'application/json', body: JSON.stringify(o) });
        const p = url.pathname;
        if (p === '/drive/v3/about') return json({ user: { emailAddress: 'me@example.com' } });
        if (p === '/drive/v3/files' && req.method() === 'GET') {
            const q = url.searchParams.get('q');
            const parent = /'([^']+)' in parents/.exec(q)[1];
            const name = /name = '([^']+)'/.exec(q)?.[1];
            const files = [...nodes.values()].filter((n) => !n.trashed && n.parents.includes(parent) && (!name || n.name === name) && (!q.includes('mimeType =') || n.mimeType === FOLDER));
            return json({ files: files.map(view) });
        }
        if (p === '/drive/v3/files/generateIds') return json({ ids: Array.from({ length: Number(url.searchParams.get('count')) }, () => 'g' + next++) });
        if (p === '/drive/v3/files' && req.method() === 'POST') {
            const body = JSON.parse(req.postData());
            return json(view(add(body.parents[0], body.name, body.mimeType)));
        }
        if (p === '/upload/drive/v3/files' && req.method() === 'POST') {
            const raw = req.postDataBuffer().toString('latin1');
            const parts = raw.split(/--marknote\d+/);
            const meta = JSON.parse(parts[1].split('\r\n\r\n')[1]);
            const content = parts[2].split('\r\n\r\n').slice(1).join('\r\n\r\n').replace(/\r\n$/, '');
            if (nodes.has(meta.id)) return json({ error: { message: 'A file already exists with the provided ID.' } }, 409);
            return json(view(add(meta.parents[0], meta.name, meta.mimeType, content, meta.id)));
        }
        let m = /^\/upload\/drive\/v3\/files\/([^/]+)$/.exec(p);
        if (m && req.method() === 'PATCH') {
            const n = nodes.get(m[1]);
            n.content = req.postDataBuffer().toString('utf8');
            n.md5Checksum = require('node:crypto').createHash('md5').update(n.content).digest('hex');
            n.modifiedTime = new Date().toISOString();
            return json(view(n));
        }
        m = /^\/drive\/v3\/files\/([^/]+)$/.exec(p);
        if (m) {
            const n = nodes.get(m[1]);
            if (!n) return json({ error: { message: 'File not found' } }, 404);
            if (req.method() === 'GET') {
                if (url.searchParams.get('alt') === 'media') return route.fulfill({ status: 200, contentType: n.mimeType, body: n.content });
                return json(view(n));
            }
            if (req.method() === 'PATCH') {
                Object.assign(n, JSON.parse(req.postData() || '{}'));
                const addP = url.searchParams.get('addParents');
                if (addP) n.parents = n.parents.filter((x) => x !== url.searchParams.get('removeParents')).concat(addP);
                return json(view(n));
            }
        }
        return json({ error: { message: `unhandled ${req.method()} ${p}` } }, 500);
    }
    return { nodes, handle, requests, byName: (name) => [...nodes.values()].find((n) => n.name === name && !n.trashed) };
}

/** Picks the note's mode (Editing, Suggesting, Viewing) from the header's dropdown. */
async function setMode(page, label) {
    const button = page.locator('.note-panel .mode-button');
    if ((await button.getAttribute('aria-label')) === `Mode: ${label}`) return;
    await button.click();
    await page.getByRole('menuitemradio', { name: new RegExp('^' + label) }).click();
    await page.waitForSelector(`.note-panel .mode-button[aria-label="Mode: ${label}"]`);
}

async function demoDesktop(browser, errors) {
    const page = await browser.newPage({ viewport: { width: 1360, height: 820 } });
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.getByRole('button', { name: /Projects/ }).click();
    await page.getByText('Marknote overhaul').click();
    await page.getByText('Design notes').click();
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered h1');
    assert.equal(await page.textContent('.note-title'), 'Design notes');
    assert.ok(await page.isVisible('.meta-strip >> text=design'));
    await shot(page, 'desktop-note');

    // Tick a checklist item; it is saved into the Markdown.
    const boxes = page.locator('.rendered input.task');
    assert.equal(await boxes.count(), 3);
    await boxes.nth(1).check();
    await page.waitForTimeout(400);
    await page.getByText('Feature list').click();
    await page.getByText('Design notes').click();
    await setMode(page, 'Viewing');
    assert.equal(await page.locator('.rendered input.task').nth(1).isChecked(), true);

    // Edit with the source editor; autosave.
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    await page.click('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.type('\nAdded from the browser test.');
    await page.waitForSelector('.save-status:text("Saved")', { timeout: 5000 });
    await shot(page, 'desktop-edit');
    await setMode(page, 'Viewing');
    assert.ok(await page.isVisible('.rendered >> text=Added from the browser test.'));

    // Tags dialog: add one, it shows in the strip and the sidebar.
    await page.getByRole('button', { name: /Edit/, exact: false }).filter({ hasText: 'Edit' }).last().click();
    await page.fill('input[placeholder="Add a tag"]', 'from-test');
    await page.keyboard.press('Enter');
    await page.getByRole('button', { name: 'Done' }).click();
    assert.ok(await page.isVisible('.meta-strip >> text=from-test'));
    assert.ok(await page.isVisible('.side-tags >> text=from-test'));

    // Icon picker.
    await page.click('.meta-button[title="Set icon"]');
    await page.fill('.picker-search input', 'rocket');
    await page.click('.emoji-cell');
    await page.waitForSelector('.meta-strip .emoji');

    // Filter: tag chip from the sidebar, then any/all.
    await page.click('.side-tag:has-text("reference")');
    await noteRows(page, 3);
    await page.click('.side-tag:has-text("kde")');
    await noteRows(page, 2);
    await page.click('button.toggle.small');
    await noteRows(page, 3);
    await shot(page, 'desktop-filter');
    await page.click('.filter-tags .chip:has-text("kde") button');
    await page.click('.filter-tags .chip:has-text("reference") button');

    // Contents search.
    await page.fill('.filter-input input', 'lentil');
    await noteRows(page, 0);
    await page.getByRole('button', { name: 'Contents' }).click();
    await page.fill('.filter-input input', 'dolphin');
    await noteRows(page, 2);
    await page.fill('.filter-input input', '');

    // New note, rename, move into a folder, delete.
    await page.getByRole('button', { name: 'New note', exact: true }).click();
    await page.fill('.dialog input', 'Browser note');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    assert.equal(await page.textContent('.note-title'), 'Browser note');
    await setMode(page, 'Viewing');
    await page.getByRole('button', { name: 'Note actions' }).click();
    await page.click('.sheet-item:has-text("Rename")');
    await page.fill('.dialog input', 'Renamed note');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.note-title:text("Renamed note")');
    await page.getByRole('button', { name: 'Note actions' }).click();
    await page.click('.sheet-item:has-text("Move")');
    await page.click('.folder-choice:has-text("Reading")');
    await page.waitForSelector('.dialog', { state: 'detached' });
    await page.getByRole('button', { name: 'Note actions' }).click();
    await page.click('.sheet-item:has-text("Delete Note")');
    await page.click('.dialog button.danger');
    await page.waitForSelector('.note-panel.empty');
    assert.equal(await page.locator('.row:has-text("Renamed note")').count(), 0);
    await page.close();
}

async function demoRich(browser, errors) {
    const page = await browser.newPage({ viewport: { width: 1360, height: 900 } });
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.getByRole('button', { name: /Projects/ }).click();
    await page.click('.row:has-text("Rich note")');
    // Reading: math, diagram, image, table.
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered .katex', { timeout: 15000 });
    assert.equal(await page.locator('.rendered .katex').count(), 2);
    await page.waitForSelector('.rendered .mermaid-block svg', { timeout: 15000 });
    await page.waitForFunction(() => document.querySelector('.rendered img')?.src.startsWith('blob:'));
    assert.equal(await page.locator('.rendered table').count(), 1);
    await shot(page, 'rich-read');

    // Desktop-style absolute file:// image link resolves to the file in the notebook.
    await page.click('.row:has-text("Marknote overhaul")');
    await page.click('.row:has-text("Feature list")');
    await setMode(page, 'Viewing');
    await page.waitForFunction(() => document.querySelector('.rendered img')?.src.startsWith('blob:'));
    await page.click('.row:has-text("Rich note")');

    // Live preview: rendered widgets, markup hidden off the cursor line.
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-rendered-math .katex');
    await page.waitForSelector('.cm-rendered-mermaid svg', { timeout: 15000 });
    await page.waitForSelector('.cm-rendered-image img[src^="blob:"]');
    await page.waitForSelector('.cm-rendered-table table');
    assert.equal(await page.locator('.cm-line:has-text("## Diagram")').count(), 0, 'heading marks hidden');
    await shot(page, 'rich-live');

    // Tick a checkbox widget: the Markdown changes.
    const before = await page.locator('input.cm-task').first().isChecked();
    await page.locator('input.cm-task').first().click();
    await page.waitForFunction((b) => document.querySelector('input.cm-task').checked !== b, before);

    // Click the math block: its source shows for editing.
    await page.locator('.cm-rendered-math.cm-rendered-block').click();
    await page.waitForSelector('.cm-line:has-text("\\int_0^1")');

    // Slash menu at the end of the note.
    await page.click('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.type('\n/check');
    await page.waitForSelector('.cm-tooltip-autocomplete');
    await shot(page, 'rich-slash');
    await page.keyboard.press('Enter');
    await page.keyboard.type('Inserted from the slash menu');
    await page.getByRole('button', { name: 'Source' }).click();
    await page.waitForSelector('.cm-line:has-text("- [ ] Inserted from the slash menu")');
    assert.ok(await page.isVisible('.cm-line:has-text("$$")'), 'source mode shows the markup');
    await page.getByRole('button', { name: 'Source' }).click();

    // Add an image from a file: stored next to the note, linked relatively.
    const png = Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8DwHwAFBQIAX8jx0gAAAABJRU5ErkJggg==', 'base64');
    await page.setInputFiles('input[type=file][accept="image/*"]', { name: 'dot.png', mimeType: 'image/png', buffer: png });
    await page.waitForSelector('.save-status:text("Saved")', { timeout: 8000 });
    await page.getByRole('button', { name: 'Source' }).click();
    await page.waitForSelector('.cm-line:has-text("![dot](Rich%20note_")');
    await page.getByRole('button', { name: 'Source' }).click();
    await setMode(page, 'Viewing');
    await page.waitForFunction(() => [...document.querySelectorAll('.rendered img')].filter((i) => i.src.startsWith('blob:')).length === 2);
    await page.close();
}

async function demoDrag(browser, errors) {
    // Mouse.
    const page = await browser.newPage({ viewport: { width: 1360, height: 820 } });
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.getByRole('button', { name: /Projects/ }).click();
    const dragTo = async (from, to) => {
        const a = await page.locator(from).boundingBox();
        const b = await page.locator(to).boundingBox();
        await page.mouse.move(a.x + 60, a.y + a.height / 2);
        await page.mouse.down();
        await page.mouse.move(a.x + 80, a.y + a.height / 2 + 10, { steps: 3 });
        await page.mouse.move(b.x + 80, b.y + b.height / 2, { steps: 8 });
        await shot(page, 'drag-mouse');
        await page.mouse.up();
    };
    await dragTo('.row:has-text("Scratch")', '.row.folder:has-text("Reading")');
    await page.waitForSelector('.toast:has-text("Moved “Scratch” to “Reading”")');
    await page.click('.row.folder:has-text("Reading")'); // opened on drop; close and reopen to see
    await page.click('.row.folder:has-text("Reading")');
    const depth = await page.locator('.row:has-text("Scratch")').evaluate((el) => el.style.getPropertyValue('--depth'));
    assert.equal(depth, '1');
    // Back to the top level by dropping on empty space.
    const tree = await page.locator('.tree').boundingBox();
    const a = await page.locator('.row:has-text("Scratch")').boundingBox();
    await page.mouse.move(a.x + 60, a.y + a.height / 2);
    await page.mouse.down();
    await page.mouse.move(a.x + 70, a.y + 30, { steps: 3 });
    await page.mouse.move(tree.x + 100, tree.y + tree.height - 30, { steps: 8 });
    await page.mouse.up();
    await page.waitForSelector('.toast:has-text("to the top level")');
    // A plain click still opens the note (no drag).
    await page.click('.row:has-text("Weekly sync")');
    await page.waitForSelector('.note-title:text("Weekly sync")');
    await page.close();

    // Touch: hold, then drag.
    const ctx = await browser.newContext({ ...devices['Pixel 7'] });
    const phone = await ctx.newPage();
    watch(phone, errors);
    await phone.goto(BASE + '?demo');
    await phone.click('.notebook:has-text("Projects")');
    await phone.waitForSelector('.tree .row');
    const cdp = await ctx.newCDPSession(phone);
    const touch = (type, x, y) => cdp.send('Input.dispatchTouchEvent', { type, touchPoints: type === 'touchEnd' ? [] : [{ x, y }] });
    const s = await phone.locator('.row:has-text("Long checklist")').boundingBox();
    const t = await phone.locator('.row.folder:has-text("Reading")').boundingBox();
    await touch('touchStart', s.x + 80, s.y + s.height / 2);
    await phone.waitForTimeout(650);
    for (let i = 1; i <= 8; ++i) await touch('touchMove', s.x + 80, s.y + s.height / 2 + ((t.y + t.height / 2) - (s.y + s.height / 2)) * i / 8);
    await shot(phone, 'drag-touch');
    await touch('touchEnd', 0, 0);
    await phone.waitForSelector('.toast:has-text("Moved “Long checklist” to “Reading”")');
    // Hold and release without moving: the menu.
    const w = await phone.locator('.row:has-text("Weekly sync")').boundingBox();
    await touch('touchStart', w.x + 80, w.y + w.height / 2);
    await phone.waitForTimeout(650);
    await touch('touchEnd', 0, 0);
    await phone.waitForSelector('.sheet:has-text("Weekly sync")');
    await ctx.close();
}

async function demoPhone(browser, errors) {
    const ctx = await browser.newContext({ ...devices['Pixel 7'] });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.waitForSelector('.notebook');
    await shot(page, 'phone-notebooks');
    await page.click('.notebook:has-text("Projects")');
    await page.waitForSelector('.tree .row');
    await page.click('.row:has-text("Marknote overhaul")');
    await shot(page, 'phone-tree');
    await page.click('.row:has-text("Design notes")');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered h1');
    await shot(page, 'phone-note');
    await setMode(page, 'Editing');
    await page.waitForSelector('.format-bar');
    await shot(page, 'phone-edit');
    await setMode(page, 'Viewing');
    // Long press opens the action sheet.
    await page.goBack();
    await page.waitForSelector('.tree');
    await page.dispatchEvent('.row:has-text("Feature list")', 'contextmenu');
    await page.waitForSelector('.sheet');
    await shot(page, 'phone-menu');
    await page.click('.sheet-cancel');
    await page.goBack();
    await page.waitForSelector('.notebook');
    await ctx.close();
}

async function demoHeadingKeys(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Marknote overhaul")');
    await page.click('.row:has-text("Design notes")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    await page.locator('.cm-line', { hasText: 'Mobile layout' }).click();
    const line = () => page.locator('.cm-line', { hasText: 'Mobile layout' }).first().textContent();
    const on = async (n) => ((await page.locator(`[title="Heading ${n} (Ctrl+Alt+${n})"]`).getAttribute('class')) ?? '').includes('active') ? 'true' : 'false';
    for (const n of [1, 2, 3, 4, 1, 4]) {
        await page.keyboard.press('Control+Alt+' + n);
        await page.waitForTimeout(150);
        assert.equal(await on(n), 'true', `H${n} on after Ctrl+Alt+${n}`);
        for (const other of [1, 2, 3, 4].filter((m) => m !== n)) assert.notEqual(await on(other), 'true');
        assert.match(await line(), new RegExp('^#{' + n + '} Mobile layout'));
    }
    await ctx.close();
}

/** Waits until the note's text stays where it is (diagrams and formulas are drawn later). */
async function settled(page) {
    let same = 0;
    for (let last = ''; same < 5;) {
        await page.waitForTimeout(150);
        const now = await page.evaluate(() => document.querySelector('.cm-content').getBoundingClientRect().height + ':' + document.querySelectorAll('.cm-rendered-mermaid pre, .cm-rendered-math:not(:has(.katex))').length);
        same = now === last && now.endsWith(':0') ? same + 1 : 0;
        last = now;
    }
}

/** A note looks the same shown and edited: every text at the same place; and it stays put while the caret moves, and scrolled where it is. */
async function demoSameLook(browser, errors) {
    const { png } = await import('./png.js');
    const body = ['# T01 title', 'T02 paragraph with **bold** and `code`.', '## T03 section', 'T04 under it.', '- T05 bullet\n- T06 bullet\n  - T07 nested\n    - T08 deeper\n- T09 bullet',
        '- T10 loose\n\n- T11 loose\n\n  T12 its second paragraph', '1. T13 one\n2. T14 two', '- [x] T15 check\n  - [ ] T16 nested check\n- [x] T17 done', '> T18 quote\n>\n> T19 its second paragraph\n>\n> - T20 list in it',
        '```js\nconst a = "T21";\nconst b = "T22";\n```', 'T23 after the code.', '---', 'T24 after the rule.', '#### T25 fourth', '| T26 | b |\n| --- | --- |\n| T27 | d |', 'T28 after the table.',
        '<!-- marknote-todo -->\n- [ ] T29 to do 📅 2026-12-01\n- [ ] T30 to do\n\n<details>\n<summary>Done (1)</summary>\n\n- [x] done ✅ 2026-11-30\n\n</details>', 'T31 after the to-dos.',
        '## T32 tight\nT33 right under it.\n### T34 tight\n- T35 bullet', 'T36 written\n===', '$$\nx^2\n$$', 'T37 after the formula.', '[📎 a.pdf](a.pdf)', 'T38 after the attachment.',
        `![x](data:image/png;base64,${Buffer.from(png(80, 90)).toString('base64')})`, 'T39 after the image.',
        '<!-- marknote-db {"columns":{"Name":{"type":"text"}}} -->\n| Name |\n| --- |\n| a |', 'T40 last.'].join('\n\n');
    for (const width of [1440, 390]) {
        const page = await browser.newPage({ viewport: { width, height: 2600 } });
        watch(page, errors);
        await page.goto(BASE + '?demo');
        await page.click('.notebook:has-text("Personal")');
        await page.click('.tree-panel .toolbar [aria-label="New note"]');
        await page.fill('.dialog input', 'Same look');
        await page.click('.dialog button.primary');
        await page.waitForSelector('.cm-content');
        const caret = (pos) => page.evaluate((p) => { const v = document.querySelector('.cm-content').cmTile.view; v.dispatch({ selection: { anchor: p ?? v.state.doc.length } }); }, pos);
        await page.evaluate((t) => { const v = document.querySelector('.cm-content').cmTile.view; v.dispatch({ changes: { from: 0, to: v.state.doc.length, insert: t }, selection: { anchor: t.length } }); }, body);
        await settled(page);
        await page.waitForTimeout(300);
        // Where each text is, from the first one.
        const texts = (sel) => page.evaluate((sel) => {
            const w = document.createTreeWalker(document.querySelector(sel), NodeFilter.SHOW_TEXT);
            const out = {};
            for (let n; (n = w.nextNode());) {
                const m = /T\d\d/.exec(n.data);
                if (!m) continue;
                const r = document.createRange();
                r.setStart(n, m.index);
                r.setEnd(n, m.index + 3);
                const c = r.getBoundingClientRect();
                out[m[0]] = { x: c.left, y: (c.top + c.bottom) / 2, size: parseFloat(getComputedStyle(n.parentElement).fontSize) };
            }
            for (const k of Object.keys(out).reverse()) out[k].y -= out.T01.y;
            return out;
        }, sel);
        const same = (a, b, what) => {
            assert.deepEqual(Object.keys(a), Object.keys(b), what);
            const off = Object.keys(a).filter((k) => Math.abs(a[k].x - b[k].x) > 1.5 || Math.abs(a[k].y - b[k].y) > 4 || Math.abs(a[k].size - b[k].size) > 0.1);
            assert.deepEqual(off.map((k) => `${k} ${JSON.stringify(a[k])} ${JSON.stringify(b[k])}`), [], what);
        };
        const edited = await texts('.cm-content');
        assert.equal(Object.keys(edited).length, 40);
        const bar = () => page.evaluate(() => document.querySelector('.note-panel > .toolbar').offsetHeight);
        const height = await bar();
        // The caret on a line shows its Markdown, and moves nothing. (But a table is edited as its source, and the line of "===" under T36 shows.)
        for (const k of Object.keys(edited).filter((k) => !['T26', 'T27', 'T36'].includes(k))) {
            await caret(body.indexOf(k) + 1);
            same(await texts('.cm-content'), edited, `${width}: the caret in ${k} moves nothing`);
        }
        // Up and Down go from block to block, not into the space between them.
        await caret(body.indexOf('T02'));
        await page.locator('.cm-content').focus();
        const line = () => page.evaluate(() => { const v = document.querySelector('.cm-content').cmTile.view; return v.state.doc.lineAt(v.state.selection.main.head).text; });
        for (const want of ['## T03 section', 'T04 under it.', '- T05 bullet']) {
            await page.keyboard.press('ArrowDown');
            assert.equal(await line(), want);
        }
        await page.keyboard.press('ArrowUp');
        assert.equal(await line(), 'T04 under it.');
        // Typing does not change the height of the top bar ("Editing…", "Saved").
        await page.keyboard.type('x');
        assert.equal(await bar(), height);
        await page.keyboard.press('Backspace');
        await setMode(page, 'Viewing');
        await page.waitForSelector('.rendered .attachment-card');
        await page.waitForTimeout(400);
        assert.equal(await bar(), height);
        same(await texts('.rendered'), edited, `${width}: shown and edited`);
        await shot(page, `same-look-${width}`);
        // Scrolled down: it stays there.
        await page.setViewportSize({ width, height: 700 });
        const place = (sel) => page.evaluate((sel) => {
            const box = document.querySelector(sel);
            const w = document.createTreeWalker(box, NodeFilter.SHOW_TEXT);
            for (let n; (n = w.nextNode());) {
                if (!n.data.includes('T23')) continue;
                const r = document.createRange();
                r.selectNodeContents(n);
                return Math.round(r.getBoundingClientRect().top - box.getBoundingClientRect().top);
            }
        }, sel);
        await page.evaluate(() => { document.querySelector('.rendered').scrollTop = 600; });
        const at = [await place('.rendered')];
        assert.ok(at[0] > 0 && at[0] < 400, `T23 is on screen: ${at[0]}`);
        await setMode(page, 'Editing');
        await page.waitForTimeout(300);
        at.push(await place('.cm-scroller'));
        await setMode(page, 'Viewing');
        await page.waitForTimeout(300);
        at.push(await place('.rendered'));
        assert.ok(at.every((y) => Math.abs(y - at[0]) < 6), `${width}: a note stays where it is scrolled to: ${at}`);
        await page.close();
    }
}

// Below blocks that change their size late, or have room around them, a click lands on the line
// under it, and Shift+Home selects back to that line's start (ui/heights.js).
async function demoCaretBelowBlocks(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 1400 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Marknote overhaul")');
    await page.click('.row:has-text("Design notes")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    const svg = 'data:image/svg+xml;base64,' + Buffer.from('<svg xmlns="http://www.w3.org/2000/svg" width="80" height="90"><rect width="80" height="90"/></svg>').toString('base64');
    const blocks = {
        action: '<!-- marknote-action {"id":"a3f9","to":"01HXYZ"} -->',
        formula: '$$\nx^2\n$$',
        diagram: '```mermaid\nflowchart LR\n  a-->b\n```',
        image: `![x](${svg})`,
        todo: '<!-- marknote-todo -->\n- [ ] one\n- [x] two',
        attachment: '[📎 Report.pdf](T_files/Report.pdf)',
        'empty attachment': '[📎]()',
        table: '| a | b |\n| --- | --- |\n| c | d |',
        database: '<!-- marknote-db {"columns":{"Name":{"type":"text"}}} -->\n| Name |\n| --- |\n| a |',
    };
    for (const [kind, block] of Object.entries(blocks)) {
        const text = `# T\n\n${block}\n\n${block}\n\n${block}\n\n## Overall\n\nReads strongly as written\nIntro r* So pithy as to be hard to follow\n`;
        await page.evaluate((t) => { const v = document.querySelector('.cm-content').cmTile.view; v.dispatch({ changes: { from: 0, to: v.state.doc.length, insert: t }, selection: { anchor: t.length } }); }, text);
        await settled(page);
        const at = (s, d) => page.evaluate(([s, d]) => { const v = document.querySelector('.cm-content').cmTile.view; const c = v.coordsAtPos(v.state.doc.toString().indexOf(s) + d, 1); return { x: c.left, top: c.top, bottom: c.bottom }; }, [s, d]);
        const sel = () => page.evaluate(() => { const v = document.querySelector('.cm-content').cmTile.view; const m = v.state.selection.main; return { line: v.state.doc.lineAt(m.head).text, text: v.state.sliceDoc(m.from, m.to) }; });
        const margins = await page.evaluate(() => [...document.querySelector('.cm-content').children].filter((e) => { const s = getComputedStyle(e); return parseFloat(s.marginTop) || parseFloat(s.marginBottom); }).map((e) => e.className));
        assert.deepEqual(margins, [], `${kind}: blocks in the editor have no margins`);
        const reads = await at('Reads', 5);
        for (const y of [reads.top + 2, reads.bottom - 2]) {
            await page.mouse.click(reads.x, y);
            assert.match((await sel()).line, /^Reads/, `${kind}: a click on the line above`);
            await page.waitForTimeout(350); // not a double click
        }
        const star = await at('* So', 0);
        await page.mouse.click(star.x, (star.top + star.bottom) / 2);
        await page.keyboard.press('Shift+Home');
        assert.equal((await sel()).text, 'Intro r', `${kind}: Shift+Home`);
    }

    // A long line over several rows, a file above it, at each end of what can follow it.
    const long = "* 2.2.5.Context - I think I disagree with the framing that only market signals (e.g. competitive pressure) can 'discipline' an agency/or firm's behaviors. Citizens can also provide feedback to democratic institutions, e.g. through votes!";
    for (const after of ['', '\n', '\n\nMore', '\n## Next', '\n\n<!-- marknote-review {"comments":{}} -->\n']) {
        await page.evaluate((t) => { const v = document.querySelector('.cm-content').cmTile.view; v.dispatch({ changes: { from: 0, to: v.state.doc.length, insert: t }, selection: { anchor: t.indexOf('votes!') + 4 } }); v.focus(); }, `# T\n\n${blocks.attachment}\n\n## Overall\n\n${long}${after}`);
        await page.waitForTimeout(400);
        await page.keyboard.press('Shift+Home');
        const picked = await page.evaluate(() => { const v = document.querySelector('.cm-content').cmTile.view; const m = v.state.selection.main; return v.state.sliceDoc(m.from, m.to); });
        assert.match(picked, /^[a-z].*vote$|^vote$/, `Shift+Home in a long line before ${JSON.stringify(after)}`);
    }

    // Any text can be typed: a decoration that fails undoes the edit.
    const failed = await page.evaluate(() => {
        const v = document.querySelector('.cm-content').cmTile.view;
        const out = [];
        for (const text of ['[](x)', '![](x)', '- [x] \n- [ ] ', '``', '****', '~~~~', '> ', '$$', '[📎]()', '{++++}{#s1}', '{==a==}{#c1}', '| a |\n| -']) {
            for (let n = 1; n <= text.length; ++n) {
                const all = `# T\n\n${text.slice(0, n)}\n\nEnd`;
                for (const caret of [0, 5 + n]) {
                    try {
                        v.dispatch({ changes: { from: 0, to: v.state.doc.length, insert: all }, selection: { anchor: caret } });
                    } catch (e) {
                        out.push(`${JSON.stringify(text.slice(0, n))}: ${e.message}`);
                    }
                }
            }
        }
        return out;
    });
    assert.deepEqual(failed, []);

    // Any mix of blocks, next to each other or not, one of them being edited, scrolled or not:
    // every line on screen is where the editor takes it to be.
    Object.assign(blocks, { text: 'Some text\nin two lines', heading: '### Head', list: '- a\n  - b\n- c', tasks: '- [ ] a\n- [x] b', quote: '> q\n> r', code: '```js\nx\n```', rule: '---', review: 'x {==y==}{#c1} {++z++}{#s1}', 'missing image': '![x](nowhere.png)' });
    const kinds = Object.keys(blocks);
    let seed = 11;
    const random = (n) => (seed = (seed * 48271) % 2147483647) % n;
    for (let round = 0; round < 25; ++round) {
        const mix = Array.from({ length: 3 + random(14) }, () => kinds[random(kinds.length)]);
        const text = '# T\n\n' + mix.map((k) => blocks[k]).join('\n\n') + '\n\nLast\n';
        const caret = random(3) ? text.length : random(text.length);
        await page.evaluate(([t, caret]) => { const v = document.querySelector('.cm-content').cmTile.view; v.dispatch({ changes: { from: 0, to: v.state.doc.length, insert: t }, selection: { anchor: caret } }); }, [text, caret]);
        await page.waitForTimeout(350);
        for (const down of [0, 400]) {
            await page.evaluate((y) => { document.querySelector('.cm-scroller').scrollTop = y; }, down);
            await page.waitForTimeout(80);
            const off = await page.evaluate(() => {
                const v = document.querySelector('.cm-content').cmTile.view;
                const out = [];
                for (const el of v.contentDOM.children) {
                    if (!el.classList.contains('cm-line')) continue;
                    const at = v.lineBlockAt(v.posAtDOM(el)).top + v.documentTop;
                    const is = el.getBoundingClientRect().top;
                    // (A line can hold blocks of its own: compared by whole lines only.)
                    if (Math.abs(is - at) > 1 && !v.lineBlockAt(v.posAtDOM(el)).type.length) out.push(`${el.textContent.slice(0, 20)}: ${(is - at).toFixed(1)}`);
                }
                return out;
            });
            assert.deepEqual(off, [], `lines out of place in ${mix.join(', ')}`);
        }
    }
    await ctx.close();
}

// A new version: an untouched page loads it by itself, one in use offers it; never the old files again.
async function appUpdates(browser, errors) {
    const fs = require('node:fs');
    const http = require('node:http');
    const dist = path.join(__dirname, '..', 'dist');
    let build = 'one';
    const types = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.svg': 'image/svg+xml', '.webmanifest': 'application/manifest+json' };
    // Like GitHub Pages: the browser may keep each file for ten minutes.
    const server = http.createServer((req, res) => {
        const name = decodeURIComponent(new URL(req.url, 'http://x').pathname).replace(/\/$/, '/index.html');
        const file = path.join(dist, name);
        if (!file.startsWith(dist) || !fs.existsSync(file)) return res.writeHead(404).end();
        let body = fs.readFileSync(file);
        if (name === '/sw.js') body = body.toString().replace(/const VERSION = '[^']*'/, `const VERSION = '${build}'`);
        if (name === '/app.css') body = body.toString() + `\n:root { --build: ${build}; }`;
        res.writeHead(200, { 'content-type': types[path.extname(file)] ?? 'application/octet-stream', 'cache-control': 'max-age=600' }).end(body);
    });
    await new Promise((r) => server.listen(0, 'localhost', r));
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    const url = `http://localhost:${server.address().port}/?demo`;
    const running = () => page.evaluate(() => getComputedStyle(document.documentElement).getPropertyValue('--build').trim());
    try {
        await page.goto(url);
        await page.waitForFunction(() => navigator.serviceWorker.controller);
        assert.equal(await running(), 'one');
        // Opened after an update, not touched: the new version without doing anything.
        build = 'two';
        await page.goto(url);
        await page.waitForFunction(() => getComputedStyle(document.documentElement).getPropertyValue('--build').trim() === 'two', null, { timeout: 15000 });
        // In use when an update comes: it asks.
        await page.click('.notebook:has-text("Projects")');
        build = 'three';
        await page.evaluate(() => navigator.serviceWorker.getRegistration().then((r) => r.update()));
        await page.waitForSelector('.toast.update');
        assert.equal(await running(), 'two');
        await shot(page, 'app-update');
        await Promise.all([page.waitForNavigation(), page.click('.toast.update button:has-text("Reload")')]);
        await page.waitForSelector('.notebook');
        assert.equal(await running(), 'three');
        await page.click('[aria-label="Settings"]');
        assert.match(await page.textContent('dialog, [role=dialog]'), /Version [0-9a-f]{7}/);
    } finally {
        await ctx.close();
        server.close();
    }
}

/** Callouts and toggles (docs/callouts.md): typing, moving and deleting in and around them ("‸": the caret), folding, the menu. */
async function demoCallouts(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Marknote overhaul")');
    await page.click('.row:has-text("Design notes")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    await page.evaluate(() => { window.V = () => document.querySelector('.cm-content').cmTile.view; });
    const put = (doc) => page.evaluate((doc) => {
        const v = V();
        v.focus();
        const at = doc.indexOf('‸');
        v.dispatch({ changes: { from: 0, to: v.state.doc.length, insert: '' } });
        v.dispatch({ changes: { from: 0, insert: doc.replace('‸', '') }, selection: { anchor: Math.max(0, at) } });
    }, doc);
    const now = () => page.evaluate(() => {
        const t = V().state.doc.toString();
        const { from, to } = V().state.selection.main;
        return from === to ? `${t.slice(0, from)}‸${t.slice(from)}` : `${t.slice(0, from)}«${t.slice(from, to)}»${t.slice(to)}`;
    });
    const CASES = [
        ['type a callout', '‸', ['type > [!note]', 'Enter', 'type Hello'], '> [!note]\n> Hello‸'],
        ['type a quote', '‸', ['type > text'], '> text‸'],
        ['type at the start of a quote', '> te‸xt', ['Home', 'type x', 'type y'], '> xy‸text'],
        ['left to the start of a quote', '> t‸ext', ['ArrowLeft', 'type x', 'type y'], '> xy‸text'],
        ['left to the start of a heading', '## t‸ext', ['ArrowLeft', 'type x', 'type y'], '## xy‸text'],
        ['out of a nested list', '- One\n  - Two‸', ['Enter', 'Enter', 'type x'], '- One\n  - Two\n- x‸'],
        ['list: an empty item in the middle', '- One\n- ‸\n- Two', ['Enter', 'type x'], '- One\n\nx‸\n\n- Two'],
        ['list: only an empty item', '- ‸', ['Enter', 'type x'], 'x‸'],
        ['list: to-do block', '<!-- marknote-todo -->\n- [ ] a‸', ['Enter', 'type b', 'Enter', 'Enter', 'type x'], '<!-- marknote-todo -->\n- [ ] a\n- [ ] b\n\nx‸'],
        ['list: to-do block with Done', '<!-- marknote-todo -->\n- [ ] a\n- [ ] ‸\n\n<details>\n<summary>Done (1)</summary>\n\n- [x] c\n\n</details>\n\nAfter', ['Enter', 'type x'], '<!-- marknote-todo -->\n- [ ] a\n\n<details>\n<summary>Done (1)</summary>\n\n- [x] c\n\n</details>\n\nx‸\n\nAfter'],
        ['type under a callout', '> [!NOTE]\n> a\n‸\n> [!TIP]\n> b', ['type xy'], '> [!NOTE]\n> a\n\nxy‸\n\n> [!TIP]\n> b'],
        ['delete up to a callout', 'a\n‸\n> [!TIP]\n> b', ['Delete', 'type x'], 'a\n> [!TIP]\n> x‸b'],
        ['out of a list', '- One‸', ['Enter', 'Enter', 'type x'], '- One\n\nx‸'],
        ['Enter in an empty one', '‸', ['type /note c', 'Enter', 'Enter', 'type x'], 'x‸'],
        ['type in it, Enter', '> [!NOTE]\n> Hel‸lo', ['Enter'], '> [!NOTE]\n> Hel\n>\n> ‸lo'],
        ['out of it', '> [!NOTE]\n> Hello‸\n\nAfter', ['Enter', 'Enter', 'type x'], '> [!NOTE]\n> Hello\n\nx‸\n\nAfter'],
        ['type a toggle', '‸', ['type > [!toggle]- Why', 'Enter', 'type Because'], '> [!toggle]- Why\n> Because‸'],
        ['split a title', '> [!toggle]- One ‸two\n> body', ['Enter'], '> [!toggle]- One \n> ‸two\n>\n> body'],
        ['folded: a new toggle', '> [!toggle]- One‸\n> body\n\nAfter', ['fold', 'Enter', 'type Two'], '> [!toggle]- One\n> body\n\n> [!toggle]- Two‸\n\nAfter'],
        ['folded empty: new toggle', '> [!toggle]- One‸', ['fold', 'Enter', 'type Two'], '> [!toggle]- One\n\n> [!toggle]- Two‸'],
        ['empty title: gone', '> [!toggle]- One\n\n> [!toggle]- ‸', ['Enter', 'type x'], '> [!toggle]- One\n\nx‸'],
        ['backspace at the title', '> [!toggle]- ‸One\n> body\n>\n> more\n\nAfter', ['Backspace'], '‸One\n\nbody\n\nmore\n\nAfter'],
        ['backspace at the first text', '> [!NOTE]\n> ‸One\n> two\n\nAfter', ['Backspace'], '‸One\ntwo\n\nAfter'],
        ['backspace joins paragraphs', '> [!NOTE]\n> One\n>\n> ‸two', ['Backspace'], '> [!NOTE]\n> One‸two'],
        ['backspace under a folded one', '> [!toggle]- One\n> body\n\n‸After', ['fold', 'Backspace'], '> [!toggle]- One‸\n> body\n\nAfter'],
        ['backspace under a folded one, empty line', '> [!toggle]- One\n> body\n\n‸', ['fold', 'Backspace'], '> [!toggle]- One‸\n> body'],
        ['delete at a folded title opens it', '> [!toggle]- One‸\n> body', ['fold', 'Delete'], '> [!toggle]- One‸\n> body'],
        ['delete joins', '> [!toggle]- One‸\n> body', ['Delete'], '> [!toggle]- One‸body'],
        ['left into the title', '> [!toggle]- One\n> ‸body', ['ArrowLeft'], '> [!toggle]- One‸\n> body'],
        ['left out of it', 'Before\n\n> [!toggle]- ‸One\n> body', ['ArrowLeft'], 'Before‸\n\n> [!toggle]- One\n> body'],
        ['left out of a callout', 'Before\n\n> [!NOTE]\n> ‸One', ['ArrowLeft'], 'Before‸\n\n> [!NOTE]\n> One'],
        ['right into a callout', 'Before‸\n\n> [!NOTE]\n> One', ['ArrowRight'], 'Before\n\n> [!NOTE]\n> ‸One'],
        ['right past a folded one', '> [!toggle]- One‸\n> body\n\nAfter', ['fold', 'ArrowRight'], '> [!toggle]- One\n> body\n\n‸After'],
        ['left before a folded one', '> [!toggle]- One\n> body\n\n‸After', ['fold', 'ArrowLeft'], '> [!toggle]- One‸\n> body\n\nAfter'],
        ['down into a callout', 'Bef‸ore\n\n> [!NOTE]\n> One two three', ['Home', 'ArrowDown', 'type x'], 'Before\n\n> [!NOTE]\n> x‸One two three'],
        ['up out of a callout', 'Before\n\n> [!NOTE]\n> ‸One', ['ArrowUp', 'type x'], 'Beforx‸e\n\n> [!NOTE]\n> One'],
        ['up past a folded one', '> [!toggle]- One\n> body\n>\n> more\n\nAfter‸', ['fold', 'ArrowUp', 'End'], '> [!toggle]- One‸\n> body\n>\n> more\n\nAfter'],
        ['home in a title', '> [!toggle]- One two‸', ['Home', 'type x'], '> [!toggle]- x‸One two'],
        ['home in the text', '> [!NOTE]\n> One two‸', ['Home', 'type x'], '> [!NOTE]\n> x‸One two'],
        ['shift+home', '> [!NOTE]\n> One two‸', ['Shift+Home', 'type x'], '> [!NOTE]\n> x‸'],
        ['slash toggle', '‸', ['type /toggle', 'Enter', 'type T', 'Enter', 'type b'], '> [!toggle]- T\n> b‸'],
        ['slash warning', 'Text\n‸', ['type /warning', 'Enter', 'type W'], 'Text\n\n> [!WARNING]\n> W‸'],
        ['slash in a toggle', '> [!toggle]- T\n> ‸', ['type /tip', 'Enter', 'type x'], '> [!toggle]- T\n> > [!TIP]\n> > x‸'],
        ['slash table in a callout', '> [!NOTE]\n> ‸', ['type /table', 'Enter', 'type x'], '> [!NOTE]\n> | Column | Column |\n> | --- | --- |\n> | | |\n>\n> x‸'],
        ['slash toggle heading', '‸', ['type /toggle head', 'Enter', 'type H'], '> [!toggle]- ## H‸'],
        ['H3 on a title', '> [!toggle]- One‸', ['Control+Alt+3', 'type !'], '> [!toggle]- ### One!‸'],
        ['H2 in a callout', '> [!NOTE]\n> One‸', ['Control+Alt+2'], '> [!NOTE]\n> ## One‸'],
        ['list in a callout', '> [!NOTE]\n> One‸', ['Control+Shift+8', 'Enter', 'type two'], '> [!NOTE]\n> - One\n> - two‸'],
        ['out of a list in a callout', '> [!NOTE]\n> - One‸', ['Enter', 'Enter', 'type x'], '> [!NOTE]\n> - One\n>\n> x‸'],
        ['ctrl+enter', '> [!toggle]- One\n> bo‸dy', ['Control+Enter', 'type x'], '> [!toggle]- Onex‸\n> body'],
        ['nested: out of the inner one', '> [!NOTE]\n> a\n>\n> > [!toggle]- T\n> > x‸', ['Enter', 'Enter', 'type y'], '> [!NOTE]\n> a\n>\n> > [!toggle]- T\n> > x\n>\n> y‸'],
        ['shift+down over a folded one', '‸A\n\n> [!toggle]- One\n> body\n\nAfter', ['fold', 'Shift+ArrowDown', 'Shift+ArrowDown', 'Shift+End', 'Shift+ArrowDown', 'Shift+Home', 'Delete'], '‸After'],
        ['undo a fold does not', '> [!toggle]- One‸\n> body', ['eval new Promise((r) => setTimeout(r, 700))', 'type x', 'fold', 'Control+z'], '> [!toggle]- One‸\n> body'],
        ['find opens it', 'A‸\n\n> [!toggle]- One\n> bodywork', ['fold', 'Control+f', 'type bodyw', 'Enter'], 'A\n\n> [!toggle]- One\n> «bodyw»ork'],
    ];
    for (const [name, doc, keys, want] of CASES) {
        await put(doc);
        for (const k of keys) {
            if (k === 'fold') await page.evaluate(() => document.querySelector('.cm-callout-head .callout-arrow').click());
            else if (k.startsWith('eval ')) await page.evaluate(k.slice(5));
            else if (k.startsWith('type ')) await page.keyboard.type(k.slice(5));
            else await page.keyboard.press(k);
            await page.waitForTimeout(k.includes('/') ? 200 : 15);
        }
        assert.equal(await now(), want, name);
    }
    await page.keyboard.press('Escape'); // (the search panel)

    // As far in and as high in the editor as when it is shown.
    const NOTE = '# T\n\n> [!NOTE]\n> Boxed text\n>\n> - an item\n\n> [!toggle]- Folded one\n> Hidden text\n\n> [!toggle]+ Open one\n> Shown text\n>\n> > [!TIP] Titled\n> > Inner text\n\nEnd';
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    await put(NOTE);
    await page.locator('.cm-callout-head .callout-arrow').first().click();
    await page.waitForTimeout(300);
    const places = (root) => page.evaluate((root) => ['Boxed text', 'an item', 'Folded one', 'Hidden text', 'Open one', 'Shown text', 'Titled', 'Inner text', 'End'].map((t) => {
        const walk = document.createTreeWalker(document.querySelector(root), NodeFilter.SHOW_TEXT);
        for (let n; (n = walk.nextNode());) {
            if (!n.data.startsWith(t) || !n.parentElement.checkVisibility()) continue;
            const r = document.createRange();
            r.selectNodeContents(n);
            const box = r.getClientRects()[0];
            return box ? [t, Math.round(box.left), Math.round(box.top)] : [t];
        }
        return [t];
    }), root);
    const edited = await places('.cm-content');
    assert.deepEqual(edited[3], ['Hidden text']);
    await page.waitForTimeout(900);
    await setMode(page, 'Viewing'); // folded as it was in the editor
    await page.waitForTimeout(200);
    assert.deepEqual(await places('.rendered'), edited);
    // Folding here is no edit, and holds in the editor.
    await page.locator('.rendered summary', { hasText: 'Folded one' }).click();
    await page.locator('.rendered summary', { hasText: 'Open one' }).click();
    assert.equal(await page.getByText('Hidden text').isVisible(), true);
    assert.equal(await page.getByText('Shown text').isVisible(), false);
    if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'callouts.png') });
    await setMode(page, 'Editing');
    await page.waitForTimeout(200);
    assert.equal((await now()).replace('‸', ''), NOTE);
    assert.equal(await page.locator('.cm-line', { hasText: 'Hidden text' }).count(), 1);
    assert.equal(await page.locator('.cm-line', { hasText: 'Shown text' }).count(), 0);

    // The icon's menu.
    await page.locator('.cm-content .callout-icon').first().click();
    await page.getByRole('menuitemcheckbox', { name: 'Caution' }).click();
    assert.match(await now(), /^> \[!CAUTION\]$/m);
    await page.locator('.cm-content .callout-icon').first().click();
    await page.getByRole('menuitemcheckbox', { name: 'Can be folded' }).click();
    assert.match(await now(), /^> \[!CAUTION\]-$/m);
    await page.locator('.cm-content .callout-icon').first().click();
    await page.getByRole('menuitem', { name: 'Remove callout' }).click();
    assert.match(await now(), /\n\n‸?Boxed text\n\n- an item\n/);
    await ctx.close();
}

async function demoFormatKeys(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Marknote overhaul")');
    await page.click('.row:has-text("Design notes")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    const doc = () => page.evaluate(() => document.querySelector('.cm-content').cmTile.view.state.doc.toString());
    const lineWith = (t) => page.locator('.cm-line', { hasText: t }).first();
    const press = async (k) => { await page.keyboard.press(k); await page.waitForTimeout(120); };
    await lineWith('The tree should feel').click();
    const text = async (re) => assert.match(await doc(), re);
    // Lists toggle on the line.
    await press('Control+Shift+8'); await text(/^- The tree should feel/m);
    await press('Control+Shift+7'); await text(/^1\. The tree should feel/m);
    await press('Control+Shift+9'); await text(/^- \[ \] The tree should feel/m);
    await press('Control+Shift+9'); await text(/^The tree should feel/m);
    await press('Control+Shift+.'); await text(/^> The tree should feel/m);
    await press('Control+Shift+.'); await text(/^The tree should feel/m);
    // Heading and back to a paragraph.
    await press('Control+Alt+2'); await text(/^## The tree should feel/m);
    await press('Control+Alt+0'); await text(/^The tree should feel/m);
    // Strikethrough on a selection.
    await page.keyboard.press('Home'); await page.keyboard.press('Shift+End');
    await press('Control+Shift+x'); await text(/^~~The tree should feel like \*\*Dolphin\*\*: folders first, then notes\.~~/m);
    await press('Control+z');
    // Link, then code block and back.
    await press('Control+k'); await text(/\[The tree should feel like \*\*Dolphin\*\*: folders first, then notes\.\]\(https:\/\/\)/);
    await press('Control+z');
    await press('Control+Alt+c'); await text(/```\nThe tree should feel[^\n]*\n```/);
    await press('Control+Alt+c'); await text(/^The tree should feel like/m);
    // Move the block down and up.
    const order = async () => { const d = await doc(); return d.indexOf('The tree should feel') - d.indexOf('Open questions'); };
    const before = await order();
    await press('Control+Alt+ArrowDown');
    assert.ok((await order()) > before, 'moved down');
    await press('Control+Alt+ArrowUp');
    assert.equal(await order(), before);
    await ctx.close();
}

async function demoArrowAcrossBlocks(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Marknote overhaul")');
    await page.click('.row:has-text("Design notes")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    const caret = () => page.evaluate(() => { const v = document.querySelector('.cm-content').cmTile.view; const h = v.state.selection.main.head; const l = v.state.doc.lineAt(h); return { text: l.text, col: h - l.from, len: l.text.length }; });
    // The first paragraph starts after a blank line: Left from its start lands at the end of the heading.
    await page.locator('.cm-line', { hasText: 'The tree should feel' }).first().click();
    await page.keyboard.press('Home');
    await page.keyboard.press('ArrowLeft');
    let c = await caret();
    assert.match(c.text, /^# Design notes/);
    assert.equal(c.col, c.len, 'end of the previous block');
    // Right at the end goes to the start of the next block, over the blank line.
    await page.keyboard.press('ArrowRight');
    c = await caret();
    assert.match(c.text, /The tree should feel/);
    assert.equal(c.col, 0);
    // A plain arrow inside a line still moves one character.
    await page.keyboard.press('ArrowRight');
    assert.equal((await caret()).col, 1);
    await ctx.close();
}

async function demoFolderNewNote(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    const today = await page.evaluate(() => { const d = new Date(); const p = (n) => String(n).padStart(2, '0'); return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())}`; });
    // Hover the folder: its New note button shows; click creates today's note inside it and opens it.
    const folder = page.locator('.row.folder', { hasText: 'Reading' });
    await folder.hover();
    await shot(page, 'folder-new-note-hover');
    await folder.locator('[aria-label="New note in Reading"]').click();
    await page.waitForSelector(`.note-title:has-text("${today}")`);
    assert.equal((await page.textContent('.note-title')).trim(), today);
    assert.ok(await page.locator('.row', { hasText: today }).count() >= 1, 'the note is in the tree');
    // A second one the same day gets a number.
    await folder.hover();
    await folder.locator('[aria-label="New note in Reading"]').click();
    await page.waitForSelector(`.note-title:has-text("${today} 2")`);
    await ctx.close();
}

async function demoSelectAll(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Marknote overhaul")');
    await page.click('.row:has-text("Design notes")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    const sel = () => page.evaluate(() => { const v = document.querySelector('.cm-content').cmTile.view; const m = v.state.selection.main; return v.state.sliceDoc(m.from, m.to); });
    await page.locator('.cm-line', { hasText: 'The tree should feel' }).first().click();
    await page.keyboard.press('Control+a');
    let t = await sel();
    assert.ok(!t.includes('# Design notes') && t.includes('The tree should feel') && t.includes('Keep the editor calm'), 'the title is left out');
    // Again: everything, the title too.
    await page.keyboard.press('Control+a');
    t = await sel();
    assert.ok(t.startsWith('# Design notes'), 'now the title is in');
    // From inside the title: everything at once.
    await page.locator('.cm-line', { hasText: 'Design notes' }).first().click();
    await page.keyboard.press('Control+a');
    assert.ok((await sel()).startsWith('# Design notes'));
    await ctx.close();
}

async function demoBlockHandles(browser, errors) {
    const ctx = await browser.newContext({ ...devices['Pixel 7'] });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Marknote overhaul")');
    await page.click('.row:has-text("Design notes")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    const lineText = () => page.locator('.cm-line').allTextContents();
    // Put the cursor in the last checklist item: its grip appears.
    const item = page.locator('.cm-line', { hasText: 'Mobile layout' });
    const box = await item.boundingBox();
    await page.touchscreen.tap(box.x + box.width - 20, box.y + box.height / 2);
    await page.waitForSelector('.cm-block-grip.visible');
    await shot(page, 'phone-block-grip');
    // Drag it above the first checklist item, with real touch events (once the
    // grip has finished gliding to this block).
    let grip = await page.locator('.cm-block-grip').boundingBox();
    for (let i = 0; i < 20; ++i) {
        await page.waitForTimeout(60);
        const again = await page.locator('.cm-block-grip').boundingBox();
        if (again.y === grip.y && again.x === grip.x) break;
        grip = again;
    }
    const first = await page.locator('.cm-line', { hasText: 'Menu bar or hamburger' }).boundingBox();
    const cdp = await ctx.newCDPSession(page);
    const touch = (type, x, y) => cdp.send('Input.dispatchTouchEvent', { type, touchPoints: type === 'touchEnd' ? [] : [{ x, y }] });
    const gx = grip.x + grip.width / 2;
    let gy = grip.y + grip.height / 2;
    await touch('touchStart', gx, gy);
    for (let i = 1; i <= 12; ++i) {
        gy -= (grip.y + grip.height / 2 - (first.y + 3)) / 12;
        await touch('touchMove', gx, gy);
        await page.waitForTimeout(20);
    }
    await page.waitForSelector('.cm-block-drop-line.visible');
    await page.waitForSelector('.cm-block-ghost');
    await shot(page, 'phone-block-drag');
    await touch('touchEnd', gx, gy);
    await page.waitForTimeout(200);
    let lines = (await lineText()).filter((t) => /layout|hamburger|dense/.test(t));
    assert.match(lines[0], /Mobile layout/, JSON.stringify(lines));
    // Tap the grip: Move down puts it back one place.
    await page.waitForSelector('.cm-block-grip.visible');
    await page.waitForTimeout(300);
    await page.locator('.cm-block-grip').tap();
    await page.waitForSelector('.cm-block-menu');
    await shot(page, 'phone-block-menu');
    await page.locator('.cm-block-menu button', { hasText: 'Move down' }).tap();
    lines = (await lineText()).filter((t) => /layout|hamburger|dense/.test(t));
    assert.match(lines[1], /Mobile layout/, JSON.stringify(lines));
    await ctx.close();
}

async function demoTodo(browser, errors) {
    const ctx = await browser.newContext({ ...devices['Pixel 7'] });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Trip to Lisbon")');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.todo-block');
    const openItems = () => page.locator('.todo-block > .todo-list .todo-text').allTextContents();
    assert.deepEqual(await openItems(), ['Book flights', 'Renew passport', 'Find a place near Alfama', 'Pack charger']);
    assert.equal(await page.locator('.due-chip.overdue').count(), 1);
    assert.equal(await page.locator('.due-chip.today').count(), 1);
    assert.equal(await page.locator('details.todo-done').evaluate((d) => d.open), false);
    await shot(page, 'phone-todo');

    // Ticking moves the item to the top of Done, dated today.
    await page.locator('.todo-item:has-text("Book flights") input.task').tap();
    await page.waitForSelector('summary:has-text("Done (3)")');
    assert.deepEqual(await openItems(), ['Renew passport', 'Find a place near Alfama', 'Pack charger']);
    await page.locator('details.todo-done > summary').tap();
    const doneItems = () => page.locator('details.todo-done .todo-text').allTextContents();
    assert.deepEqual(await doneItems(), ['Book flights', 'Ask for time off', 'Pick dates']);
    assert.match(await page.locator('details.todo-done .todo-item').first().textContent(), /✓ Today/);
    await shot(page, 'phone-todo-done');

    // Unticking puts it back at the bottom; the Done section stays open.
    await page.locator('details.todo-done .todo-item:has-text("Book flights") input.task').tap();
    await page.waitForSelector('summary:has-text("Done (2)")');
    assert.deepEqual((await openItems()).at(-1), 'Book flights');
    assert.equal(await page.locator('details.todo-done').evaluate((d) => d.open), true);

    // A due date from the picker.
    await page.locator('.todo-item:has-text("Find a place") .due-add').tap();
    await page.waitForSelector('.due-picker');
    await shot(page, 'phone-todo-picker');
    await page.locator('.due-picker button', { hasText: 'Tomorrow' }).tap();
    await page.waitForSelector('.todo-item:has-text("Find a place") .due-chip:has-text("Tomorrow")');

    // Order by due date.
    await page.locator('.todo-sort').tap();
    await page.waitForSelector('.todo-sort:has-text("By due date")');
    assert.deepEqual(await openItems(), ['Book flights', 'Renew passport', 'Find a place near Alfama', 'Pack charger']);

    // Add an item from the rendered view.
    await page.locator('input.todo-new').tap();
    await page.keyboard.type('Buy a guidebook');
    await page.keyboard.press('Enter');
    await page.waitForSelector('.todo-text:has-text("Buy a guidebook")');
    assert.equal(await page.evaluate(() => document.activeElement?.className), 'todo-new');

    // The editor: header, fold, chips; ticking there moves the item too.
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-todo-head');
    assert.equal(await page.locator('.cm-due.today').count(), 1);
    assert.equal(await page.locator('.cm-line:has-text("Ask for time off")').count(), 0);
    await page.locator('.cm-todo-done').tap();
    await page.waitForSelector('.cm-line:has-text("Ask for time off")');
    await shot(page, 'phone-todo-editor');
    await page.locator('.cm-line:has-text("Pack charger") input.cm-task').tap();
    await page.waitForSelector('.cm-todo-done:has-text("Done (3)")');
    const lines = (await page.locator('.cm-line').allTextContents()).map((t) => t.trim()).filter(Boolean);
    const doneAt = lines.findIndex((t) => /Pack charger/.test(t));
    assert.ok(doneAt > lines.findIndex((t) => /Buy a guidebook/.test(t)), JSON.stringify(lines));
    await ctx.close();
}

async function demoTodoDrag(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Trip to Lisbon")');
    // A second to-do block at the end, from the "/" menu.
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    await page.evaluate(() => {
        const s = document.querySelector('.cm-scroller');
        s.scrollTop = s.scrollHeight;
    });
    const box = await page.locator('.cm-scroller').boundingBox();
    await page.mouse.click(box.x + box.width / 2, box.y + box.height - 40);
    await page.keyboard.type('/to-do');
    await page.waitForSelector('.cm-tooltip-autocomplete');
    await page.keyboard.press('Enter');
    await page.keyboard.type('Buy euros');
    await setMode(page, 'Viewing');
    await page.waitForFunction(() => document.querySelectorAll('.todo-block').length === 2);
    const items = (n) => page.locator('.todo-block').nth(n).locator(':scope > .todo-list > li .todo-text').allTextContents();
    assert.deepEqual(await items(1), ['Buy euros']);

    const drag = async (from, to, below) => {
        const g = await from.boundingBox();
        const t = await to.boundingBox();
        await page.mouse.move(g.x + g.width / 2, g.y + g.height / 2);
        await page.mouse.down();
        await page.mouse.move(t.x + 40, t.y + t.height * (below ? 0.8 : 0.2), { steps: 10 });
        await page.waitForSelector('.todo-drop-line:not([hidden])');
        await shot(page, 'todo-drag');
        await page.mouse.up();
    };
    const row = (n, text) => page.locator('.todo-block').nth(n).locator(`:scope > .todo-list > li:has-text("${text}")`);
    // Hover shows the grip; drag "Pack charger" into the second list, below "Buy euros".
    await row(0, 'Pack charger').hover();
    await drag(row(0, 'Pack charger').locator('.todo-grip'), row(1, 'Buy euros').locator('.todo-row'), true);
    await page.waitForFunction(() => document.querySelectorAll('.todo-block')[1]?.querySelectorAll(':scope > .todo-list > li').length === 2);
    assert.deepEqual(await items(1), ['Buy euros', 'Pack charger']);
    assert.deepEqual(await items(0), ['Book flights', 'Renew passport', 'Find a place near Alfama']);
    // Within a list: "Find a place" to the top.
    await row(0, 'Find a place').hover();
    await drag(row(0, 'Find a place').locator('.todo-grip'), row(0, 'Book flights').locator('.todo-row'), false);
    await page.waitForFunction(() => document.querySelector('.todo-block .todo-text')?.textContent.startsWith('Find a place'));
    assert.deepEqual(await items(0), ['Find a place near Alfama', 'Book flights', 'Renew passport']);
    assert.equal(await page.locator('.todo-sort').first().textContent(), 'Manual order');
    await ctx.close();
}

async function demoDatabase(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    await page.click('.tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Reading list');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.type('\n/database');
    await page.waitForSelector('.cm-tooltip-autocomplete');
    await page.keyboard.press('Enter');
    // In the editor the block is the interactive table.
    await page.waitForSelector('.cm-db .db-view');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered .db-view');
    const source = async () => {
        await setMode(page, 'Editing');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-source');
        const text = (await page.locator('.cm-line').allTextContents()).join('\n');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await setMode(page, 'Viewing');
        await page.waitForSelector('.rendered .db-view');
        return text;
    };
    const rows = page.locator('.rendered .db-row');
    // Type in a cell; Tab moves on to the next one (after the note re-renders).
    await rows.first().locator('input.db-input').first().click();
    await page.keyboard.type('Dune');
    await page.keyboard.press('Tab');
    await page.waitForFunction(() => document.activeElement?.dataset.key === '0:1');
    await rows.first().locator('select').selectOption('Doing');
    await page.click('.rendered .db-new');
    await page.waitForFunction(() => document.querySelectorAll('.rendered .db-row').length === 2);
    await page.keyboard.type('Foundation');
    await page.keyboard.press('Enter'); // the last row: a new one, focused
    await page.waitForFunction(() => document.querySelectorAll('.rendered .db-row').length === 3 && document.activeElement?.dataset.key === '2:0');
    await page.keyboard.type('Hyperion');
    await page.keyboard.press('Tab');
    const hasValue = (v) => page.waitForFunction((t) => [...document.querySelectorAll('.rendered .db-row input')].some((i) => i.value === t), v);
    await hasValue('Hyperion');
    await rows.nth(2).locator('select').selectOption('Done');
    await rows.nth(2).locator('input[type=date]').fill('2026-12-24');
    // A number column, from the + header.
    await page.click('.rendered .db-table th.db-actions button');
    await page.click('.rendered .db-colhead:has-text("Column")');
    await page.locator('.db-colmenu select').selectOption('number');
    await page.locator('.db-colmenu input').fill('Pages');
    await page.locator('.db-colmenu input').press('Enter');
    await page.waitForSelector('.rendered .db-colhead:has-text("Pages")');
    await rows.nth(0).locator('input.db-number').fill('412');
    await rows.nth(0).locator('input.db-number').press('Enter');
    await rows.nth(1).locator('input.db-number').fill('255');
    await rows.nth(1).locator('input.db-number').press('Enter');
    await page.waitForFunction(() => [...document.querySelectorAll('.rendered input.db-number')].map((i) => i.value).join() === '412,255,');
    assert.match(await source(), /\| Name \| Status \| Date \| Pages \|\n\| --- \| --- \| --- \| ---: \|\n\| Dune \| Doing \|  \| 412 \|\n\| Foundation \|  \|  \| 255 \|\n\| Hyperion \| Done \| 2026-12-24 \|  \|/);

    // Group by status, sort by pages (descending): empty values last.
    await page.click('.rendered .db-tool:has-text("Group")');
    await page.click('.db-panel button:has-text("+ Group by")');
    await page.locator('.db-panel .db-cond select').first().selectOption('Status');
    await page.waitForSelector('.rendered .db-group');
    assert.deepEqual(await page.locator('.rendered .db-group-toggle').allTextContents(), ['▾Status Doing 1', '▾Status Done 1', '▾Status No Status 1']);
    await page.click('.rendered .db-tool:has-text("Group")');
    await page.click('.rendered .db-tool:has-text("Group")'); // closed and opened again: still grouped
    await page.click('.rendered .db-tool:has-text("Sort")');
    await page.click('.db-panel button:has-text("+ Sort")');
    // Nested filter: Pages > 300, or (Status is Done).
    await page.click('.rendered .db-tool:has-text("Filter")');
    await page.click('.db-panel button:has-text("+ Condition")');
    const cond = page.locator('.db-panel .db-cond').first();
    await cond.locator('select').first().selectOption('Pages');
    await cond.locator('select').nth(1).selectOption('gt');
    await cond.locator('input').fill('300');
    await cond.locator('input').press('Enter');
    await page.waitForSelector('.db-shown:has-text("1 of 3 rows")');
    await page.locator('.db-panel .db-fgroup-head select').first().selectOption('or');
    await page.click('.db-panel > .db-fgroup > .db-row-buttons button:has-text("+ Group")');
    const inner = page.locator('.db-panel .db-fgroup.nested .db-cond').first();
    await inner.locator('select').first().selectOption('Status');
    await inner.locator('select').nth(2).selectOption('Done');
    await page.waitForSelector('.db-shown:has-text("2 of 3 rows")');
    await shot(page, 'database');
    assert.deepEqual(await page.locator('.rendered .db-row td.type-text input').evaluateAll((els) => els.map((e) => e.value)), ['Dune', 'Hyperion']);
    const text = await source();
    assert.match(text, /"view":\{"filter":\{"or":\[\{"col":"Pages","op":"gt","value":"300"\},\{"and":\[\{"col":"Status","op":"is","value":"Done"\}\]\}\]\},"group":\["Status"\],"sort":\[\{"col":"Name","dir":"asc"\}\]\}/);
    // Enter on the last row shown adds a row (in its group) and moves there.
    await page.click('.rendered .db-tool:has-text("Filter")');
    await page.locator('.db-panel > .db-fgroup > .db-cond .db-x').click();
    await page.locator('.db-panel .db-fgroup.nested .db-fgroup-head .db-x').click();
    await page.waitForSelector('.db-shown:has-text("3 rows")');
    const textCell = (v) => page.locator('.rendered .db-row td.type-text input').nth(0).evaluate(() => 0).then(async () => {
        const i = await page.locator('.rendered .db-row td.type-text input').evaluateAll((els, t) => els.findIndex((e) => e.value === t), v);
        return page.locator('.rendered .db-row td.type-text input').nth(i);
    });
    await (await textCell('Hyperion')).click();
    await page.keyboard.press('Enter'); // the next row shown (the next group)
    await page.waitForFunction(() => document.activeElement?.dataset.key === '1:0'); // Foundation
    await page.keyboard.press('Enter'); // past the last row shown: a new row in its group
    await page.waitForFunction(() => document.querySelectorAll('.rendered .db-row').length === 4);
    assert.equal(await page.evaluate(() => document.activeElement?.dataset.key), '3:0');
    await page.keyboard.type('Ubik');
    await page.keyboard.press('Enter');
    await page.waitForFunction(() => document.querySelectorAll('.rendered .db-row').length === 5);
    assert.match(await source(), /\| Ubik \|  \|  \|  \|\n\|  \|  \|  \|  \|/);
    // Pasting cells copied from a spreadsheet fills across and down.
    await (await textCell('Dune')).click();
    await page.evaluate(() => {
        const dt = new DataTransfer();
        dt.setData('text/plain', 'Dune Messiah\tDoing\n2026-01-02\t\nChildren\tDone\n');
        document.activeElement.dispatchEvent(new ClipboardEvent('paste', { clipboardData: dt, bubbles: true, cancelable: true }));
    });
    await hasValue('Dune Messiah');
    const text2 = await source();
    assert.match(text2, /\| Dune Messiah \| Doing \|/);
    assert.match(text2, /\| Children \| Done \|/);

    // Renaming a column follows into the view.
    await page.click('.rendered .db-colhead:has-text("Status")');
    await page.locator('.db-colmenu input').fill('State');
    await page.locator('.db-colmenu input').press('Enter');
    await page.waitForSelector('.rendered .db-group-toggle:has-text("State")');
    assert.match(await source(), /"group":\["State"\]/);
    await ctx.close();
}

// Selects `word` (its n-th occurrence) in the rendered note, as a mouse would.
async function selectWord(page, word, n = 0) {
    await page.evaluate(([w, k]) => {
        const art = document.querySelector('.rendered');
        const walker = document.createTreeWalker(art, NodeFilter.SHOW_TEXT);
        let seen = 0;
        for (let t = walker.nextNode(); t; t = walker.nextNode()) {
            let i = t.data.indexOf(w);
            while (i >= 0) {
                if (seen++ === k) {
                    const r = document.createRange();
                    r.setStart(t, i);
                    r.setEnd(t, i + w.length);
                    const sel = window.getSelection();
                    sel.removeAllRanges();
                    sel.addRange(r);
                    art.dispatchEvent(new MouseEvent('mouseup', { bubbles: true }));
                    return;
                }
                i = t.data.indexOf(w, i + 1);
            }
        }
        throw new Error('not found: ' + w);
    }, [word, n]);
}

async function demoReview(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    await page.click('.tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Launch plan');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.type('\nThe launch is on Friday and the budget is 40k.\n\nShip the **beta** build first, then the beta notes.\n');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered p');
    const source = async () => {
        await setMode(page, 'Editing');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-source');
        const text = (await page.locator('.cm-line').allTextContents()).join('\n');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await setMode(page, 'Viewing');
        await page.waitForSelector('.rendered p');
        return text;
    };

    // A comment on a word selected in the rendered note, via the bubble.
    await selectWord(page, '40k');
    await page.click('.rv-bubble button:has-text("Comment")');
    await page.waitForFunction(() => document.activeElement?.classList.contains('rv-name')); // focused first: no name yet
    await page.fill('.rv-composer .rv-name', 'Ann');
    await page.fill('.rv-composer textarea', 'Is this confirmed?');
    await page.click('.rv-composer button[type=submit]');
    await page.waitForSelector('.rendered mark.rv-anchor');
    assert.equal(await page.textContent('.rendered mark.rv-anchor'), '40k');
    await page.waitForSelector('.rv-thread .rv-author:has-text("Ann")');

    // A suggested replacement: the second "beta" (plain text, in the same paragraph as a bold one).
    await selectWord(page, 'beta', 1);
    await page.click('.rv-bubble button:has-text("Suggest")');
    await page.fill('.rv-composer input[aria-label="Replace with"]', 'release');
    await page.click('.rv-composer button[type=submit]');
    await page.waitForSelector('.rendered ins.rv-ins');
    assert.equal(await page.textContent('.rendered del.rv-del'), 'beta');
    assert.equal(await page.textContent('.rendered ins.rv-ins'), 'release');
    assert.equal(await page.textContent('.rendered strong'), 'beta'); // the bold one untouched
    // Another, to reject: "Friday" → "Monday".
    await selectWord(page, 'Friday');
    await page.click('.rv-bubble button:has-text("Suggest")');
    await page.fill('.rv-composer input[aria-label="Replace with"]', 'Monday');
    await page.click('.rv-composer button[type=submit]');
    await page.waitForFunction(() => document.querySelectorAll('.rv-suggestion').length === 2);
    assert.equal(await page.textContent('.rv-toggle .badge'), '3');
    await shot(page, 'review-panel');

    let text = await source();
    assert.match(text, /\{==40k==\}\{#c[a-z0-9]{8}\}/);
    assert.match(text, /\{--beta--\}\{#(s[a-z0-9]{8})\}\{\+\+release\+\+\}\{#\1\} notes/);
    assert.match(text, /<!-- marknote-review \{"comments":/);

    // Reply, accept one suggestion, reject the other, resolve the thread.
    await page.fill('.rv-thread .rv-reply input', 'Yes, signed off.');
    await page.press('.rv-thread .rv-reply input', 'Enter');
    await page.waitForSelector('.rv-thread .rv-post:nth-child(3)');
    await page.locator('.rv-suggestion', { hasText: 'release' }).getByRole('button', { name: 'Accept' }).click();
    await page.waitForFunction(() => document.querySelectorAll('.rv-suggestion').length === 1);
    await page.locator('.rv-suggestion').getByRole('button', { name: 'Reject' }).click();
    await page.waitForFunction(() => !document.querySelector('.rv-suggestion'));
    await page.getByRole('button', { name: 'Resolve' }).click();
    await page.waitForSelector('.rendered mark.rv-anchor.rv-resolved');
    text = await source();
    assert.match(text, /The launch is on Friday and the budget is \{==40k==\}/);
    assert.match(text, /then the release notes\./);
    assert.match(text, /"status":"resolved"/);
    assert.doesNotMatch(text, /"suggestions"/);

    // In the editor: select with the keyboard, comment from the format bar.
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-live');
    // The data line is hidden in live mode.
    assert.equal(await page.locator('.cm-line', { hasText: 'marknote-review' }).count(), 0);
    await page.locator('.cm-line', { hasText: 'Ship the' }).click();
    await page.keyboard.press('Home');
    for (let i = 0; i < 4; ++i) await page.keyboard.press('Shift+ArrowRight');
    await page.click('.format-tab:has-text("Review")');
    await page.click('.format-bar .text-tool:has-text("Comment")');
    await page.fill('.rv-composer textarea', 'Who ships it?');
    await page.keyboard.press('Control+Enter');
    await page.waitForSelector('.cm-rv-anchor');
    await shot(page, 'review-editor');
    await setMode(page, 'Viewing');
    await page.waitForFunction(() => [...document.querySelectorAll('.rendered mark.rv-anchor')].some((m) => m.textContent === 'Ship'));
    await shot(page, 'review-rendered');
    await ctx.close();
}

async function demoGoogleDoc(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    await page.click('.tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Shared plan');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.insertText('\nThe launch is on **Friday** and the budget is 40k.\n\n- Book the room\n- Order lunch\n');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered p');
    // Publish from the comments panel.
    await page.click('.rv-toggle');
    await page.click('.rv-gdoc button:has-text("Share as Google Doc")');
    await page.waitForSelector('.rv-gdoc.linked .rv-gdoc-state.synced');
    const docId = await page.evaluate(() => [...window.marknoteDemo.docs.docs.keys()][0]);
    // Published: the Doc's link and its sharing settings.
    await page.waitForSelector('.dialog .share-doc-url');
    assert.match(await page.inputValue('.share-doc-url'), new RegExp(`/document/d/${docId}/edit`));
    await shot(page, 'gdoc-share-dialog');
    await page.getByRole('button', { name: 'Done', exact: true }).click();
    await page.waitForSelector('.dialog', { state: 'detached' });
    const docText = () => page.evaluate((id) => window.marknoteDemo.docs.text(id), docId);
    assert.equal(await docText(), 'Shared plan\nThe launch is on Friday and the budget is 40k.\nBook the room\nOrder lunch\n');
    assert.match(await page.getAttribute('.rv-gdoc-link', 'href'), new RegExp(`/document/d/${docId}/edit`));

    // Ben, in Google Docs: a comment, a suggested replacement, and a typed edit.
    await page.evaluate(async (id) => {
        const docs = window.marknoteDemo.docs;
        await docs.as('Ben', async () => {
            let at = docs.indexOf(id, '40k');
            await docs.batchUpdate(id, [{ insertComment: { content: 'Is this confirmed?', range: { startIndex: at, endIndex: at + 3 } } }]);
            at = docs.indexOf(id, 'Friday');
            await docs.batchUpdate(id, [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 6 } } }], { writeMode: 'SUGGEST' });
            await docs.batchUpdate(id, [{ insertText: { location: { index: at }, text: 'Monday' } }], { writeMode: 'SUGGEST' });
            at = docs.indexOf(id, 'lunch') + 5;
            await docs.batchUpdate(id, [{ insertText: { location: { index: at }, text: ' for 12' } }]);
        });
    }, docId);
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    await page.waitForSelector('.rv-thread .rv-author:has-text("Ben")');
    // The replacement is one suggestion (Google joins touching ones by the same person), with both words.
    await page.waitForFunction(() => document.querySelectorAll('.rv-suggestion').length === 1);
    assert.match(await page.textContent('.rv-suggestion'), /Friday[\s\S]*Monday|Monday[\s\S]*Friday/);
    await page.waitForFunction(() => document.querySelector('.rendered')?.textContent.includes('Order lunch for 12'));
    assert.equal(await page.textContent('.rendered mark.rv-anchor'), '40k');
    await shot(page, 'gdoc-panel');

    // In Marknote: reply, accept the suggestion; both reach the Doc.
    await page.fill('.rv-thread .rv-reply input', 'Yes, signed off.');
    await page.press('.rv-thread .rv-reply input', 'Enter');
    await page.locator('.rv-suggestion').getByRole('button', { name: /^Accept/ }).click();
    await page.waitForFunction(() => !document.querySelector('.rv-suggestion'));
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    await page.waitForFunction(async (id) => {
        const d = window.marknoteDemo.docs;
        const j = await d.get(id);
        return d.committedText(id).includes('on Monday and') && j.comments[0]?.replies?.some((r) => r.content === 'Yes, signed off.');
    }, docId);
    // Ben resolves the thread in Google Docs: resolved here.
    await page.evaluate(async (id) => {
        const docs = window.marknoteDemo.docs;
        const j = await docs.get(id);
        await docs.as('Ben', () => docs.batchUpdate(id, [{ addCommentReply: { commentId: j.comments[0].commentId, post: { content: 'Great', commentAction: 'RESOLVE' } } }]));
    }, docId);
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    await page.waitForSelector('.rendered mark.rv-anchor.rv-resolved');

    // Typing in Marknote reaches the Doc on its own (the sync after edits).
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-live');
    await page.locator('.cm-line', { hasText: 'Book the room' }).click();
    await page.keyboard.press('End');
    await page.keyboard.type(' at noon');
    await page.waitForFunction(async (id) => window.marknoteDemo.docs.committedText(id).includes('Book the room at noon'), docId, { timeout: 15000 });
    // What Ben types over and under the caret comes in around it, and Ctrl+Z is for what was typed here.
    await page.waitForSelector('.rv-gdoc.linked .rv-gdoc-state.synced');
    await page.evaluate(async (id) => {
        const docs = window.marknoteDemo.docs;
        await docs.as('Ben', async () => {
            await docs.batchUpdate(id, [{ insertText: { location: { index: docs.indexOf(id, 'launch') }, text: 'big ' } }]);
            await docs.batchUpdate(id, [{ insertText: { location: { index: docs.indexOf(id, 'lunch') }, text: 'early ' } }]);
        });
    }, docId);
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    await page.waitForFunction(() => /big launch[\s\S]*early lunch/.test(document.querySelector('.cm-content').cmTile.view.state.doc.toString()));
    assert.match(await edited(page), /- Book the room at noon‸\n/);
    await page.locator('.cm-content').focus();
    await page.keyboard.press('Control+z');
    assert.match(await edited(page), /big launch[\s\S]*- Book the room[ atnoo]*‸\n- Order early lunch/);
    assert.doesNotMatch(await edited(page), /at noon/);
    await page.keyboard.press('Control+Shift+z');
    assert.match(await edited(page), /big launch[\s\S]*- Book the room at noon‸\n- Order early lunch/);
    // A new paragraph at the end, still empty when a sync ends.
    await page.keyboard.press('Control+End');
    await page.keyboard.press('Enter');
    await page.keyboard.press('Enter');
    await page.waitForTimeout(200);
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    await page.waitForFunction(() => document.querySelector('.rv-gdoc.linked .rv-gdoc-state.synced'));
    await page.waitForTimeout(500);
    await page.locator('.cm-content').focus();
    await page.keyboard.type('See you');
    assert.match(await edited(page), /lunch[^\n]*\n\nSee you‸\n\n@\n$/);
    await page.waitForFunction(async (id) => window.marknoteDemo.docs.committedText(id).includes('See you'), docId, { timeout: 15000 });
    await setMode(page, 'Viewing');
    await page.waitForFunction(() => document.querySelector('.rendered')?.textContent.includes('Book the room at noon'));
    await page.waitForTimeout(3000); // a sync after leaving the editor keeps it
    assert.match(await page.textContent('.rendered'), /Book the room at noon/);
    await shot(page, 'gdoc-synced');
    await ctx.close();
}

async function demoGoogleDocMenu(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    // From the note list's ⋮ (the note is not open yet).
    await page.locator('.row', { hasText: 'Recipes' }).hover();
    await page.click('[aria-label="Actions for Recipes"]');
    await page.getByRole('menuitem', { name: 'Share as Google Doc…' }).click();
    await page.getByRole('button', { name: 'Share', exact: true }).click();
    await page.waitForSelector('.rv-gdoc.linked .rv-gdoc-state.synced');
    assert.match(await page.textContent('.note-title'), /Recipes/);
    // Published: a dialog with the link and a button to the sharing settings.
    await page.waitForSelector('.dialog .share-doc-url');
    const url = await page.inputValue('.share-doc-url');
    assert.match(url, /\/document\/d\/.+\/edit/);
    await ctx.route('https://docs.google.com/**', (route) => route.fulfill({ status: 200, contentType: 'text/html', body: '<title>Doc</title>' }));
    const popup = ctx.waitForEvent('page');
    await page.getByRole('button', { name: 'Open Sharing Settings' }).click();
    const tab = await popup;
    await tab.waitForLoadState();
    assert.equal(tab.url(), url);
    await tab.close();
    await page.getByRole('button', { name: 'Done', exact: true }).click();
    // Linked: the note's ⋮ now shows the same dialog.
    await page.click('.note-panel .toolbar [aria-label="Note actions"]');
    await page.waitForSelector('[role="menuitem"]:has-text("Share Linked Google Doc")');
    assert.equal(await page.locator('[role="menuitem"]:has-text("Show Markdown File in Google Drive")').count(), 0); // hidden in the demo
    assert.equal(await page.locator('[role="menuitem"]:has-text("Share as Google Doc")').count(), 0);
    // Copy Google Doc Link, from the same menu.
    await page.keyboard.press('Escape').catch(() => {});
    await ctx.grantPermissions(['clipboard-read', 'clipboard-write']);
    await page.getByRole('menuitem', { name: 'Copy Google Doc Link' }).click();
    await page.waitForSelector('.toast:has-text("Google Doc link copied")');
    assert.equal(await page.evaluate(() => navigator.clipboard.readText()), url);
    await page.click('.note-panel .toolbar [aria-label="Note actions"]');
    await page.getByRole('menuitem', { name: /Share Linked Google Doc/ }).click();
    assert.equal(await page.inputValue('.share-doc-url'), url);
    await ctx.close();
}

async function demoEditingMarkers(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1600, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    await page.click('.tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Markers');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    // A suggestion written in the source view.
    await page.getByRole('button', { name: 'Source', exact: true }).click();
    await page.waitForSelector('.cm-source');
    await page.locator('.cm-line').first().click();
    await page.keyboard.press('Control+End');
    await page.keyboard.insertText('\n\nPlan B{++ new++}{#s1}\n');
    const raw = async () => {
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-source');
        const t = (await page.locator('.cm-line').allTextContents()).join('\n');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-live');
        return t;
    };
    await page.getByRole('button', { name: 'Source', exact: true }).click();
    await page.waitForSelector('.cm-live');
    // Editing (live): the syntax is hidden, even on the line with the caret.
    const line = page.locator('.cm-line', { hasText: 'Plan' });
    await line.click();
    assert.equal((await line.textContent()).trim(), 'Plan B new');
    // Backspace at the end deletes the suggestion's last letter, not its syntax; typing goes into it.
    await page.keyboard.press('End');
    await page.keyboard.press('Backspace');
    await page.keyboard.type('at');
    assert.match(await raw(), /Plan B\{\+\+ neat\+\+\}\{#s1\}/);
    // Deleting all of its text removes the marker.
    await line.click();
    await page.keyboard.press('End');
    for (let i = 0; i < 5; ++i) await page.keyboard.press('Backspace');
    assert.match(await raw(), /\nPlan B\n|\nPlan B$/);
    // Ctrl+F opens the note's search even when the focus is outside the text.
    await page.click('.note-title');
    await page.keyboard.press('Control+f');
    await page.waitForSelector('.cm-search');
    await ctx.close();
}

async function demoVersionHistory(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1360, height: 820 }, deviceScaleFactor: 1 });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Weekly sync")');
    await setMode(page, 'Editing');
    const id = await page.evaluate(() => window.marknoteDemo.drive.findByPath('Marknote/Projects/Weekly sync.md').id);
    const onDrive = () => page.evaluate((i) => window.marknoteDemo.drive.nodes.get(i).content, id);
    const original = await onDrive();
    await page.click('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.type('\n4. Demo the web app');
    for (let i = 0; i < 40 && !/Demo the web app/.test(await onDrive()); ++i) await page.waitForTimeout(150);
    assert.match(await onDrive(), /4\. Demo the web app/);

    // The desktop changes another line meanwhile: the next save merges it into the editor.
    await page.evaluate((i) => {
        const d = window.marknoteDemo.drive;
        d.externalEdit(i, d.nodes.get(i).content.replace('1. Status', '1. Status round'), { user: 'Alex (desktop)' });
    }, id);
    await page.keyboard.type(' together');
    await page.waitForSelector('.toast:has-text("both changes are in it")');
    await page.waitForFunction(() => document.querySelector('.cm-content').textContent.includes('Status round'));
    assert.match(await page.textContent('.cm-content'), /Demo the web app together/);
    assert.match(await onDrive(), /1\. Status round[\s\S]*Demo the web app together/);

    // Version History, from the note's menu.
    await page.click('.note-panel .toolbar [aria-label="Note actions"]');
    await page.getByRole('menuitem', { name: 'Version History…' }).click();
    await page.waitForSelector('.history-dialog .history-item');
    const sources = await page.locator('.history-item .history-source').allTextContents();
    assert.ok(sources.some((t) => t.includes('Google Drive · Alex (desktop)')), sources.join(' | '));
    assert.ok(sources.some((t) => t.startsWith('This device')), sources.join(' | '));
    // The oldest version is the note as it was: its changes against the current text.
    await page.locator('.history-item').last().click();
    await page.waitForSelector('.history-diff .diff-del');
    assert.match(await page.textContent('.history-diff'), /Demo the web app together/);
    if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'history-web.png') });
    await page.getByRole('button', { name: 'Text', exact: true }).click();
    assert.equal((await page.textContent('.history-text')).trim(), original.trim());
    await page.getByRole('button', { name: 'Restore', exact: true }).click();
    await page.waitForSelector('.history-dialog', { state: 'detached' });
    await page.waitForSelector('.toast:has-text("Restored the version")');
    for (let i = 0; i < 40 && (await onDrive()) !== original; ++i) await page.waitForTimeout(150);
    assert.equal(await onDrive(), original);
    await page.waitForFunction(() => !document.querySelector('.cm-content').textContent.includes('Demo the web app'));
    // Undoable: the text before restoring is a version too.
    await page.click('.note-panel .toolbar [aria-label="Note actions"]');
    await page.getByRole('menuitem', { name: 'Version History…' }).click();
    await page.waitForSelector('.history-item:has-text("Before restoring a version")');
    await page.getByRole('button', { name: 'Close', exact: true }).last().click();
    await ctx.close();
}

/** The content of a note file in the demo's fake Drive (null when there is none). */
const driveText = (page, name) => page.evaluate((n) => [...window.marknoteDemo.drive.nodes.values()].find((f) => f.name === n && !f.trashed)?.content ?? null, name);
const waitDrive = (page, name, re) => page.waitForFunction(([n, src]) => new RegExp(src).test([...window.marknoteDemo.drive.nodes.values()].find((f) => f.name === n && !f.trashed)?.content ?? ''), [name, re.source], { timeout: 8000 });

async function demoActions(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1360, height: 820 }, deviceScaleFactor: 1 });
    const page = await ctx.newPage();
    watch(page, errors);
    const SHOT = '/tmp/claude-0/-home-user-marknote/cec10070-ea95-5b31-8516-b1fa9bf8e04b/scratchpad/';
    const shotTo = (name) => page.screenshot({ path: SHOT + name + '.png' });
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.waitForSelector('.tree .row:has-text("Trip to Lisbon")');
    const titles = () => page.locator('.tree .row:not(.folder) .row-title').allTextContents();
    assert.ok(!(await titles()).includes('Inbox'), 'no Inbox yet');

    // A note with a list of its own, written into the fake Drive (the app lists it when the notebook is opened).
    await page.evaluate(() => {
        const drive = window.marknoteDemo.drive;
        const projects = [...drive.nodes.values()].find((n) => n.name === 'Projects');
        drive.add(projects.id, 'Plans.md', 'text/markdown', '---\nid: 01PLANSNOTE00000000000000\ncreated: 2026-12-01T09:00:00\n---\n\n# Plans\n\nCaptured below:\n\n## Errands\n\n<!-- marknote-todo -->\n- [ ] Pay rent\n');
    });
    await page.click('.notebook:has-text("Personal")');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.tree .row:has-text("Plans")');
    await page.waitForSelector('.cm-todo-head');
    await page.click('.cm-line:has-text("Captured below")');
    await page.keyboard.press('End');
    await page.keyboard.type('\n/action');
    await page.waitForSelector('.cm-tooltip-autocomplete li:has-text("Action…")');
    await page.keyboard.press('Enter');
    // /action: the dialog (text, due date, destination: Inbox by default).
    await page.waitForSelector('.dialog[aria-label="New Action"]');
    assert.equal(await page.locator('.dialog [aria-label="Destination"]').textContent().then((t) => t.trim()), 'Inbox ▾');
    await page.fill('.dialog input[aria-label="Text"]', 'Call Sam');
    await page.click('.dialog [aria-label="Due date"]');
    await page.click('.due-picker button:has-text("Tomorrow")');
    await page.waitForSelector('.dialog [aria-label="Due date"]:has-text("Tomorrow")');
    await shotTo('action-dialog');
    // Escape closes the dropdown first, not the dialog.
    await page.click('.dialog [aria-label="Destination"]');
    await page.waitForSelector('.dest-picker');
    const options = await page.locator('.dest-picker .sheet-label').allTextContents();
    assert.match(options[0], /^Inbox/);
    assert.ok(options.some((o) => /^Plans › Errands1 open$/.test(o)), JSON.stringify(options));
    assert.ok(options.some((o) => /^Trip to Lisbon › to-do list 1/.test(o)), JSON.stringify(options));
    await shotTo('action-destination');
    await page.keyboard.press('Escape');
    await page.waitForSelector('.dest-picker', { state: 'detached' });
    assert.equal(await page.locator('.dialog[aria-label="New Action"]').count(), 1);
    await page.click('.dialog button.primary');
    await page.waitForSelector('.dialog', { state: 'detached' });

    // The card, and the Inbox that now exists with the row at the bottom.
    await page.waitForSelector('.cm-action .action-text:has-text("Call Sam")');
    assert.equal(await page.locator('.cm-action .action-dest').textContent().then((t) => t.trim()), 'Inbox ▾');
    assert.equal(await page.locator('.cm-action .due-chip').textContent(), '📅 Tomorrow');
    await page.waitForSelector('.tree .row:has-text("Inbox")');
    const inbox = await driveText(page, 'Inbox.md');
    assert.match(inbox, /^---\nid: [0-9A-Z]{26}\ncreated: [^\n]+\ninbox: true\n---\n\n# Inbox\n\n<!-- marknote-todo -->\n- \[ \] Call Sam 📅 \d{4}-\d\d-\d\d \^[a-z0-9]{4}\n$/);
    const rowId = /\^([a-z0-9]{4})\n$/.exec(inbox)[1];
    await waitDrive(page, 'Plans.md', /marknote-action/);
    assert.match(await driveText(page, 'Plans.md'), new RegExp(`<!-- marknote-action \\{"id":"${rowId}","to":"[0-9A-Z]{26}"\\} -->`));

    // A second capture into a list of the same note: one save, row at the bottom of the list.
    await page.click('.cm-line:has-text("Captured below")');
    await page.keyboard.press('End');
    await page.keyboard.type('\n/action');
    await page.waitForSelector('.cm-tooltip-autocomplete li:has-text("Action…")');
    await page.keyboard.press('Enter');
    await page.fill('.dialog input[aria-label="Text"]', 'Buy stamps');
    await page.click('.dialog [aria-label="Destination"]');
    await page.click('.dest-picker .sheet-item:has-text("Plans › Errands")');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-action .action-text:has-text("Buy stamps")');
    await page.waitForSelector('.cm-action:has-text("Plans › Errands")');
    await waitDrive(page, 'Plans.md', /Buy stamps/);
    assert.match(await driveText(page, 'Plans.md'), /- \[ \] Pay rent\n- \[ \] Buy stamps \^[a-z0-9]{4}\n/);
    assert.equal(await page.locator('.cm-line:has-text("Buy stamps")').count(), 1, 'the row is in the list (shown in the editor)');

    // A card whose list is in this very note edits the editor's text (Buy stamps is in "Errands" below).
    const stamps = page.locator('.cm-action', { hasText: 'Buy stamps' });
    await stamps.locator('.action-check').click();
    await page.waitForSelector('.cm-todo-done:has-text("Done (1)")');
    await page.waitForSelector('.cm-action.checked:has-text("Buy stamps")');
    await stamps.locator('.action-check').click();
    await page.waitForFunction(() => !document.querySelector('.cm-todo-done:not(:empty)')?.textContent.includes('Done'));
    await page.waitForSelector('.cm-action:not(.checked):has-text("Buy stamps")');
    await waitDrive(page, 'Plans.md', /- \[ \] Pay rent\n- \[ \] Buy stamps \^[a-z0-9]{4}\n/);

    // Edits on the card show in the list (the Inbox note), and edits in the list show on the card.
    const sam = page.locator('.cm-action', { hasText: 'Call Sam' });
    await sam.locator('.action-text').click();
    await page.fill('.cm-action .action-edit', 'Call Sam Jones');
    await page.keyboard.press('Enter');
    await waitDrive(page, 'Inbox.md', /- \[ \] Call Sam Jones 📅 \d{4}-\d\d-\d\d \^/);
    await page.waitForSelector('.cm-action .action-text:has-text("Call Sam Jones")');
    await sam.locator('.action-check').click();
    await waitDrive(page, 'Inbox.md', /Done \(1\)[\s\S]*- \[x\] Call Sam Jones 📅 \d{4}-\d\d-\d\d ✅ \d{4}-\d\d-\d\d \^/);
    await page.waitForSelector('.cm-action.checked');
    await sam.locator('.action-check').click();
    await waitDrive(page, 'Inbox.md', /^(?![\s\S]*Done)[\s\S]*- \[ \] Call Sam Jones/);
    await page.waitForSelector('.cm-action:not(.checked):has-text("Call Sam Jones")');
    await sam.locator('.due-chip').click();
    await page.click('.due-picker button:has-text("Next week")');
    await page.waitForFunction(() => !/Tomorrow/.test(document.querySelector('.cm-action .due-chip')?.textContent ?? ''));
    await shotTo('action-cards-editor');

    // The row in its list: open it from the card, edit there, come back.
    await sam.locator('.action-open').click();
    await page.waitForFunction(() => document.querySelector('.note-title')?.textContent === 'Inbox');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.todo-item:has-text("Call Sam Jones")');
    assert.equal(await page.locator('.todo-item').count(), 1);
    assert.ok(!(await page.locator('.rendered').textContent()).includes('^'), 'the id is not shown');
    await page.locator('.todo-item:has-text("Call Sam Jones") input.task').click();
    await page.waitForSelector('summary:has-text("Done (1)")');
    await page.locator('.tree .row:has-text("Plans")').click();
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered .action-card.checked');
    assert.equal(await page.locator('.rendered .action-card').count(), 2);
    await shotTo('action-cards-rendered');
    // Ticking it on the card (rendered view) moves it back.
    await page.locator('.rendered .action-card:has-text("Call Sam Jones") .action-check').click();
    await waitDrive(page, 'Inbox.md', /^(?![\s\S]*Done)[\s\S]*- \[ \] Call Sam Jones/);
    await page.waitForSelector('.rendered .action-card:not(.checked):has-text("Call Sam Jones")');

    // The destination dropdown moves the row to another list; the Inbox is hidden again once empty.
    await page.locator('.rendered .action-card:has-text("Call Sam Jones") .action-dest').click();
    await page.click('.dest-picker .sheet-item:has-text("Trip to Lisbon")');
    await waitDrive(page, 'Trip to Lisbon.md', /- \[ \] Pack charger 📅 [^\n]*\n- \[ \] Call Sam Jones 📅 \d{4}-\d\d-\d\d \^/);
    await page.waitForSelector('.rendered .action-card:has-text("Trip to Lisbon › to-do list 1")');
    await waitDrive(page, 'Plans.md', new RegExp(`"id":"${rowId}"`));
    assert.doesNotMatch(await driveText(page, 'Inbox.md'), /Call Sam/);
    await page.waitForFunction(() => ![...document.querySelectorAll('.tree .row-title')].some((t) => t.textContent === 'Inbox'));
    assert.ok(!(await titles()).includes('Inbox'), 'the empty Inbox is hidden again');
    // ... but it is still in the dropdown, first.
    await page.locator('.rendered .action-card:has-text("Call Sam Jones") .action-dest').click();
    assert.match((await page.locator('.dest-picker .sheet-label').allTextContents())[0], /^Inbox/);
    await page.keyboard.press('Escape');
    // Deleting the row in the list leaves the card "not found", with a Remove button.
    await page.locator('.tree .row:has-text("Trip to Lisbon")').click();
    await setMode(page, 'Editing');
    await page.click('.cm-line:has-text("Call Sam Jones")');
    await page.keyboard.press('Home');
    await page.keyboard.press('Shift+End');
    await page.keyboard.press('Backspace');
    await page.keyboard.press('Backspace');
    await waitDrive(page, 'Trip to Lisbon.md', /^(?![\s\S]*Call Sam)/);
    await page.locator('.tree .row:has-text("Plans")').click();
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered .action-card[data-state="no-row"]:has-text("Action not found")');
    await shotTo('action-not-found');
    // The other card still works, and Remove deletes just the card.
    assert.equal(await page.locator('.rendered .action-card[data-state="ok"]').count(), 1);
    await page.click('.rendered .action-card[data-state="no-row"] .action-remove');
    await waitDrive(page, 'Plans.md', /^(?![\s\S]*marknote-action \{"id":"[a-z0-9]{4}","to":"[0-9A-Z]{26}"\}[\s\S]*marknote-action)/);
    await page.waitForFunction(() => document.querySelectorAll('.rendered .action-card').length === 1);
    assert.match(await driveText(page, 'Trip to Lisbon.md'), /Pack charger/, 'the list is untouched by removing a card');
    await ctx.close();
}

async function demoPages(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1400, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    await page.click('.tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Launch');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    await page.keyboard.press('Control+End');
    // ":" offers emoji; Enter picks one. ":tada:" typed in full becomes 🎉.
    await page.keyboard.type('\nGo :fir');
    await page.waitForSelector('.cm-tooltip-autocomplete li:has-text(":fire:")');
    await page.keyboard.press('Enter');
    await page.keyboard.type(' and :tada: ');
    await page.waitForFunction(() => document.querySelector('.cm-content').textContent.includes('Go 🔥 and 🎉'));
    // /page: a new sub-page, linked from here.
    await page.keyboard.press('Enter');
    await page.keyboard.press('Enter');
    await page.keyboard.type('/page');
    await page.waitForSelector('.cm-tooltip-autocomplete li:has-text("Page…")');
    await page.keyboard.press('Enter');
    await page.fill('.dialog input[type="search"]', 'Budget');
    await page.click('.dialog .new-subpage');
    await page.waitForSelector('.dialog', { state: 'detached' });
    await page.waitForFunction(() => document.querySelector('.cm-content').textContent.includes('Budget'));
    // The tree: Launch has a sub-page, Budget, under it (the folder is not shown).
    const launch = page.locator('.tree .row', { hasText: 'Launch' });
    await launch.locator('.twisty-button').click();
    await page.waitForSelector('.tree .row:has-text("Budget")');
    assert.equal(await page.locator('.tree .row.folder', { hasText: 'Launch' }).count(), 0);
    const depth = (r) => r.evaluate((el) => getComputedStyle(el).getPropertyValue('--depth').trim());
    assert.equal(await depth(page.locator('.tree .row', { hasText: 'Budget' })), '1');
    // The rendered note shows a page chip that opens the sub-page.
    await setMode(page, 'Viewing');
    const chip = page.locator('.rendered a.page-chip', { hasText: 'Budget' });
    await chip.waitFor();
    assert.equal(await chip.evaluate((a) => a.classList.contains('missing')), false);
    await shot(page, 'page-chip');
    await chip.click();
    await page.waitForFunction(() => document.querySelector('.note-title')?.textContent === 'Budget');
    // Renaming the parent takes its sub-pages folder along; the link still resolves (same folder name).
    await page.locator('.tree .row', { hasText: 'Launch' }).locator('.row-menu').click();
    await page.getByRole('menuitem', { name: 'Rename…' }).click();
    await page.fill('.dialog input', 'Launch plan');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.tree .row:has-text("Launch plan")');
    await page.waitForSelector('.tree .row:has-text("Budget")');
    const names = await page.evaluate(() => [...window.marknoteDemo.drive.nodes.values()].filter((f) => !f.trashed).map((f) => f.name));
    assert.ok(names.includes('Launch plan') && !names.includes('Launch'), 'the folder was renamed too');
    // Dropping a note onto a note makes it a sub-page.
    {
        const a = await page.locator('.tree .row', { hasText: 'Recipes' }).boundingBox();
        const b = await page.locator('.tree .row', { hasText: 'Launch plan' }).boundingBox();
        await page.mouse.move(a.x + 60, a.y + a.height / 2);
        await page.mouse.down();
        await page.mouse.move(a.x + 80, a.y + a.height / 2 + 10, { steps: 3 });
        await page.mouse.move(b.x + 80, b.y + b.height / 2, { steps: 8 });
        await page.mouse.up();
        await page.waitForSelector('.toast:has-text("Moved “Recipes” under “Launch plan”")');
        await page.waitForFunction(() => getComputedStyle([...document.querySelectorAll('.tree .row')].find((r) => r.textContent.includes('Recipes'))).getPropertyValue('--depth').trim() === '1');
    }
    // Deleting the parent says how many sub-pages go with it.
    await page.locator('.tree .row', { hasText: 'Launch plan' }).locator('.row-menu').click();
    await page.getByRole('menuitem', { name: 'Delete Note…' }).click();
    await page.waitForSelector('.dialog:has-text("its 2 sub-pages")');
    await page.click('.dialog button.danger');
    await page.waitForSelector('.tree .row:has-text("Budget")', { state: 'detached' });
    await ctx.close();
}

async function demoDbRows(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    await page.click('.tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Rows');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.type('\n/database');
    await page.waitForSelector('.cm-tooltip-autocomplete');
    await page.keyboard.press('Enter');
    await page.waitForSelector('.cm-db .db-view');
    await setMode(page, 'Viewing');
    const rows = page.locator('.rendered .db-row');
    const count = (n) => page.waitForFunction((k) => document.querySelectorAll('.rendered .db-row').length === k, n);
    await rows.first().locator('input.db-input').first().click();
    await page.keyboard.type('Alpha');
    await page.keyboard.press('Tab');
    // Right-click a row: its menu. Insert a row below it.
    await rows.first().locator('td.db-cell').nth(1).click({ button: 'right' });
    await page.getByRole('menuitem', { name: 'Insert Row Below' }).click();
    await count(2);
    // The handle opens the same menu: duplicate the first row, then delete the empty one.
    await rows.first().locator('.db-grip').click();
    await page.getByRole('menuitem', { name: 'Duplicate Row' }).click();
    await count(3);
    assert.equal(await rows.nth(1).locator('input.db-input').first().inputValue(), 'Alpha');
    await rows.nth(2).locator('.db-grip').click();
    await shot(page, 'db-row-menu');
    await page.getByRole('menuitem', { name: 'Delete Row' }).click();
    await count(2);
    // A link to a note in a cell is a page chip; clicking it opens the note.
    await rows.nth(1).locator('input.db-input').first().fill('[Recipes](Recipes.md)');
    await page.keyboard.press('Tab');
    const chip = page.locator('.rendered .db-row a.page-chip', { hasText: 'Recipes' });
    await chip.waitFor();
    await shot(page, 'db-chip');
    await chip.click();
    await page.waitForFunction(() => document.querySelector('.note-title')?.textContent === 'Recipes');
    await ctx.close();
}

async function demoSuggesting(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 2200, height: 860 } }); // wide: the marked-up line must not wrap (End is per visual line)
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    await page.click('.tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Draft');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.insertText('\nThe launch is on Friday at noon.\n');
    const source = () => page.evaluate(() => [...document.querySelectorAll('.cm-line')].map((l) => l.textContent).join('\n'));
    // Suggesting on: select "Friday", type "Monday"; Backspace twice; type more.
    await page.click('.format-tab:has-text("Review")');
    await setMode(page, 'Suggesting');
    await page.waitForSelector('.suggesting-banner');
    await page.getByRole('button', { name: 'Source', exact: true }).click();
    await page.locator('.cm-line', { hasText: 'Friday' }).click();
    await page.keyboard.press('End');
    for (let i = 0; i < ' at noon.'.length; ++i) await page.keyboard.press('ArrowLeft');
    for (let i = 0; i < 6; ++i) await page.keyboard.press('Shift+ArrowLeft');
    await page.keyboard.type('Monday');
    await page.keyboard.press('End');
    await page.keyboard.press('Backspace');
    await page.keyboard.press('Backspace');
    await page.keyboard.type('!');
    let text = await source();
    // (typed after Backspace: before the struck-through text, as in Google Docs)
    assert.match(text, /on \{--Friday--\}\{#(s\w+)\}\{\+\+Monday\+\+\}\{#\1\} at noo\{\+\+!\+\+\}\{#s\w+\}\{--n\.--\}\{#s\w+\}/);
    // The panel lists them; Accept all applies them.
    await page.waitForFunction(() => document.querySelectorAll('.rv-suggestion').length === 3);
    await page.getByRole('button', { name: 'Source', exact: true }).click(); // back to live preview
    await page.waitForSelector('.cm-live');
    await page.locator('.cm-line', { hasText: 'launch' }).click();
    // Suggesting: markers stay hidden even on the line being edited.
    assert.equal(await page.locator('.cm-line', { hasText: 'launch' }).evaluate((l) => l.textContent.includes('{++')), false);
    await shot(page, 'suggesting');
    // Select it all and right-click: accept every suggestion in the selection at once.
    await page.keyboard.press('Control+a');
    await page.locator('.cm-line', { hasText: 'launch' }).click({ button: 'right' });
    await page.getByRole('menuitem', { name: 'Accept 3 Suggestions' }).click();
    await page.waitForFunction(() => !document.querySelector('.rv-suggestion'));
    text = await source();
    assert.match(text, /The launch is on Monday at noo!/);
    // While suggesting, formatting is refused with a hint (it cannot be a suggestion).
    const before = await source();
    await page.click('.format-tab:has-text("Format")');
    await page.click('.format-bar [aria-label="Bold"]');
    await page.waitForSelector('text=This cannot be suggested');
    assert.equal(await source(), before);
    await page.click('.format-tab:has-text("Review")');
    // Back to editing: typing is plain again.
    await setMode(page, 'Editing');
    await page.locator('.cm-line', { hasText: 'Monday' }).click();
    await page.keyboard.press('End');
    await page.keyboard.type(' OK');
    assert.match(await source(), /noo! OK/);
    // H1 on a list item makes it a heading (the list marker goes), ¶ a paragraph.
    await page.keyboard.press('End');
    await page.keyboard.insertText('\n- item');
    await page.click('.format-tab:has-text("Format")');
    await page.click('.format-bar [aria-label="Heading 1"]');
    assert.match(await source(), /\n# item/);
    await page.click('.format-bar [aria-label="Paragraph"]');
    assert.match(await source(), /\nitem$/m);
    await ctx.close();
}

async function demoImagePaste(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    await page.click('.tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Pasted');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.insertText('\nShot: ');
    // A screenshot on the clipboard (a 1×1 PNG), pasted into the editor.
    await page.evaluate(() => {
        const bytes = Uint8Array.from(atob('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwAEhQGAhKmMIQAAAABJRU5ErkJggg=='), (c) => c.charCodeAt(0));
        const dt = new DataTransfer();
        dt.items.add(new File([bytes], 'image.png', { type: 'image/png' }));
        document.querySelector('.cm-content').dispatchEvent(new ClipboardEvent('paste', { clipboardData: dt, bubbles: true, cancelable: true }));
    });
    await page.waitForFunction(() => /!\[image\]\([^)]+\.png\)/.test([...document.querySelectorAll('.cm-line')].map((l) => l.textContent).join('\n')), null, { timeout: 15000 });
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered img');
    // Leaving the editor while the upload runs: the image still lands in the note.
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    await page.locator('.cm-line', { hasText: 'Shot' }).click();
    await page.evaluate(() => {
        const bytes = Uint8Array.from(atob('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwAEhQGAhKmMIQAAAABJRU5ErkJggg=='), (c) => c.charCodeAt(0));
        const dt = new DataTransfer();
        dt.items.add(new File([bytes], 'second.png', { type: 'image/png' }));
        document.querySelector('.cm-content').dispatchEvent(new ClipboardEvent('paste', { clipboardData: dt, bubbles: true, cancelable: true }));
    });
    await setMode(page, 'Viewing'); // before the upload finishes
    await page.waitForFunction(() => document.querySelectorAll('.rendered img').length === 2, null, { timeout: 15000 });
    await ctx.close();
}

// An image's width, by dragging the handle at its side, and its caption (docs/images.md).
async function demoImageSize(browser, errors) {
    const { ctx, page, now } = await noteWith(browser, errors, 'Above\n\nHere: \n\nBelow');
    await page.evaluate(async () => {
        const canvas = Object.assign(document.createElement('canvas'), { width: 400, height: 200 });
        const c = canvas.getContext('2d');
        c.fillStyle = '#4a8';
        c.fillRect(0, 0, 400, 200);
        const blob = await new Promise((done) => canvas.toBlob(done, 'image/png'));
        const { view } = document.querySelector('.cm-content').cmTile;
        view.dispatch({ changes: { from: 7, to: 13 }, selection: { anchor: 7 } });
        const dt = new DataTransfer();
        dt.items.add(new File([blob], 'green.png', { type: 'image/png' }));
        document.querySelector('.cm-content').dispatchEvent(new ClipboardEvent('paste', { clipboardData: dt, bubbles: true, cancelable: true }));
    });
    await page.waitForFunction(() => /green[^)]*\.png\)/.test(document.querySelector('.cm-content').cmTile.view.state.doc.toString()), null, { timeout: 15000 });
    await page.keyboard.press('Control+End');
    const img = page.locator('.cm-rendered-image img');
    await page.waitForFunction(() => document.querySelector('.cm-rendered-image img')?.naturalWidth === 400);
    const size = async () => {
        const b = await img.boundingBox();
        return [Math.round(b.width), Math.round(b.height)];
    };
    assert.deepEqual(await size(), [400, 200]);
    const drag = async (by) => {
        await img.hover();
        const b = await page.locator('.image-resize').boundingBox();
        await page.mouse.move(b.x + b.width / 2, b.y + b.height / 2);
        await page.mouse.down();
        await page.mouse.move(b.x + b.width / 2 + by / 2, b.y + b.height / 2, { steps: 3 });
        await page.mouse.move(b.x + b.width / 2 + by, b.y + b.height / 2, { steps: 3 });
        await page.mouse.up();
    };
    const label = async () => /!\[([^\]]*)\]/.exec((await now()).replace('|', '|'))[1];
    const plain = await label();
    await img.evaluate((el) => (el.same = true));
    await drag(-150);
    assert.deepEqual(await size(), [250, 125]);
    assert.equal(await label(), `${plain}|250`);
    assert.equal(await img.evaluate((el) => el.same), true, 'the image is not loaded again');
    // No wider than the text, no smaller than what can be seen.
    await drag(3000);
    const widest = (await size())[0];
    assert.ok(widest > 400 && widest <= (await page.locator('.cm-line').first().boundingBox()).width, String(widest));
    await drag(-3000);
    assert.equal((await size())[0], 32);
    await page.keyboard.press('Control+z');
    await page.keyboard.press('Control+z');
    assert.deepEqual(await size(), [250, 125]);
    // A click below the image is still where it looks to be.
    await page.locator('.cm-line', { hasText: 'Below' }).click();
    assert.match(await now(), /Be\|?l\|?o\|?w|\|Below/);
    // The caption: from the menu, then by a click on it.
    const menu = async (item) => {
        await img.hover();
        await page.waitForTimeout(80);
        await page.locator('.cm-block-grip').click();
        await page.locator('.cm-block-menu button', { hasText: item }).click();
    };
    await menu('Add caption');
    await page.waitForSelector('.dialog input:focus');
    await page.keyboard.type('A "green" (box)');
    await page.keyboard.press('Enter');
    await page.waitForFunction(() => document.querySelector('.cm-rendered-image .image-caption')?.textContent === 'A "green" (box)');
    assert.match(await now(), /\|250\]\([^ ]+\.png "A \\"green\\" \(box\)"\)/);
    await shot(page, 'image-caption');
    await page.locator('.cm-rendered-image .image-caption').click();
    await page.waitForSelector('.dialog input');
    assert.equal(await page.inputValue('.dialog input'), 'A "green" (box)');
    await page.fill('.dialog input', 'Green');
    await page.keyboard.press('Enter');
    // Both are in the shown note, at the same place and size.
    await page.waitForFunction(() => document.querySelector('.cm-rendered-image .image-caption')?.textContent === 'Green');
    await page.waitForTimeout(100);
    const before = await img.boundingBox();
    const below = await page.locator('.cm-line', { hasText: 'Below' }).boundingBox();
    await setMode(page, 'Viewing');
    await page.waitForFunction(() => document.querySelector('.rendered img')?.naturalWidth === 400);
    await page.waitForTimeout(100);
    const after = await page.locator('.rendered img').boundingBox();
    assert.deepEqual([after.width, after.height, Math.round(after.x)], [before.width, before.height, Math.round(before.x)]);
    assert.ok(Math.abs(after.y - before.y) < 2, `${after.y} ${before.y}`);
    assert.ok(Math.abs((await page.locator('.rendered p', { hasText: 'Below' }).boundingBox()).y - below.y) < 3);
    assert.equal(await page.locator('.rendered .image-caption').innerText(), 'Green');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-rendered-image img');
    await menu('Original size');
    assert.deepEqual(await size(), [400, 200]);
    assert.equal(await label(), plain);
    // While suggesting it stays as it is.
    await setMode(page, 'Suggesting');
    await page.keyboard.press('Control+End');
    await drag(-100);
    assert.deepEqual(await size(), [400, 200]);
    await ctx.close();
}

/** A linked note's pictures go to its Doc, in a form Google Docs takes (docs/gdocs.md, "Pictures"). */
async function demoGoogleDocPictures(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Personal")');
    await page.click('.tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Album');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.insertText('\nMine: ');
    /** Pastes a drawing of w by h: an SVG, or noise (which does not compress) in one of the browser's formats. */
    const paste = async (type, w, h) => {
        const before = await page.evaluate(() => window.marknoteDemo.drive.nodes.size);
        await page.evaluate(async ([type, w, h]) => {
            let blob;
            if (type === 'image/svg+xml') blob = new Blob([`<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}"><rect width="${w}" height="${h}" fill="green"/></svg>`], { type });
            else {
                const canvas = Object.assign(document.createElement('canvas'), { width: w, height: h });
                const g = canvas.getContext('2d');
                const pixels = g.createImageData(w, h);
                for (let i = 0; i < pixels.data.length; i += 65536) crypto.getRandomValues(pixels.data.subarray(i, i + 65536));
                for (let i = 3; i < pixels.data.length; i += 4) pixels.data[i] = 255;
                g.putImageData(pixels, 0, 0);
                blob = await new Promise((r) => canvas.toBlob(r, type));
            }
            const dt = new DataTransfer();
            dt.items.add(new File([blob], `drawing.${{ 'image/svg+xml': 'svg', 'image/webp': 'webp', 'image/png': 'png' }[type]}`, { type }));
            document.querySelector('.cm-content').dispatchEvent(new ClipboardEvent('paste', { clipboardData: dt, bubbles: true, cancelable: true }));
        }, [type, w, h]);
        await page.waitForFunction((n) => window.marknoteDemo.drive.nodes.size > n, before, { timeout: 15000 });
        await page.waitForTimeout(300);
    };
    await paste('image/png', 40, 20);
    await page.click('.rv-toggle');
    await page.click('.rv-gdoc button:has-text("Share as Google Doc")');
    await page.waitForSelector('.dialog .share-doc-url');
    await page.getByRole('button', { name: 'Done', exact: true }).click();
    const docId = await page.evaluate(() => [...window.marknoteDemo.docs.docs.keys()][0]);
    /** What the Doc shows: its text, and each picture as the browser decodes it. */
    const pictures = () => page.evaluate(async (id) => {
        const docs = window.marknoteDemo.docs;
        const d = docs.docs.get(id);
        return Promise.all(docs.pictures(id).map(async (o) => {
            const { src } = docs.images.get(d.objects[o].uri);
            const img = new Image();
            img.src = src;
            await img.decode();
            return `${src.slice(5, src.indexOf(';'))} ${img.naturalWidth}x${img.naturalHeight}${src.length > 4e6 ? ' too large' : ''}`;
        }));
    }, docId);
    const until = async (want) => {
        for (let i = 0; i < 100 && JSON.stringify(await pictures()) !== JSON.stringify(want); ++i) await page.waitForTimeout(100);
        assert.deepEqual(await pictures(), want);
    };
    await until(['image/png 40x20']);
    await page.click('.cm-content');
    await page.keyboard.press('Control+End');
    await paste('image/svg+xml', 100, 50);
    await paste('image/webp', 60, 30);
    await paste('image/png', 2600, 1300);
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    await until(['image/png 40x20', 'image/png 100x50', 'image/png 60x30', 'image/jpeg 2000x1000']);
    await page.waitForSelector('.rv-gdoc.linked .rv-gdoc-state.synced');
    assert.equal(await page.evaluate(() => window.marknoteDemo.docs.docs.size), 1, 'the temporary Docs are gone');
    const inNote = () => page.evaluate(() => ([...window.marknoteDemo.drive.nodes.values()].find((n) => n.name === 'Album.md').content.split('<!-- marknote-review')[0].match(/!\[/g) ?? []).length);
    const untilInNote = async (n) => {
        for (let i = 0; i < 80 && (await inNote()) !== n; ++i) await page.waitForTimeout(100);
        assert.equal(await inNote(), n, 'pictures in the saved note');
    };
    await untilInNote(4);
    // Ben puts one in the Doc, and takes the first one out.
    await page.evaluate(async (id) => {
        const docs = window.marknoteDemo.docs;
        docs.addImage('https://pics.example/ben', 'data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7', 10, 10);
        await docs.as('Ben', async () => {
            await docs.batchUpdate(id, [{ insertInlineImage: { location: { index: 2 }, uri: 'https://pics.example/ben' } }]);
            const at = docs.indexOf(id, 'Mine: ') + 6;
            await docs.batchUpdate(id, [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 1 } } }]);
        });
    }, docId);
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    await until(['image/gif 1x1', 'image/png 100x50', 'image/png 60x30', 'image/jpeg 2000x1000']);
    // His is a file of the notebook now, and the note shows it.
    const files = () => page.evaluate(() => [...window.marknoteDemo.drive.nodes.values()].map((n) => n.name).filter((n) => /^Album_[0-9a-f]{10}\./.test(n)));
    const untilFiles = async (n) => {
        for (let i = 0; i < 80 && (await files()).length !== n; ++i) await page.waitForTimeout(100);
        assert.equal((await files()).length, n, 'files made of pictures in the Doc');
    };
    await untilFiles(1);
    assert.match((await files())[0], /\.gif$/);
    await untilInNote(4);
    assert.match(await page.evaluate(() => document.querySelector('.cm-content').cmTile.view.state.doc.line(1).text), /^# A!\[\]\(Album_\w+\.gif\)lbum$/);
    await page.waitForFunction(() => document.querySelector('.cm-content .cm-rendered-image img')?.naturalWidth === 1);
    // He replaces it with another one as large: a new file. Moving that one makes none.
    const draw = (dark) => page.evaluate(async ([id, dark]) => {
        const docs = window.marknoteDemo.docs;
        const canvas = Object.assign(document.createElement('canvas'), { width: 30, height: 30 });
        const g = canvas.getContext('2d');
        g.fillStyle = '#fff';
        g.fillRect(0, 0, 30, 30);
        g.fillStyle = '#c33';
        g.fillRect(dark ? 4 : 14, 4, 12, 20);
        docs.addImage(`https://pics.example/ben${dark}`, canvas.toDataURL('image/png'), 10, 10);
        await docs.as('Ben', async () => {
            const at = docs.indexOf(id, '\ufffc');
            await docs.batchUpdate(id, [{ deleteContentRange: { range: { startIndex: at, endIndex: at + 1 } } }, { insertInlineImage: { location: { index: at }, uri: `https://pics.example/ben${dark}` } }]);
        });
    }, [docId, dark]);
    await draw(true);
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    await untilFiles(2);
    await draw(false);
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    await untilFiles(3);
    await untilInNote(4);
    await page.waitForSelector('.rv-gdoc.linked .rv-gdoc-state.synced');
    await page.evaluate((id) => {
        const { docs } = window.marknoteDemo;
        docs.movePicture(id, docs.pictures(id)[0], 'Mine');
    }, docId);
    await page.click('.rv-gdoc [aria-label="Sync now"]');
    const noteText = () => page.evaluate(() => [...window.marknoteDemo.drive.nodes.values()].find((n) => n.name === 'Album.md').content);
    for (let i = 0; i < 80 && !/\n!\[\]\(Album_[0-9a-f]{10}\.png\)Mine/.test(await noteText()); ++i) await page.waitForTimeout(100);
    assert.match(await noteText(), /\n!\[\]\(Album_[0-9a-f]{10}\.png\)Mine/);
    assert.equal((await files()).length, 3, 'moved: the same file');
    await ctx.close();
}

async function demoBlockMenu(browser, errors) {
    const ctx = await browser.newContext({ ...devices['Pixel 7'] });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Scratch")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    // The raw text, read from the Source view.
    const doc = async () => {
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-source');
        const text = (await page.locator('.cm-line').allTextContents()).join('\n');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-live');
        return text;
    };
    // The cursor in the paragraph: To-do list turns it into a to-do block.
    const para = page.locator('.cm-line', { hasText: 'A plain note' });
    const box = await para.boundingBox();
    await page.touchscreen.tap(box.x + box.width - 10, box.y + box.height / 2);
    await page.getByRole('button', { name: 'Block type' }).tap();
    await page.waitForSelector('.block-menu');
    assert.equal(await page.locator('.block-menu button.on span').textContent(), 'Text');
    await shot(page, 'phone-block-menu-toolbar');
    await page.locator('.block-menu button', { hasText: 'To-do list' }).tap();
    assert.match(await doc(), /<!-- marknote-todo -->\n- \[ \] A plain note without front matter\./);
    await page.waitForSelector('.cm-todo-head');
    // Blocks that are not text go below the current line.
    await page.getByRole('button', { name: 'Block type' }).tap();
    await page.locator('.block-menu button', { hasText: 'Code block' }).tap();
    await page.keyboard.type('let x = 1;');
    assert.match(await doc(), /```\nlet x = 1;\n```/);
    // And headings convert the line in place.
    await page.locator('.cm-line', { hasText: 'Scratch' }).first().tap();
    await page.getByRole('button', { name: 'Block type' }).tap();
    assert.equal(await page.locator('.block-menu button.on span').textContent(), 'Heading 1');
    await page.locator('.block-menu button', { hasText: 'Heading 2' }).tap();
    assert.match(await doc(), /^## Scratch/);
    await ctx.close();
}

async function demoLinks(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    await ctx.grantPermissions(['clipboard-read', 'clipboard-write'], { origin: new URL(BASE).origin });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Trip to Lisbon")');
    await page.waitForFunction(() => /[?&]note=01DEMO/.test(location.search));
    const tripUrl = page.url();
    assert.match(tripUrl, /[?&]demo/);
    assert.match(tripUrl, /[?&]nb=/);
    assert.doesNotMatch(tripUrl, /Trip|Lisbon/);
    // A note without an id gets one when opened, and the address follows it.
    await page.click('.row:has-text("Scratch")');
    await page.waitForFunction(() => /[?&]note=(?!01DEMO)[0-9A-HJKMNP-TV-Z]{26}/.test(location.search));
    const scratchUrl = page.url();
    // Copy Link from the note menu.
    await page.getByRole('button', { name: 'Note actions' }).click();
    await page.click('.sheet-item:has-text("Copy Link")');
    await page.waitForSelector('.toast:has-text("Link copied")');
    assert.equal(await page.evaluate(() => navigator.clipboard.readText()), scratchUrl);

    // Opening the link in a fresh page shows that note (demo data is the same each time).
    const page2 = await ctx.newPage();
    watch(page2, errors);
    await page2.goto(tripUrl);
    await page2.waitForSelector('.note-title:has-text("Trip to Lisbon")');
    assert.equal(page2.url(), tripUrl);
    // Without the notebook part, the note is found by searching the notebooks.
    await page2.goto(tripUrl.replace(/&?nb=[^&]*/, ''));
    await page2.waitForSelector('.note-title:has-text("Trip to Lisbon")');
    // An unknown note: it could be in the locked notebook, so that is offered
    // first; cancelling says it was not found.
    await page2.goto(BASE + '?demo&note=01ZZZZZZZZZZZZZZZZZZZZZZZZ');
    await page2.waitForSelector('.dialog input[type=password]');
    await page2.keyboard.press('Escape');
    await page2.waitForSelector('.toast:has-text("not found in your unlocked notebooks")');
    // A note in the locked notebook is found from a fresh start (not only when
    // that notebook happens to be opened first).
    const fresh = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const p4 = await fresh.newPage();
    watch(p4, errors);
    await p4.goto(BASE + '?demo&note=01DEMOPRIVATE0000000000002');
    await p4.waitForSelector('.dialog input[type=password]');
    await p4.fill('.dialog input[type=password]', 'demo password');
    await p4.keyboard.press('Enter');
    await p4.waitForSelector('.note-title:has-text("Gift ideas")');
    await fresh.close();
    // A note in an encrypted notebook: unlock, then it opens.
    await page2.goto(BASE + '?demo&note=01DEMOPRIVATE0000000000002');
    await page2.waitForSelector('.dialog input[type=password]');
    await page2.fill('.dialog input[type=password]', 'demo password');
    await page2.keyboard.press('Enter');
    await page2.waitForSelector('.note-title:has-text("Gift ideas")');
    await shot(page2, 'link-encrypted-opened');

    // On a phone, Back from a linked note goes to its folder tree.
    const phone = await browser.newContext({ ...devices['Pixel 7'] });
    const p3 = await phone.newPage();
    watch(p3, errors);
    await p3.goto(tripUrl);
    await p3.waitForSelector('.note-title:has-text("Trip to Lisbon")');
    await p3.goBack();
    await p3.waitForSelector('.tree .row:has-text("Trip to Lisbon")');
    await phone.close();
    await ctx.close();
}

// Ctrl+J: the lines of a paragraph (pasted from a PDF) become one, not the browser's downloads.
async function demoJoinLines(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.locator('.tree .row:not(.folder) .row-title').first().click();
    await page.waitForSelector('.cm-content');
    const text = 'A paragraph from a PDF,\nwith its lines,\nand a last one.\n\nAnother\nparagraph.\n\n> [!NOTE]\n> in a\n> callout';
    await page.evaluate((insert) => {
        const view = document.querySelector('.cm-content').cmTile.view;
        view.dispatch({ changes: { from: 0, to: view.state.doc.length, insert }, selection: { anchor: 0 } });
        window.prevented = [];
        window.addEventListener('keydown', (e) => e.key === 'j' && window.prevented.push(e.defaultPrevented));
    }, text);
    const now = () => page.evaluate(() => {
        const { state } = document.querySelector('.cm-content').cmTile.view;
        const at = state.selection.main.head;
        return state.doc.sliceString(0, at) + '|' + state.doc.sliceString(at);
    });
    await page.locator('.cm-line', { hasText: 'with its' }).click();
    await page.keyboard.press('Home');
    await page.keyboard.press('Control+j');
    const joined = text.replace('PDF,\nwith its lines,\nand', 'PDF, |with its lines, and');
    assert.equal(await now(), joined);
    await page.keyboard.press('Control+z');
    assert.equal((await now()).replace('|', ''), text);
    // All of it: paragraphs stay apart, the callout keeps its marks.
    await page.keyboard.press('Control+a');
    await page.keyboard.press('Control+j');
    assert.equal((await now()).replace('|', ''), 'A paragraph from a PDF, with its lines, and a last one.\n\nAnother paragraph.\n\n> [!NOTE]\n> in a callout');
    await page.keyboard.press('Control+z');
    // While suggesting: not done, and said why.
    await setMode(page, 'Suggesting');
    await page.locator('.cm-line', { hasText: 'with its' }).click();
    await page.keyboard.press('Control+j');
    await page.getByText('This cannot be suggested').waitFor();
    assert.equal((await now()).replace('|', ''), text);
    assert.deepEqual(await page.evaluate(() => window.prevented), [true, true, true]);
    await ctx.close();
}

/** An open note with `text` in the editor: {page, now(): its text with the caret as "|" or the selection between "[" and "]", put(at, to)}. */
async function noteWith(browser, errors, text, options = {}) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 }, permissions: ['clipboard-read', 'clipboard-write'], ...options });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.locator('.tree .row:not(.folder) .row-title').first().click();
    await page.waitForSelector('.cm-content');
    await page.evaluate((insert) => {
        const { view } = document.querySelector('.cm-content').cmTile;
        view.dispatch({ changes: { from: 0, to: view.state.doc.length, insert }, selection: { anchor: 0 } });
        view.focus();
    }, text);
    const now = () => page.evaluate(() => {
        const { state } = document.querySelector('.cm-content').cmTile.view;
        const { from, to } = state.selection.main;
        return state.doc.sliceString(0, from) + (from === to ? '|' : `[${state.doc.sliceString(from, to)}]`) + state.doc.sliceString(to);
    });
    const put = (word, from = 1, to = from) => page.evaluate(([w, a, b]) => {
        const { view } = document.querySelector('.cm-content').cmTile;
        const at = view.state.doc.toString().indexOf(w);
        view.dispatch({ selection: { anchor: at + a, head: at + b } });
        view.focus();
    }, [word, from, to]);
    return { ctx, page, now, put };
}

// Ctrl+D, Ctrl+K, Ctrl+Shift+Up/Down, Ctrl+U and its kin, and the count of words.
async function demoBlockKeys(browser, errors) {
    const text = 'One two\n\nThree\n\n- four\n- five\n\nLast **word**';
    const { ctx, page, now, put } = await noteWith(browser, errors, text);
    const count = page.locator('.word-count');
    await page.waitForFunction(() => document.querySelector('.word-count')?.textContent === '7 words');
    const press = async (key, want) => {
        await page.keyboard.press(key);
        assert.equal(await now(), want, key);
    };
    await put('Three');
    await press('Control+d', 'One two\n\nThree\n\nT|hree\n\n- four\n- five\n\nLast **word**');
    await page.waitForFunction(() => document.querySelector('.word-count')?.textContent === '8 words');
    await press('Control+k', 'One two\n\nThree\n\n- |four\n- five\n\nLast **word**');
    await press('Control+Shift+ArrowDown', 'One two\n\nThree\n\n- five\n- |four\n\nLast **word**');
    await press('Control+Shift+ArrowUp', 'One two\n\nThree\n\n- |four\n- five\n\nLast **word**');
    await press('Control+u', 'One two\n\nThree\n\n- |FOUR\n- five\n\nLast **word**');
    await press('Control+Shift+U', 'One two\n\nThree\n\n- |four\n- five\n\nLast **word**');
    await press('Control+Alt+u', 'One two\n\nThree\n\n- |Four\n- five\n\nLast **word**');
    await press('Control+z', 'One two\n\nThree\n\n- |four\n- five\n\nLast **word**');
    // Selected text: its case, how many words, and a link with Ctrl+K.
    await put('One two', 0, 7);
    await press('Control+u', '[ONE TWO]\n\nThree\n\n- four\n- five\n\nLast **word**');
    await page.waitForFunction(() => document.querySelector('.word-count')?.textContent === '2 of 7 words');
    await press('Control+k', '[[ONE TWO]](https://)\n\nThree\n\n- four\n- five\n\nLast **word**');
    // The same from the toolbar and the block's menu.
    await page.keyboard.press('Control+z');
    await put('One TWO'.toUpperCase(), 0, 3);
    await page.locator('.format-bar button[aria-label="Change case"]').click();
    await shot(page, 'case-menu');
    await page.locator('.case-menu button', { hasText: 'lowercase' }).click();
    assert.equal((await now()).split('\n')[0], '[one] TWO');
    await page.keyboard.press('Control+z');
    await put('Last');
    await page.locator('.cm-line', { hasText: 'Last' }).hover();
    await page.waitForTimeout(80);
    await page.locator('.cm-block-grip').click();
    await page.locator('.cm-block-menu button', { hasText: 'Change case' }).click();
    await page.locator('.cm-block-menu button', { hasText: 'UPPERCASE' }).click();
    assert.match(await now(), /LA?\|?A?ST \*\*WORD\*\*$/);
    // Over several blocks: all of them go.
    await page.keyboard.press('Control+z');
    await put('Three', 2, 14);
    await press('Control+k', 'ONE TWO\n\n- |five\n\nLast **word**'.replace('- |five', '|- five').replace('|- five', '- |five'));
    // While suggesting nothing of it is done, and it is said why.
    await setMode(page, 'Suggesting');
    await put('five');
    const before = await now();
    for (const key of ['Control+d', 'Control+k', 'Control+u', 'Control+b', 'Control+Shift+ArrowUp']) await press(key, before);
    await page.getByText('This cannot be suggested').first().waitFor();
    // The rendered note counts what is selected too.
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered li');
    await page.evaluate(() => getSelection().selectAllChildren(document.querySelector('.rendered li')));
    await page.waitForFunction(() => /^1 of \d words$/.test(document.querySelector('.word-count')?.textContent));
    assert.equal(await count.count(), 1);
    await ctx.close();
}

// A note clicked as soon as its notebook is listed, before its text is here, opens (the page went round in circles).
async function demoOpenAtOnce(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.waitForSelector('.tree .row');
    for (const [notebook, note] of [['Projects', 'Long checklist'], ['Personal', 'Recipes'], ['Projects', 'Scratch']]) {
        await page.evaluate(([nb, name]) => new Promise((resolve) => {
            [...document.querySelectorAll('.notebooks *')].find((el) => !el.children.length && el.textContent === nb).click();
            const look = () => {
                const row = [...document.querySelectorAll('.tree .row-title')].find((el) => el.textContent.trim() === name);
                if (!row) return setTimeout(look, 1);
                row.click();
                return resolve();
            };
            look();
        }), [notebook, note]);
        await page.waitForFunction((name) => document.querySelector('.note-title')?.textContent.trim() === name && !/^Loading/m.test(document.querySelector('.note-panel').innerText), note, { timeout: 5000 });
    }
    await ctx.close();
}

// Colored text and highlights: from the toolbar, the block menu and Ctrl+Shift+H, with their tags never in sight.
async function demoColors(browser, errors) {
    const { ctx, page, now, put } = await noteWith(browser, errors, 'One two three\n\n- four **five**\n- six\n\nLast');
    // (Tags in short: "<red>two</>".)
    const text = async () => (await now()).replace(/<span style="(?:background-)?color:(\w+)">/g, '<$1>').replaceAll('</span>', '</>');
    const is = async (want) => assert.equal(await text(), want);
    const pick = async (name) => {
        await page.locator('.format-bar button[aria-label="Text color and highlight"]').click();
        await page.locator(`.color-menu button[aria-label="${name}"]`).click();
    };
    const visible = () => page.evaluate(() => document.querySelector('.cm-content').innerText);
    await put('two', 0, 3);
    await pick('Text color: red');
    await is('One <red>[two]</> three\n\n- four **five**\n- six\n\nLast');
    assert.equal(await page.locator('.cm-line .md-text-red').innerText(), 'two');
    assert.doesNotMatch(await visible(), /span|</);
    // The menu shows what it is.
    await page.locator('.format-bar button[aria-label="Text color and highlight"]').click();
    assert.equal(await page.locator('.color-menu .swatch.on').evaluateAll((all) => all.map((b) => b.ariaLabel).join()), 'Text color: red,Highlight: none');
    await shot(page, 'color-menu');
    await page.locator('.block-menu-overlay').click({ position: { x: 5, y: 5 } });
    // Typed over, it has the color; the caret and Backspace step over the tags.
    await page.keyboard.type('2');
    await is('One <red>2|</> three\n\n- four **five**\n- six\n\nLast');
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('ArrowRight');
    await page.keyboard.type('x');
    await is('One <red>2</> tx|hree\n\n- four **five**\n- six\n\nLast');
    for (let i = 0; i < 3; ++i) await page.keyboard.press('Backspace');
    await is('One <red>2</>|hree\n\n- four **five**\n- six\n\nLast');
    await page.keyboard.press('ArrowLeft');
    await is('One <red>|2</>hree\n\n- four **five**\n- six\n\nLast');
    await page.keyboard.press('ArrowRight');
    await is('One <red>2|</>hree\n\n- four **five**\n- six\n\nLast');
    // Enter in it: both parts have it. Then all of it goes, and nothing is left.
    await page.keyboard.type('ab');
    await page.keyboard.press('ArrowLeft');
    await page.keyboard.press('Enter');
    await is('One <red>2a</>\n\n|<red>b</>hree\n\n- four **five**\n- six\n\nLast');
    await page.keyboard.press('Delete');
    await is('One <red>2a</>\n\n|hree\n\n- four **five**\n- six\n\nLast');
    for (let i = 0; i < 9 && !(await text()).replace(/[[\]|]/g, '').startsWith('One <red>two</> three'); ++i) await page.keyboard.press('Control+z');
    // The last color again, over several blocks; once more takes it off.
    await put('three', 0, 18);
    await pick('Highlight: yellow');
    await is('One <red>two</> <yellow>[three</>\n\n- <yellow>four </>**<yellow>fi]</>ve**\n- six\n\nLast');
    await put('six', 1);
    await page.keyboard.press('Control+Shift+H');
    await is('One <red>two</> <yellow>three</>\n\n- <yellow>four </>**<yellow>fi</>ve**\n- <yellow>s|ix</>\n\nLast');
    await page.keyboard.press('Control+Shift+H');
    await is('One <red>two</> <yellow>three</>\n\n- <yellow>four </>**<yellow>fi</>ve**\n- s|ix\n\nLast');
    // Find looks in the text, not in the tags; a part copied has no half of a tag.
    await page.keyboard.press('Control+f');
    await page.locator('.cm-search [name=search]').pressSequentially('re');
    await page.waitForSelector('.cm-searchMatch');
    assert.deepEqual(await page.locator('.cm-searchMatch').allInnerTexts(), ['re']); // (of "three", not of "red")
    await page.keyboard.press('Enter');
    await page.keyboard.press('Enter');
    assert.match(await text(), /<yellow>th\[re\]e/);
    await page.keyboard.press('Escape');
    await put('two', 1, 11);
    await page.keyboard.press('Control+c');
    await put('Last', 4);
    await page.keyboard.press('Control+v');
    assert.match(await text(), /\n\nLastwo \|$/);
    await page.keyboard.press('Control+z');
    // From the block's menu: all of the block.
    await put('Last');
    await page.locator('.cm-line', { hasText: 'Last' }).hover();
    await page.waitForTimeout(80);
    await page.locator('.cm-block-grip').click();
    await page.locator('.cm-block-menu button', { hasText: 'Color' }).click();
    await shot(page, 'color-block-menu');
    await page.locator('.cm-block-menu button', { hasText: /^A?Blue$/ }).click();
    assert.match(await text(), /\n\n\|<royalblue>Last<\/>$/);
    // In the source, the tags are there; other HTML never is more than text.
    await page.getByLabel('Source', { exact: true }).click();
    await page.waitForSelector('.cm-source');
    assert.match(await visible(), /<span style="color:royalblue">Last<\/span>/);
    await page.getByLabel('Source', { exact: true }).click();
    await page.waitForSelector('.cm-live');
    // Suggesting: no.
    await setMode(page, 'Suggesting');
    await put('six', 0, 3);
    const before = await now();
    await page.keyboard.press('Control+Shift+H');
    assert.equal(await now(), before);
    await page.getByText('This cannot be suggested').first().waitFor();
    // Shown in the note, in light and in dark.
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered .md-text-red');
    assert.equal(await page.locator('.rendered').innerText().then((t) => /span|</.test(t)), false);
    const colorOf = (sel, key) => page.locator(sel).first().evaluate((el, k) => getComputedStyle(el)[k], key);
    assert.equal(await colorOf('.rendered .md-text-red', 'color'), 'rgb(201, 55, 44)');
    assert.equal(await colorOf('.rendered .md-back-yellow', 'backgroundColor'), 'rgb(251, 239, 176)');
    await page.emulateMedia({ colorScheme: 'dark' });
    assert.equal(await colorOf('.rendered .md-text-red', 'color'), 'rgb(255, 138, 128)');
    await shot(page, 'colors-dark');
    await ctx.close();
}

// The menu of a block's handle; a link to a block, pasted and followed.
async function demoHandleMenu(browser, errors) {
    const rest = Array.from({ length: 40 }, (_, i) => `Line ${i}`).join('\n\n');
    const { ctx, page, now, put } = await noteWith(browser, errors, `Alpha beta\n\n- one\n  - two\n- three\n\n${rest}\n\n## Far below\n\nEnd`);
    const menu = async (word, ...items) => {
        await put(word);
        await page.waitForSelector('.cm-block-grip.visible');
        await page.locator('.cm-line', { hasText: word }).first().hover();
        await page.waitForTimeout(80);
        await page.locator('.cm-block-grip').click();
        for (const item of items) await page.locator('.cm-block-menu button', { hasText: item }).click();
    };
    const top = async () => (await now()).split('\n\nLine 0')[0];
    await menu('Alpha', 'Turn into');
    await shot(page, 'block-menu-turn-into');
    assert.equal(await page.locator('.cm-block-menu button:disabled').innerText().then((x) => x.trim().split(/\s/)[0]), 'Text');
    await page.locator('.cm-block-menu button', { hasText: 'Heading 2' }).click();
    assert.equal(await top(), '## Alpha beta|\n\n- one\n  - two\n- three');
    await menu('one', 'Turn into', 'Toggle');
    assert.equal(await top(), '## Alpha beta\n\n> [!toggle]- one|\n> - two\n\n- three');
    await page.keyboard.press('Control+z');
    await menu('one', 'Duplicate');
    assert.equal((await top()).replace('|', ''), '## Alpha beta\n\n- one\n  - two\n- one\n  - two\n- three');
    await menu('one', 'Delete');
    assert.equal((await top()).replace('|', ''), '## Alpha beta\n\n- one\n  - two\n- three');
    // A press elsewhere closes it, however soon.
    await put('Alpha');
    await page.waitForSelector('.cm-block-grip.visible');
    assert.deepEqual(await page.evaluate(() => {
        const press = (el, type) => el.dispatchEvent(new PointerEvent(type, { bubbles: true, button: 0, pointerId: 1 }));
        const grip = document.querySelector('.cm-block-grip');
        grip.setPointerCapture = () => {};
        press(grip, 'pointerdown');
        press(grip, 'pointerup');
        const open = !!document.querySelector('.cm-block-menu');
        press(document.querySelector('.cm-content'), 'pointerdown');
        return [open, !!document.querySelector('.cm-block-menu')];
    }), [true, false]);
    await menu('Alpha');
    await shot(page, 'block-menu');
    await page.keyboard.press('Escape');
    assert.equal(await page.locator('.cm-block-menu').count(), 0);
    // A link to the heading far below; pasted, it is a page link with its text.
    await page.evaluate(() => {
        const { view } = document.querySelector('.cm-content').cmTile;
        view.dispatch({ selection: { anchor: view.state.doc.toString().indexOf('Far') }, scrollIntoView: true });
    });
    await page.locator('.cm-line', { hasText: 'Far below' }).hover();
    await page.waitForTimeout(80);
    await page.locator('.cm-block-grip').click();
    await page.locator('.cm-block-menu button', { hasText: 'Copy link' }).click();
    await page.getByText('Link copied').waitFor();
    const link = await page.evaluate(() => navigator.clipboard.readText());
    assert.match(link, /[?&]note=[^&]+.*&at=far-below$/);
    await page.evaluate(() => {
        const { view } = document.querySelector('.cm-content').cmTile;
        view.dispatch({ selection: { anchor: 13 }, scrollIntoView: true });
    });
    await page.keyboard.press('End');
    await page.keyboard.press('Enter');
    await page.keyboard.press('Control+v');
    assert.match(await top(), /^## Alpha beta\n\n\[[^\]]+ › Far below\]\([^)]+\.md#far-below\)\|/);
    const inSight = () => page.waitForFunction(() => {
        const el = [...document.querySelectorAll('.cm-line, .rendered h2')].find((x) => x.textContent.endsWith('Far below') && !x.textContent.includes('›'));
        const r = el?.getBoundingClientRect();
        return r && r.top > 60 && r.bottom < innerHeight;
    });
    await page.keyboard.press('ArrowDown');
    await page.waitForTimeout(1500); // (saved)
    await page.locator('.cm-page-link').first().click({ modifiers: ['Control'] });
    await inSight();
    await ctx.close();
}

// Ctrl+P: a note by some letters of its name.
async function demoQuickOpen(browser, errors) {
    const { ctx, page } = await noteWith(browser, errors, 'Text');
    await page.locator('.notebook-row, .sidebar button', { hasText: 'Projects' }).first().click();
    await page.locator('.tree .row:not(.folder) .row-title').first().click();
    await page.waitForSelector('.cm-content');
    const titles = await page.locator('.tree .row:not(.folder) .row-title').allInnerTexts();
    const open = () => page.locator('.note-title').innerText();
    const first = await open();
    await page.keyboard.press('Control+p');
    await page.waitForSelector('.quick-open input:focus');
    await shot(page, 'quick-open');
    await page.keyboard.type('trip lis');
    assert.equal((await page.locator('.quick-open .sheet-item.active .sheet-label').innerText()).split('\n')[0], 'Trip to Lisbon');
    await page.keyboard.press('Enter');
    await page.waitForFunction(() => document.querySelector('.note-title')?.textContent === 'Trip to Lisbon');
    assert.equal(await page.locator('.quick-open').count(), 0);
    // Enter at once goes back to the note before; the arrows go through the list.
    await page.waitForTimeout(100);
    await page.keyboard.press('Control+Alt+o');
    await page.keyboard.press('Enter'); // (before the notes of the other notebooks are there)
    await page.waitForFunction((t) => document.querySelector('.note-title')?.textContent === t, first);
    await page.waitForTimeout(100);
    await page.keyboard.press('Control+p');
    await page.keyboard.press('ArrowDown');
    await page.waitForFunction(() => document.querySelectorAll('.quick-open .sheet-item').length > 10);
    const second = (await page.locator('.quick-open .sheet-item.active .sheet-label').innerText()).split('\n')[0];
    assert.notEqual(second, 'Trip to Lisbon');
    await page.keyboard.press('Enter');
    await page.waitForFunction((t) => document.querySelector('.note-title')?.textContent === t, second);
    await page.waitForSelector('.cm-content');
    await page.waitForTimeout(300);
    await page.locator('.cm-content').click();
    const text = () => page.evaluate(() => document.querySelector('.cm-content').cmTile.view.state.doc.toString());
    const was = await text();
    await page.keyboard.press('Control+p');
    await page.keyboard.type('qqqq'); // (all of it is for the dialog)
    assert.equal(await text(), was);
    await page.getByText('No notes match.').waitFor();
    await page.keyboard.press('Escape');
    assert.equal(await page.locator('.quick-open').count(), 0);
    assert.ok(titles.length > 1);
    await ctx.close();
}

// The click that puts the focus in the text is the browser's: only then does Chromium
// check the spelling of what is there already. The caret is where the click was.
// A database in the editor: after an edit the caret goes on to the next cell, and the table is not made anew.
async function demoDatabaseInEditor(browser, errors) {
    const { ctx, page, now } = await noteWith(browser, errors, 'Text\n\n<!-- marknote-db {"columns":{"Name":{"type":"text"},"N":{"type":"number"}}} -->\n| Name | N |\n| --- | --- |\n| one | 1 |\n| two | 2 |');
    const at = () => page.evaluate(() => `${document.activeElement.dataset.key} ${document.activeElement.value}`);
    await page.evaluate(() => (window.table = document.querySelector('.cm-db .db-view')));
    await page.click('.cm-db [data-key="0:0"]');
    await page.keyboard.press('End');
    await page.keyboard.type(' more');
    await page.keyboard.press('Enter');
    assert.equal(await at(), '1:0 two');
    await page.keyboard.press('End');
    await page.keyboard.type('!');
    await page.keyboard.press('Tab');
    assert.equal(await at(), '1:1 2');
    await page.keyboard.press('Enter'); // after the last row: a new one
    assert.equal(await at(), '2:1 ');
    // A change from elsewhere, above the table, while something is typed: that stays, and is saved.
    await page.keyboard.type('30');
    await page.evaluate(() => document.querySelector('.cm-content').cmTile.view.dispatch({ changes: { from: 0, insert: 'More\n\n' } }));
    assert.equal(await at(), '2:1 30');
    await page.keyboard.press('Shift+Tab');
    assert.equal(await at(), '2:0 ');
    assert.match((await now()).replace(/ +\|/g, ' |'), /^\|?More\n\nText\n[^]*\| one more \| 1 \|\n\| two! \| 2 \|\n\|\s+\| 30 \|/);
    assert.equal(await page.evaluate(() => window.table === document.querySelector('.cm-db .db-view')), true);
    await ctx.close();
}

async function demoFocusClick(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.locator('.tree .row:not(.folder) .row-title').first().click();
    await page.waitForSelector('.cm-content');
    await page.evaluate(() => {
        const content = document.querySelector('.cm-content');
        const view = content.cmTile.view;
        view.dispatch({ changes: { from: 0, to: view.state.doc.length, insert: 'One two three\n\nFour five six' }, selection: { anchor: 0 } });
        window.focusedByClick = [];
        content.addEventListener('focus', (e) => window.focusedByClick.push(e.sourceCapabilities !== null));
    });
    const state = () => page.evaluate(() => {
        const { state } = document.querySelector('.cm-content').cmTile.view;
        const { from, to } = state.selection.main;
        return state.doc.sliceString(0, from) + '[' + state.doc.sliceString(from, to) + ']' + state.doc.sliceString(to);
    });
    const line = await page.locator('.cm-line', { hasText: 'Four five' }).boundingBox();
    await page.mouse.dblclick(line.x + 45, line.y + 12);
    assert.equal(await state(), 'One two three\n\nFour [five] six');
    assert.equal((await page.evaluate(() => window.focusedByClick)).at(-1), true, 'focused by the click');
    // After a script set the focus, the next click brings it again; a drag selects text.
    await page.evaluate(() => {
        document.activeElement.blur();
        document.querySelector('.cm-content').cmTile.view.focus();
    });
    const first = await page.locator('.cm-line', { hasText: 'One two' }).boundingBox();
    await page.mouse.move(first.x + 1, first.y + 12);
    await page.mouse.down();
    await page.mouse.move(first.x + 60, first.y + 14, { steps: 4 });
    await page.mouse.move(first.x + 400, first.y + 12, { steps: 4 });
    await page.mouse.up();
    assert.equal(await state(), '[One two three]\n\nFour five six');
    assert.deepEqual((await page.evaluate(() => window.focusedByClick)).slice(-2), [false, true], 'focused by the next click');
    // From then on a click only moves the caret.
    await page.mouse.click(line.x + line.width - 20, line.y + 12);
    assert.equal(await state(), 'One two three\n\nFour five six[]');
    assert.equal((await page.evaluate(() => window.focusedByClick)).length, 3, 'the focus stays');
    // A click and at once Ctrl+F, before any timer runs: what is typed next is for the find field.
    await page.evaluate(() => {
        document.activeElement.blur();
        document.querySelector('.cm-content').addEventListener('focus', () => {
            scheduler.postTask(() => document.querySelector('.filter-input input').focus(), { priority: 'user-blocking' });
        }, { once: true });
    });
    await page.mouse.click(line.x + 20, line.y + 12);
    await page.waitForTimeout(50);
    assert.equal(await page.evaluate(() => document.activeElement === document.querySelector('.filter-input input')), true, 'the focus is not taken back');
    await ctx.close();
}

async function demoClickBelow(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Marknote overhaul")');
    await page.click('.row:has-text("Feature list")'); // ends with a code block
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    const source = async () => {
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-source');
        const text = (await page.locator('.cm-line').allTextContents()).join('\n');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-live');
        return text;
    };
    const box = await page.locator('.cm-scroller').boundingBox();
    // Scrolled to the end, the bottom of the editor is the space under the text.
    const clickBelow = async () => {
        await page.evaluate(() => {
            const s = document.querySelector('.cm-scroller');
            s.scrollTop = s.scrollHeight;
        });
        await page.mouse.click(box.x + box.width / 2, box.y + box.height - 40);
    };
    await clickBelow();
    await page.keyboard.type('After the code');
    assert.match(await source(), /```\n\nAfter the code$/);
    // Again: the last line has text, so another paragraph starts.
    await clickBelow();
    await page.keyboard.type('One more');
    assert.match(await source(), /After the code\n\nOne more$/);
    // An empty last paragraph is reused, not doubled.
    await page.keyboard.press('Enter');
    await clickBelow();
    await page.keyboard.type('Third');
    assert.match(await source(), /One more\n\nThird$/);
    // Enter: a new paragraph. Shift+Enter: a new line in the same one. In a list: its next item.
    await page.keyboard.press('Shift+Enter');
    await page.keyboard.type('goes on');
    await page.keyboard.press('Enter');
    await page.keyboard.type('Fourth');
    await page.keyboard.press('Enter');
    await page.keyboard.type('- a');
    await page.keyboard.press('Enter');
    await page.keyboard.type('b');
    assert.match(await source(), /One more\n\nThird {2}\ngoes on\n\nFourth\n\n- a\n- b$/);
    await setMode(page, 'Viewing');
    assert.deepEqual(await page.locator('.rendered > p').evaluateAll((ps) => ps.slice(-3).map((p) => p.innerText)), ['One more', 'Third\ngoes on', 'Fourth']);
    await ctx.close();
}

async function demoAttachments(browser, errors) {
    const ctx = await browser.newContext({ ...devices['Pixel 7'] });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Trip to Lisbon")');
    // The rendered note shows a card with the file's kind and size, and a download link.
    await setMode(page, 'Viewing');
    const card = page.locator('.rendered .attachment-card');
    await card.waitFor();
    assert.equal(await card.locator('.att-name').textContent(), 'Itinerary.pdf');
    assert.match(await card.locator('.att-meta').textContent(), /^PDF · 4\d KB$/);
    assert.match(await card.locator('.att-download').getAttribute('href'), /^blob:/);
    await card.scrollIntoViewIfNeeded();
    await shot(page, 'phone-attachment');
    // The editor shows the same card.
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-rendered-attachment .att-name:has-text("Itinerary.pdf")');
    // Attach a file from the + menu: it goes below the cursor's line, as a card.
    await page.locator('.cm-line', { hasText: 'Tram 28' }).tap();
    await page.getByRole('button', { name: 'Block type' }).tap();
    const [chooser] = await Promise.all([page.waitForEvent('filechooser'), page.locator('.block-menu button', { hasText: 'File…' }).tap()]);
    await chooser.setFiles({ name: 'Packing list.txt', mimeType: 'text/plain', buffer: Buffer.from('socks\nhat\n') });
    await page.waitForSelector('.cm-rendered-attachment .att-name:has-text("Packing list.txt")');
    // The same name again gets a number.
    await page.locator('.cm-line', { hasText: 'Tram 28' }).tap();
    await page.getByRole('button', { name: 'Block type' }).tap();
    const [again] = await Promise.all([page.waitForEvent('filechooser'), page.locator('.block-menu button', { hasText: 'File…' }).tap()]);
    await again.setFiles({ name: 'Packing list.txt', mimeType: 'text/plain', buffer: Buffer.from('more') });
    await page.waitForSelector('.cm-rendered-attachment .att-name:has-text("Packing list (2).txt")');
    await page.getByRole('button', { name: 'Source', exact: true }).click();
    await page.waitForSelector('.cm-source');
    const text = (await page.locator('.cm-line').allTextContents()).join('\n');
    assert.match(text, /Tram 28 goes up to the castle\.\n\n\[📎 Packing list \(2\)\.txt\]\(Packing%20list%20%282%29\.txt\)\n\n\[📎 Packing list\.txt\]\(Packing%20list\.txt\)/);
    await page.getByRole('button', { name: 'Source', exact: true }).click();
    await page.waitForSelector('.cm-live');
    await page.locator('.cm-rendered-attachment').first().scrollIntoViewIfNeeded();
    await page.waitForFunction(() => [...document.querySelectorAll('.cm-rendered-attachment .att-meta')].every((m) => m.textContent.includes(' · ')));
    await shot(page, 'phone-attachment-editor');
    await ctx.close();
}

/** The edges of a database's columns: dragged, they keep their place under the pointer and the other columns their widths. */
async function demoDbWidths(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Scratch")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    await page.locator('.cm-line', { hasText: 'A plain note' }).click();
    await page.keyboard.press('Control+End');
    await page.keyboard.type('\n\n/database');
    await page.waitForSelector('.cm-tooltip-autocomplete');
    await page.keyboard.press('Enter');
    const source = async () => {
        const mode = await page.locator('.rendered').count() ? 'Viewing' : 'Editing';
        await setMode(page, 'Editing');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-source');
        const text = (await page.locator('.cm-line').allTextContents()).join('\n');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await setMode(page, mode);
        return JSON.parse(/marknote-db (\{.*\}) -->/.exec(text)[1]).columns;
    };
    for (const [mode, home] of [['Editing', '.cm-db'], ['Viewing', '.rendered']]) {
        await setMode(page, mode);
        await page.waitForSelector(`${home} .db-view`);
        const widths = async () => {
            await page.waitForTimeout(150); // (drawn again from the note)
            return page.locator(`${home} .db-table thead th`).evaluateAll((ths) => ths.slice(1, -1).map((th) => Math.round(th.getBoundingClientRect().width)));
        };
        const drag = async (k, by, steps = 5) => {
            const b = await page.locator(`${home} .db-edge`).nth(k).boundingBox();
            const [x, y] = [b.x + b.width / 2, b.y + b.height / 2];
            await page.mouse.move(x, y);
            await page.mouse.down();
            await page.mouse.move(x + by, y + 3, { steps });
            const under = await page.locator(`${home} .db-edge`).nth(k).boundingBox();
            await page.mouse.up();
            return under.x + under.width / 2 - x; // how far the edge went along
        };
        const near = (a, b, what) => a.forEach((v, i) => assert.ok(Math.abs(v - b[i]) <= 2, `${mode}, ${what}: ${a} instead of ${b}`));
        // A cell being edited: what is typed in it is kept, and the caret.
        await page.locator(`${home} .db-row input.db-input`).first().click();
        await page.keyboard.press('Control+a');
        await page.keyboard.type(`Typed ${mode}`);
        const before = await widths();
        assert.ok(Math.abs((await drag(0, 90)) - 90) <= 2);
        near(await widths(), [before[0] + 90, before[1], before[2]], 'wider');
        await page.waitForFunction((v) => document.activeElement?.value === v, `Typed ${mode}`);
        if (mode === 'Editing') await shot(page, 'database-widths');
        await drag(1, -300);
        near(await widths(), [before[0] + 90, 40, before[2]], 'as narrow as can be');
        if (mode === 'Editing') {
            await page.getByRole('button', { name: 'Undo', exact: true }).click();
            near(await widths(), [before[0] + 90, before[1], before[2]], 'undone');
            await page.getByRole('button', { name: 'Redo', exact: true }).click();
            near(await widths(), [before[0] + 90, 40, before[2]], 'redone');
        }
        // Less than the note is wide: the others stay as they are, and the rest is empty.
        await drag(0, -200);
        near(await widths(), [before[0] - 110, 40, before[2]], 'narrower than the note');
        await drag(0, 200);
        const stored = await source();
        near([stored.Name.width, stored.Status.width, stored.Date.width], [before[0] + 90, 40, before[2]], 'stored');
        await page.waitForSelector(`${home} .db-view`);
        near(await widths(), [before[0] + 90, 40, before[2]], 'after a look at the source');
        assert.ok(await page.locator(`${home} .db-row input.db-input`).first().evaluate((i, v) => i.value === v, `Typed ${mode}`));
        // Much wider than the note: it scrolls, and the edge stays under the pointer.
        await drag(0, 500, 20);
        assert.ok(await page.locator(`${home} .db-scroll`).evaluate((s) => s.scrollWidth > s.clientWidth + 100));
        assert.ok(await page.locator(`${home} .db-view`).evaluate((v) => v.getBoundingClientRect().right < innerWidth), `${mode}: the note got wider`);
        // A click does nothing; a double click takes the width away, as the column's menu does.
        await page.locator(`${home} .db-edge`).nth(1).click();
        assert.equal((await widths())[1], 40);
        await page.locator(`${home} .db-edge`).nth(1).dblclick();
        await page.waitForFunction((h) => (document.querySelectorAll(`${h} .db-table thead th`)[2]?.getBoundingClientRect().width ?? 0) > 100, home);
        for (const name of ['Name', 'Date']) {
            await page.locator(`${home} .db-colhead`, { hasText: name }).click();
            await page.click(`${home} .db-colmenu button:has-text("Default width")`);
            await page.waitForFunction((h) => document.querySelector(`${h} .db-table`) && !document.querySelector(`${h} .db-colmenu`), home);
        }
        // Without a width there is nothing to take away; Escape closes the menu, and leaves the note in its mode.
        await page.locator(`${home} .db-colhead`, { hasText: 'Date' }).click();
        await page.locator(`${home} .db-colmenu button`, { hasText: 'Move →' }).waitFor();
        assert.equal(await page.locator(`${home} .db-colmenu button:has-text("Default width")`).count(), 0);
        await page.locator(`${home} .db-colmenu input`).first().click();
        await page.keyboard.press('Escape');
        await page.waitForFunction((h) => document.querySelector(`${h} .db-table`) && !document.querySelector('.db-colmenu'), home);
        assert.ok(Object.values(await source()).every((c) => c.width === undefined));
        await page.waitForSelector(`${home} .db-view`);
        near(await widths(), before, 'as at first');
    }
    await ctx.close();
}

/** The text in the editor, with "‸" at the caret ("«", "»" around what is selected); the review data line is "@". */
const edited = (page) => page.evaluate(() => {
    const { state } = document.querySelector('.cm-content').cmTile.view;
    const text = state.doc.toString();
    const { from, to, empty } = state.selection.main;
    const marked = empty ? `${text.slice(0, from)}‸${text.slice(from)}` : `${text.slice(0, from)}«${text.slice(from, to)}»${text.slice(to)}`;
    return marked.replace(/<!-- marknote-review \{.*\} -->/, '@');
});
/** Puts a text in the editor, the caret where its "‸" is. */
const edit = (page, text) => page.evaluate((t) => {
    const { view } = document.querySelector('.cm-content').cmTile;
    view.dispatch({ changes: { from: 0, to: view.state.doc.length, insert: t.replace('‸', '') }, selection: { anchor: t.indexOf('‸') } });
    view.focus();
}, text);
async function openScratch(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 860 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Scratch")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    return page;
}

/** The line with the comments at the end of a note is not shown: nothing is typed or deleted there, and the caret stays out of it. */
async function demoNoteEnd(browser, errors) {
    const page = await openScratch(browser, errors);
    const data = '<!-- marknote-review {"comments":{"c1":{"posts":[{"author":"Ann","text":"hi","time":"2026-01-01T00:00:00Z"}],"status":"open"}}} -->\n';
    const start = `{==One==}{#c1}\n\nLa‸st\n\n${data}`;
    for (const mode of ['Editing', 'Suggesting']) {
        await setMode(page, mode);
        const typed = (t) => (mode === 'Editing' ? t : `{++${t}++}{#s}`);
        const now = async () => (await edited(page)).replace(/\{#s[a-z0-9]+\}/g, '{#s}').replace(/‸(\+\+\}\{#s\})/, '$1‸');
        await edit(page, start);
        for (const key of ['ArrowDown', 'ArrowDown', 'Control+End', 'ArrowRight']) await page.keyboard.press(key);
        assert.equal(await now(), '{==One==}{#c1}\n\nLast‸\n\n@\n');
        await page.keyboard.press('Delete');
        assert.equal(await now(), '{==One==}{#c1}\n\nLast‸\n\n@\n');
        await page.keyboard.press('Enter');
        await page.keyboard.type('new');
        assert.equal(await now(), `{==One==}{#c1}\n\nLast\n\n${typed('new')}‸\n\n@\n`);
        for (let i = 0; i < 4; ++i) await page.keyboard.press('Backspace');
        assert.match(await now(), /^\{==One==\}\{#c1\}\n\nLast\n*‸\n\n@\n$/);
    }
    await setMode(page, 'Editing');
    await edit(page, start);
    await page.keyboard.press('Control+a');
    assert.equal(await edited(page), '«{==One==}{#c1}\n\nLast»\n\n@\n');
    // A click below the text continues the note, over that line too.
    await edit(page, start);
    const box = await page.locator('.cm-scroller').boundingBox();
    await page.mouse.click(box.x + 200, box.y + box.height - 20);
    await page.keyboard.type('more');
    assert.equal(await edited(page), '{==One==}{#c1}\n\nLast\n\nmore‸\n\n@\n');
    await page.context().close();
}

/** Bold, italic …: the same key or button takes them off again. */
async function demoStyles(browser, errors) {
    const page = await openScratch(browser, errors);
    await edit(page, '- one\n- two‸');
    await page.keyboard.press('Control+a');
    await page.keyboard.press('Control+b');
    assert.equal(await edited(page), '- **«one**\n- **two»**');
    await page.getByRole('button', { name: 'Bold (Ctrl+B)', exact: true }).or(page.getByRole('button', { name: 'Bold', exact: true })).first().click();
    assert.equal(await edited(page), '- «one\n- two»');
    await edit(page, 'Say ‸');
    await page.keyboard.press('Control+i');
    await page.keyboard.type('this');
    await page.keyboard.press('Control+i');
    await page.keyboard.type(' now');
    assert.equal(await edited(page), 'Say *this* now‸');
    await page.keyboard.press('Control+ArrowLeft');
    await page.keyboard.press('Control+Shift+x');
    assert.equal(await edited(page), 'Say *this* ~~‸now~~');
    // A code block's fence is longer than one in its text, and goes as a whole.
    await edit(page, 'One\n```\ntwo\n```‸');
    await page.keyboard.press('Control+a');
    await page.keyboard.press('Control+Alt+c');
    assert.equal(await edited(page), '````\n«One\n```\ntwo\n```»\n````');
    await page.keyboard.press('Control+Alt+c');
    assert.equal(await edited(page), '«One\n```\ntwo\n```»');
    await page.context().close();
}

/** The "/" and ":" menus: what goes best with the text comes first, and Enter picks it however quickly it follows. */
async function demoMenus(browser, errors) {
    const page = await openScratch(browser, errors);
    for (const [typed, made] of [['/di', '---\n‸'], ['/h2', '## ‸'], ['/tod', '- [ ] ‸'], [':fire', '🔥‸'], ['/usr', '/usr\n\n‸'], ['/ or', '/ or\n\n‸']]) {
        for (const wait of [0, 400]) {
            await edit(page, 'Top\n\n‸');
            await page.keyboard.type(typed);
            await page.waitForTimeout(wait);
            await page.keyboard.press('Enter');
            const now = await edited(page);
            assert.ok(now.startsWith('Top\n\n') && now.endsWith(made), `${typed} ${wait}: ${now}`);
        }
    }
    await edit(page, '‸');
    await page.keyboard.type('/co');
    await page.waitForSelector('.cm-tooltip-autocomplete li[aria-selected]:has-text("Code block")');
    await page.keyboard.press('Tab');
    assert.equal(await edited(page), '```\n‸\n```');
    // Closed with Escape, it picks nothing.
    await edit(page, '‸');
    await page.keyboard.type('/co');
    await page.waitForSelector('.cm-tooltip-autocomplete');
    await page.keyboard.press('Escape');
    await page.keyboard.press('Enter');
    assert.equal(await edited(page), '/co\n\n‸');
    await page.context().close();
}

/** The cells of a database in the editor: a click next to them, cells with a link, undo, Enter in a table with a filter. */
async function demoDbCells(browser, errors) {
    const page = await openScratch(browser, errors);
    const note = (rows, view = '{}') => `Top‸\n\n<!-- marknote-db {"columns":{"Id":{"type":"number"},"Name":{"type":"text"}},"view":${view}} -->\n| Id | Name |\n| ---: | --- |\n${rows}\n\nEnd`;
    const rows = async () => (await edited(page)).split('\n').filter((l) => /^\| \d? ?\|/.test(l)).join('\n');
    const value = () => page.evaluate(() => document.activeElement?.value);
    await edit(page, note('| 1 | alpha |\n| 2 | a [b](b.md) |\n| 3 | c [d](d.md) |'));
    // A click next to the cells: what was typed is kept, and the table stays a table.
    await page.click('.cm-db [data-key="0:1"]');
    await page.keyboard.press('End');
    await page.keyboard.type('!');
    await page.click('.cm-db .db-shown');
    assert.equal(await rows(), '| 1 | alpha! |\n| 2 | a [b](b.md) |\n| 3 | c [d](d.md) |');
    await page.waitForTimeout(100);
    assert.equal(await page.locator('.cm-db .db-table').count(), 1);
    assert.match(await edited(page), /^Top‸/);
    // A cell with a link is a text field when it is clicked, each time.
    for (const [key, text] of [['1:1', 'a [b](b.md)'], ['2:1', 'c [d](d.md)']]) {
        await page.locator(`.cm-db [data-key="${key}"]`).click({ position: { x: 3, y: 8 } });
        assert.equal(await value(), text);
        await page.keyboard.press('Control+a');
        await page.keyboard.type(`x${key[0]}`);
    }
    await page.keyboard.press('Enter');
    assert.equal(await rows(), '| 1 | alpha! |\n| 2 | x1 |\n| 3 | x2 |\n|  |  |');
    // Undo goes on with the note when there is nothing more to undo in the cell, and after the row with the caret is gone.
    await page.keyboard.type('new');
    await page.keyboard.press('Control+z');
    assert.equal(await value(), '');
    await page.keyboard.press('Control+z');
    assert.equal(await rows(), '| 1 | alpha! |\n| 2 | x1 |\n| 3 | c [d](d.md) |');
    await page.keyboard.press('Control+z');
    assert.equal(await rows(), '| 1 | alpha! |\n| 2 | a [b](b.md) |\n| 3 | c [d](d.md) |');
    assert.equal(await page.locator('.cm-db .db-table').count(), 1);
    // Escape leaves the cell as it was, and the note in the editor.
    await page.click('.cm-db [data-key="0:1"]');
    await page.keyboard.type('zz');
    await page.keyboard.press('Escape');
    assert.equal((await rows()).split('\n')[0], '| 1 | alpha! |');
    await page.waitForSelector('.cm-content');
    // No row is made that the filter would hide.
    await edit(page, note('| 1 | one |\n| 2 | two |', '{"filter":{"and":[{"col":"Id","op":"gt","value":"1"}]}}'));
    await page.click('.cm-db [data-key="1:1"]');
    await page.keyboard.press('Enter');
    assert.equal(await rows(), '| 1 | one |\n| 2 | two |');
    await page.context().close();
}

/** A CSV file becomes a table or a database block, from its card or the block's menu, in the editor and in the note as shown. */
async function demoCsv(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Scratch")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    const drop = async (name, text) => {
        const t = await page.evaluateHandle(([n, s]) => {
            const d = new DataTransfer();
            d.items.add(new File([s], n, { type: 'text/csv' }));
            return d;
        }, [name, text]);
        const box = await page.locator('.cm-scroller').boundingBox();
        await page.dispatchEvent('.cm-scroller', 'drop', { dataTransfer: t, clientX: box.x + 200, clientY: box.y + box.height - 5 });
        await page.waitForSelector(`.cm-rendered-attachment .att-name:has-text("${name}")`);
    };
    const source = async () => {
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-source');
        const text = (await page.locator('.cm-line').allTextContents()).join('\n');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-live');
        return text;
    };
    // From the card, to a table.
    await drop('Prices.csv', 'Item;Price\nTea;1,50\nCoffee | black;2\n');
    await page.click('.cm-rendered-attachment .att-convert');
    await shot(page, 'csv-convert');
    await page.click('.popup-menu button:has-text("Convert to table")');
    await page.waitForSelector('.toast:has-text("2 rows of “Prices.csv”")');
    await page.waitForSelector('.cm-live table td:has-text("Coffee | black")');
    assert.match(await source(), /matter\.\n\n\| Item \| Price \|\n\| --- \| ---: \|\n\| Tea \| 1,50 \|\n\| Coffee \\\| black \| 2 \|/);
    // One step to undo.
    await page.click('.cm-content h1, .cm-line:has-text("Scratch")');
    await page.keyboard.press('Control+z');
    await page.waitForSelector('.cm-rendered-attachment .att-name:has-text("Prices.csv")');
    await page.keyboard.press('Control+y');
    await page.waitForSelector('.cm-live table td:has-text("Tea")');
    // From the block's menu, to a database with types.
    await drop('Tasks.csv', 'Task,Due,Done\nCall,2026-12-31,yes\nWrite,2027-01-02,no\n');
    await page.locator('.cm-rendered-attachment').hover();
    await page.locator('.cm-block-grip').click();
    await page.click('.cm-block-menu button:has-text("Convert to database")');
    await page.waitForSelector('.cm-live .database, .cm-live [class*="db-"]');
    assert.match(await source(), /<!-- marknote-db \{"columns":\{"Done":\{"type":"checkbox"\},"Due":\{"type":"date"\},"Task":\{"type":"text"\}\},"view":\{\}\} -->\n\| Task \| Due \| Done \|\n\| --- \| --- \| --- \|\n\| Call \| 2026-12-31 \| \[x\] \|/);
    await shot(page, 'csv-database');
    // In the note as shown; and a file that is empty says so.
    await drop('More.tsv', 'a\tb\n1\t2\n');
    await drop('None.csv', '\n');
    await setMode(page, 'Viewing');
    const card = (name) => page.locator(`.rendered .attachment-card:has-text("${name}") .att-convert`);
    await card('None.csv').click();
    await page.click('.popup-menu button:has-text("Convert to table")');
    await page.waitForSelector('.toast.error:has-text("“None.csv” is empty")');
    await card('More.tsv').click();
    await page.click('.popup-menu button:has-text("Convert to table")');
    await page.waitForSelector('.rendered table th:text-is("a")');
    assert.equal(await page.locator('.rendered .attachment-card').count(), 1);
    await ctx.close();
}

async function demoAttachmentDrops(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Projects")');
    await page.click('.row:has-text("Scratch")');
    await setMode(page, 'Editing');
    await page.waitForSelector('.cm-content');
    const source = async () => {
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-source');
        const text = (await page.locator('.cm-line').allTextContents()).join('\n');
        await page.getByRole('button', { name: 'Source', exact: true }).click();
        await page.waitForSelector('.cm-live');
        return text;
    };
    // + › Attachment: an empty block, shown as a drop zone.
    await page.locator('.cm-line', { hasText: 'A plain note' }).click();
    await page.getByRole('button', { name: 'Block type' }).click();
    await page.locator('.block-menu button', { hasText: /^Attachment/ }).click();
    await page.waitForSelector('.cm-rendered-attachment-empty');
    assert.match(await source(), /A plain note without front matter\.\n\n\[📎\]\(\)/);
    await shot(page, 'attachment-empty-block');
    // Clicking it chooses a file, which fills it.
    const [chooser] = await Promise.all([page.waitForEvent('filechooser'), page.locator('.cm-rendered-attachment-empty').click()]);
    await chooser.setFiles({ name: 'Notes.txt', mimeType: 'text/plain', buffer: Buffer.from('hello') });
    await page.waitForSelector('.cm-rendered-attachment .att-name:has-text("Notes.txt")');
    assert.doesNotMatch(await source(), /\[📎\]\(\)/);
    // Dropping a file onto the editor adds it as an attachment where it was dropped.
    const target = await page.locator('.cm-line', { hasText: 'A plain note' }).boundingBox();
    const dt = await page.evaluateHandle(() => {
        const t = new DataTransfer();
        t.items.add(new File(['%PDF'], 'Dropped.pdf', { type: 'application/pdf' }));
        return t;
    });
    await page.dispatchEvent('.cm-content', 'drop', { dataTransfer: dt, clientX: target.x + 20, clientY: target.y + target.height - 4 });
    await page.waitForSelector('.cm-rendered-attachment .att-name:has-text("Dropped.pdf")');
    assert.match(await source(), /A plain note without front matter\.\n\n\[📎 Dropped\.pdf\]\(Dropped\.pdf\)/);
    // A new block becomes the files dropped on it, without making an attachment block first; a mark shows it.
    const files = (list) => page.evaluateHandle((names) => {
        const t = new DataTransfer();
        for (const [name, type, data] of names) t.items.add(new File([Uint8Array.from(atob(data), (c) => c.charCodeAt(0))], name, { type }));
        return t;
    }, list);
    const dot = 'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==';
    await page.locator('.cm-line', { hasText: 'A plain note' }).click();
    await page.keyboard.press('End');
    await page.keyboard.press('Enter');
    const fresh = await page.locator('.cm-activeLine').boundingBox();
    const over = { clientX: fresh.x + 30, clientY: fresh.y + fresh.height / 2 };
    const two = await files([['Plan (1).pdf', 'application/pdf', 'eA=='], ['dot.png', 'image/png', dot]]);
    await page.dispatchEvent('.cm-content', 'dragover', { dataTransfer: two, ...over });
    await page.waitForSelector('.cm-file-drop.visible.into');
    await shot(page, 'attachment-drop-into');
    await page.dispatchEvent('.cm-content', 'drop', { dataTransfer: two, ...over });
    await page.waitForSelector('.cm-rendered-attachment .att-name:has-text("Plan (1).pdf")');
    await page.waitForSelector('.cm-live img[src^="blob:"]');
    assert.equal(await page.locator('.cm-file-drop.visible').count(), 0);
    await page.keyboard.type('Go on'); // in a new block below them
    assert.match(await source(), /A plain note without front matter\.\n\n\[📎 Plan \(1\)\.pdf\]\(Plan%20%281%29\.pdf\)\n\n!\[dot\]\([^)\n]+\.png\)\n\nGo on\n\n\[📎 Dropped\.pdf\]/);
    // Below the text of the note: at its end. And beside the note a file does not take the app's place.
    const view = await page.locator('.cm-scroller').boundingBox();
    const last = await files([['Last.txt', 'text/plain', 'eA==']]);
    await page.dispatchEvent('.cm-scroller', 'drop', { dataTransfer: last, clientX: view.x + 200, clientY: view.y + view.height - 5 });
    await page.waitForSelector('.cm-rendered-attachment .att-name:has-text("Last.txt")');
    assert.match((await source()).trim(), /\[📎 Last\.txt\]\(Last\.txt\)$/);
    const kept = await page.evaluate((dataTransfer) => {
        const e = new DragEvent('drop', { bubbles: true, cancelable: true, dataTransfer });
        document.querySelector('.tree').dispatchEvent(e);
        return e.defaultPrevented;
    }, last);
    assert.ok(kept);
    // In the rendered view, an empty block is filled by choosing a file too.
    await page.locator('.cm-line', { hasText: 'A plain note' }).click();
    await page.getByRole('button', { name: 'Block type' }).click();
    await page.locator('.block-menu button', { hasText: /^Attachment/ }).click();
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered .attachment-empty');
    const [chooser2] = await Promise.all([page.waitForEvent('filechooser'), page.locator('.rendered .attachment-empty').click()]);
    await chooser2.setFiles({ name: 'Later.txt', mimeType: 'text/plain', buffer: Buffer.from('x') });
    await page.waitForSelector('.rendered .attachment-card .att-name:has-text("Later.txt")');
    assert.equal(await page.locator('.rendered .attachment-empty').count(), 0);
    await ctx.close();
}

async function demoManualOrder(browser, errors) {
    const page = await browser.newPage({ viewport: { width: 1360, height: 820 } });
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.evaluate(() => localStorage.setItem('marknote.settings', JSON.stringify({ sort: 'manual' })));
    await page.reload();
    await page.getByRole('button', { name: /Personal/ }).click();
    await page.waitForSelector('.tree .row');
    // A notebook with just two notes: put the second above the first.
    await page.click('.notebook-actions, .tree-panel .toolbar [aria-label="New note"]');
    await page.fill('.dialog input', 'Apples');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    await setMode(page, 'Viewing');
    const titles = () => page.locator('.tree .row .row-title').allTextContents();
    assert.deepEqual(await titles(), ['Apples', 'Recipes']);
    const a = await page.locator('.row:has-text("Recipes")').boundingBox();
    const b = await page.locator('.row:has-text("Apples")').boundingBox();
    await page.mouse.move(a.x + 60, a.y + a.height / 2);
    await page.mouse.down();
    await page.mouse.move(a.x + 70, a.y + a.height / 2 - 10, { steps: 3 });
    await page.mouse.move(b.x + 80, b.y + b.height * 0.2, { steps: 8 });
    await page.waitForSelector('.row.drop-before');
    await shot(page, 'manual-order-drag');
    await page.mouse.up();
    await page.waitForFunction(() => document.querySelector('.tree .row .row-title')?.textContent === 'Recipes');
    assert.deepEqual(await titles(), ['Recipes', 'Apples']);
    await page.close();
}

async function demoEncrypted(browser, errors) {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
    const page = await ctx.newPage();
    watch(page, errors);
    await page.goto(BASE + '?demo');
    await page.click('.notebook:has-text("Private")');
    await page.waitForSelector('.tree .row:has-text("Gift ideas")');
    assert.equal(await page.locator('.tree .row:has-text("vault")').count(), 0);
    await page.click('.row:has-text("Gift ideas")');
    await page.waitForSelector('.locked-note');
    assert.equal(await page.locator('.rendered').count(), 0);
    await shot(page, 'encrypted-locked');
    await page.fill('.locked-note input', 'wrong');
    await page.click('.locked-note button.primary');
    await page.waitForSelector('.locked-note .error');
    await page.fill('.locked-note input', 'demo password');
    await page.click('.locked-note button.primary');
    await page.waitForSelector('.rendered h1:has-text("Gift ideas")', { timeout: 15000 });
    await page.waitForSelector('.meta-strip .chip:has-text("family")');
    await shot(page, 'encrypted-unlocked');
    // Lock again from the notebook toolbar: back to the unlock form.
    await page.getByRole('button', { name: 'Lock notebook' }).click();
    await page.waitForSelector('.locked-note');
    // Recovery key path is offered.
    await page.click('.locked-note .link-button');
    await page.waitForSelector('.locked-note input.mono');
    await ctx.close();
}

/** Nothing typed is lost (docs/sync.md), with the browser's own storage and locks: tabs closed at any moment, two tabs offline. */
async function realTabs(browser, errors) {
    const google = fakeGoogle();
    const ctx = await browser.newContext({ viewport: { width: 1200, height: 800 } });
    let wait = 0; // ms, for each request
    let asked = 0; // when Google was last asked for something
    await ctx.route('https://www.googleapis.com/**', async (route) => {
        await new Promise((r) => setTimeout(r, wait));
        await google.handle(route).catch(() => {}); // (the tab can be gone by then)
        asked = Date.now();
    });
    await ctx.route('https://accounts.google.com/**', (route) => {
        const url = new URL(route.request().url());
        const back = new URL(url.searchParams.get('redirect_uri'));
        back.hash = new URLSearchParams({ access_token: 'test-token', token_type: 'Bearer', expires_in: '3599', scope: 'https://www.googleapis.com/auth/drive.file', state: url.searchParams.get('state') }).toString();
        return route.fulfill({ status: 302, headers: { location: back.toString() } });
    });
    const signIn = await ctx.newPage();
    await signIn.goto(BASE + '#setup=' + CLIENT);
    await signIn.click('button:has-text("Sign in with Google")');
    await signIn.click('.notebook:has-text("Work")');
    await signIn.click('.row:has-text("Plan")');
    await signIn.waitForSelector('.note-panel');
    await signIn.close();
    const plan = google.byName('Plan.md');
    const open = async () => {
        const page = await ctx.newPage();
        watch(page, errors);
        await page.goto(BASE); // (the note that was open last)
        await page.waitForSelector('.note-title:has-text("Plan")');
        await setMode(page, 'Editing');
        await page.waitForSelector('.cm-content');
        return page;
    };
    const typeAt = async (page, text, find) => {
        await page.locator(`.cm-line:has-text("${find}")`).first().click();
        await page.keyboard.press('End');
        await page.keyboard.type(text);
    };
    const until = async (what, check) => {
        for (let i = 0; i < 100 && !check(); ++i) await new Promise((r) => setTimeout(r, 100));
        assert.ok(check(), `${what}: ${plan.content}`);
    };

    // Closed 50 ms after the last key, and while the save is on its way.
    for (const [ms, words] of [[50, 'at once'], [600, 'in between'], [1400, 'while saving']]) {
        const page = await open();
        wait = 500;
        await typeAt(page, ` closed ${words}`, 'Ship the web app');
        await page.waitForTimeout(ms);
        await page.close({ runBeforeUnload: false });
        wait = 0;
        const next = await open();
        await until(`closed ${words}`, () => plan.content.includes(`closed ${words}`));
        assert.ok((await next.textContent('.cm-content')).includes(`closed ${words}`), 'and it shows');
        await next.close();
    }

    // Two tabs offline, each with an edit: both arrive.
    const [one, two] = [await open(), await open()];
    await ctx.setOffline(true);
    await typeAt(one, ' and more', '# Plan');
    await typeAt(two, ' too', 'Ship the web app');
    for (const page of [one, two]) await page.waitForSelector('.save-status:has-text("Saved on this device")');
    await ctx.setOffline(false);
    await until('both tabs', () => plan.content.includes('# Plan and more') && /Ship the web app.* too/.test(plan.content));
    assert.equal([...google.nodes.values()].filter((n) => n.name.includes('(conflict')).length, 0);

    // Deleted elsewhere while it is edited here: it comes back.
    // (Once the refresh of coming back online is over: one that sees the deletion before anything is typed closes the note.)
    while (Date.now() - asked < 1000) await one.waitForTimeout(100);
    plan.trashed = true;
    await typeAt(one, ' again', '# Plan');
    await until('deleted elsewhere', () => google.byName('Plan.md')?.content.includes('# Plan and more again'));
    await one.waitForSelector('.toast:has-text("deleted on another device")');
    await ctx.close();
}

async function realMode(browser, errors) {
    const google = fakeGoogle();
    const ctx = await browser.newContext({ viewport: { width: 1200, height: 800 } });
    await ctx.route('https://www.googleapis.com/**', google.handle);
    let authUrl = null;
    await ctx.route('https://accounts.google.com/**', (route) => {
        authUrl = new URL(route.request().url());
        // Google sends the user back with a token in the fragment.
        const back = new URL(authUrl.searchParams.get('redirect_uri'));
        back.hash = new URLSearchParams({
            access_token: 'test-token', token_type: 'Bearer', expires_in: '3599',
            scope: 'https://www.googleapis.com/auth/drive.file', state: authUrl.searchParams.get('state'),
        }).toString();
        return route.fulfill({ status: 302, headers: { location: back.toString() } });
    });
    const page = await ctx.newPage();
    watch(page, errors);
    const served = [];
    page.on('request', (r) => r.url().startsWith(BASE) && served.push(r.url()));

    // No client ID: setup screen.
    await page.goto(BASE);
    await page.waitForSelector('.client-form');
    await shot(page, 'setup');

    // Setup link: the client ID arrives in the fragment, which is never requested from the server.
    await page.goto(BASE + '#setup=' + CLIENT);
    await page.waitForSelector('button:has-text("Sign in with Google")');
    assert.ok(!page.url().includes('setup='), 'fragment removed from the address bar');
    assert.ok(!served.some((u) => u.includes(CLIENT)), 'client ID never sent to the web server');
    assert.equal(await page.evaluate(() => localStorage.getItem('marknote.clientId')), CLIENT);

    // Another one's link does not take its place unasked: signing in would give them the notes.
    const asked = [];
    for (const use of [false, true]) {
        page.once('dialog', (d) => {
            asked.push(d.message());
            return use ? d.accept() : d.dismiss();
        });
        await page.goto(BASE + '#setup=' + CLIENT.replace('1234', '6666'));
        await page.waitForSelector('button:has-text("Sign in with Google")');
        await page.waitForFunction(() => !location.hash);
        assert.equal(await page.evaluate(() => localStorage.getItem('marknote.clientId')), use ? CLIENT.replace('1234', '6666') : CLIENT);
    }
    assert.ok(asked.length === 2 && asked[0].includes(CLIENT.replace('1234', '6666')), asked.join());
    page.once('dialog', (d) => d.accept());
    await page.goto(BASE + '#setup=' + CLIENT);
    await page.waitForFunction((id) => localStorage.getItem('marknote.clientId') === id, CLIENT);

    // Inside another page it does not run.
    const outer = await ctx.newPage();
    await outer.route('https://other.example/', (r) => r.fulfill({ contentType: 'text/html', body: `<iframe src="${BASE}" width="800" height="600"></iframe>` }));
    await outer.goto('https://other.example/');
    await outer.frameLocator('iframe').locator('a:has-text("Open Marknote in a tab of its own")').waitFor();
    assert.equal(await outer.frameLocator('iframe').locator('button').count(), 0);
    await outer.close();

    await page.click('button:has-text("Sign in with Google")');
    await page.waitForSelector('.notebook:has-text("Work")', { timeout: 10000 });
    assert.equal(authUrl.searchParams.get('client_id'), CLIENT);
    assert.equal(authUrl.searchParams.get('response_type'), 'token');
    assert.equal(authUrl.searchParams.get('scope'), 'https://www.googleapis.com/auth/drive.file');
    assert.ok(!authUrl.searchParams.has('client_secret'));
    assert.ok(!page.url().includes('access_token'), 'token removed from the address bar');

    await page.click('.notebook:has-text("Work")');
    await page.click('.row:has-text("Plan")');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.rendered h1');
    // Images come from Drive (alt=media) as blobs.
    await page.waitForFunction(() => document.querySelector('.rendered img')?.src.startsWith('blob:'));
    await page.locator('.rendered input.task').check();
    await page.waitForTimeout(600);
    assert.match(google.byName('Plan.md').content, /- \[x\] Ship the web app/);

    // Edited on another device meanwhile, elsewhere in the note: merged.
    const plan = google.byName('Plan.md');
    const md5 = (t) => require('node:crypto').createHash('md5').update(t).digest('hex');
    plan.content = plan.content.replace('# Plan', '# Plan (desktop edit)');
    plan.md5Checksum = md5(plan.content);
    await setMode(page, 'Editing');
    await page.click('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.type('\nPhone edit');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.toast:has-text("both changes are in it")');
    assert.match(google.byName('Plan.md').content, /# Plan \(desktop edit\)[\s\S]*Phone edit/);
    await page.waitForSelector('.rendered h1:has-text("desktop edit")');
    assert.ok(![...google.nodes.values()].some((n) => n.name.includes('(conflict')));

    // The same lines edited on both: the phone's text stays, the desktop's is the copy.
    plan.content = plan.content.replace('Phone edit', 'Desktop rewrite');
    plan.md5Checksum = md5(plan.content);
    await setMode(page, 'Editing');
    await page.click('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.type(' again');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.toast.warning:has-text("Your version stays here")');
    const copy = [...google.nodes.values()].find((n) => /^Plan \(conflict .*\)\.md$/.test(n.name));
    assert.ok(copy, 'conflict copy created');
    assert.match(copy.content, /Desktop rewrite/);
    assert.match(google.byName('Plan.md').content, /Phone edit\s*again/);
    assert.match(await page.textContent('.rendered'), /Phone edit\s*again/);
    await shot(page, 'real-conflict');

    // New note goes to Drive with front matter.
    await page.getByRole('button', { name: 'New note', exact: true }).click();
    await page.fill('.dialog input', 'From the web');
    await page.click('.dialog button.primary');
    await page.waitForSelector('.cm-content');
    const created = google.byName('From the web.md');
    assert.match(created.content, /^---\nid: [0-9A-Z]{26}\ncreated: \d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\n---\n\n# From the web\n$/);
    assert.equal(google.nodes.get(created.parents[0]).name, 'Work');

    // Offline: the edit waits on this device and uploads when back online.
    await setMode(page, 'Viewing');
    await ctx.setOffline(true);
    await page.evaluate(() => dispatchEvent(new Event('offline')));
    await setMode(page, 'Editing');
    await page.click('.cm-content');
    await page.keyboard.press('Control+End');
    await page.keyboard.type('\nWritten offline');
    await setMode(page, 'Viewing');
    await page.waitForSelector('.banner:has-text("Offline")');
    await shot(page, 'real-offline');
    assert.doesNotMatch(google.byName('From the web.md').content, /Written offline/);
    await ctx.setOffline(false);
    await page.evaluate(() => dispatchEvent(new Event('online')));
    for (let i = 0; i < 40 && !/Written offline/.test(google.byName('From the web.md').content); ++i) await page.waitForTimeout(250);
    assert.match(google.byName('From the web.md').content, /Written offline/);
    await page.waitForFunction(() => !document.querySelector('.banner'), null, { timeout: 8000 });

    // Changed on another device while this page was out of sight: shown when it is looked at again.
    const shownAs = (state) => page.evaluate((v) => {
        Object.defineProperty(document, 'visibilityState', { configurable: true, get: () => v });
        document.dispatchEvent(new Event('visibilitychange'));
    }, state);
    await shownAs('hidden');
    await page.waitForTimeout(5100);
    const web = google.byName('From the web.md');
    web.content += '\n\nAdded on the desktop\n';
    web.md5Checksum = md5(web.content);
    await shownAs('visible');
    await page.waitForSelector('.note-panel :text("Added on the desktop")', { timeout: 8000 });

    // Reload: notes are shown at once from this device's copy, the token is still valid.
    await page.reload();
    await page.waitForSelector('.row:has-text("From the web")');

    // "Show Markdown File in Google Drive" opens the note's own file page on drive.google.com.
    await ctx.route('https://drive.google.com/**', (route) => route.fulfill({ status: 200, contentType: 'text/html', body: '<title>Drive</title>' }));
    await page.dispatchEvent('.row:has-text("Plan.md"), .row:has-text("Plan")', 'contextmenu');
    const [drivePage] = await Promise.all([ctx.waitForEvent('page'), page.click('[role=menuitem]:has-text("Show Markdown File in Google Drive")')]);
    assert.equal(drivePage.url(), `https://drive.google.com/file/d/${google.byName('Plan.md').id}/view`);
    await ctx.close();
}

(async () => {
    const browser = await chromium.launch();
    const errors = [];
    const steps = [['demo desktop', demoDesktop], ['demo rich notes', demoRich], ['demo drag and drop', demoDrag], ['demo phone', demoPhone], ['demo block handles', demoBlockHandles], ['demo heading keys', demoHeadingKeys], ['demo format keys', demoFormatKeys], ['demo callouts', demoCallouts], ['demo same look', demoSameLook], ['demo caret below blocks', demoCaretBelowBlocks], ['demo arrows across blocks', demoArrowAcrossBlocks], ['demo folder new note', demoFolderNewNote], ['demo select all', demoSelectAll], ['demo to-do block', demoTodo], ['demo to-do drag', demoTodoDrag], ['demo database', demoDatabase], ['demo review', demoReview], ['demo suggesting', demoSuggesting], ['demo editing markers', demoEditingMarkers], ['demo pages', demoPages], ['demo actions', demoActions], ['demo database rows', demoDbRows], ['demo database in editor', demoDatabaseInEditor], ['demo google doc', demoGoogleDoc], ['demo google doc menu', demoGoogleDocMenu], ['demo google doc pictures', demoGoogleDocPictures], ['demo version history', demoVersionHistory], ['demo block menu', demoBlockMenu], ['demo note links', demoLinks], ['demo click below', demoClickBelow], ['demo focusing click', demoFocusClick], ['demo join lines', demoJoinLines], ['demo block keys', demoBlockKeys], ['demo open at once', demoOpenAtOnce], ['demo colors', demoColors], ['demo handle menu', demoHandleMenu], ['demo quick open', demoQuickOpen], ['demo image paste', demoImagePaste], ['demo image size', demoImageSize], ['demo attachments', demoAttachments], ['demo attachment drops', demoAttachmentDrops], ['demo csv', demoCsv], ['demo database widths', demoDbWidths], ['demo database cells', demoDbCells], ['demo end of a note', demoNoteEnd], ['demo styles', demoStyles], ['demo menus', demoMenus], ['demo manual order', demoManualOrder], ['demo encrypted notebook', demoEncrypted], ['app updates', appUpdates], ['real mode', realMode], ['real tabs', realTabs]];
    let failed = false;
    const [part, parts] = (process.env.E2E_PART ?? '0/1').split('/').map(Number); // E2E_PART=0/3, 1/3 and 2/3 side by side
    for (const [name, fn] of steps.filter(([n], i) => (!process.env.E2E_ONLY || n.includes(process.env.E2E_ONLY)) && i % parts === part)) {
        try {
            await fn(browser, errors);
            console.log(`ok - ${name}`);
        } catch (e) {
            failed = true;
            console.log(`not ok - ${name}\n${e.stack}`);
            if (SHOTS && lastPage && !lastPage.isClosed()) await lastPage.screenshot({ path: path.join(SHOTS, `failed-${name.replaceAll(' ', '-')}.png`) }).catch(() => {});
        }
    }
    if (errors.length) {
        failed = true;
        console.log('Browser errors:\n' + errors.join('\n'));
    }
    await browser.close();
    process.exit(failed ? 1 : 0);
})();
