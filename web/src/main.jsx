// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { render } from 'preact';
import { App } from './ui/App.jsx';
import { watchForUpdates } from './update.js';

// Not inside another page, which could lay its own buttons over this one. (The
// header for that cannot be sent from GitHub Pages.)
const framed = window.top !== window.self;
render(framed ? <p class="hint pad"><a href={location.pathname} target="_blank" rel="noopener noreferrer">Open Marknote in a tab of its own</a></p> : <App />, document.getElementById('app'));

if (!framed && (location.protocol === 'https:' || location.hostname === 'localhost')) watchForUpdates();

// A file dropped beside what takes it: the browser would leave the app and show the file.
for (const type of ['dragover', 'drop']) {
    addEventListener(type, (e) => {
        if (e.defaultPrevented || !e.dataTransfer?.types?.includes('Files')) return;
        e.preventDefault();
        e.dataTransfer.dropEffect = 'none';
    });
}

// A setup link or sign-in reply opened in a tab that already shows the app
// only changes the fragment; reload so it is handled like a fresh visit.
addEventListener('hashchange', () => {
    if (/(^|[#&])(setup|access_token|error)=/.test(location.hash)) location.reload();
});
