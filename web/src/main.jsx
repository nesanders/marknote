// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { render } from 'preact';
import { App } from './ui/App.jsx';
import { watchForUpdates } from './update.js';

render(<App />, document.getElementById('app'));

if (location.protocol === 'https:' || location.hostname === 'localhost') watchForUpdates();

// A setup link or sign-in reply opened in a tab that already shows the app
// only changes the fragment; reload so it is handled like a fresh visit.
addEventListener('hashchange', () => {
    if (/(^|[#&])(setup|access_token|error)=/.test(location.hash)) location.reload();
});
