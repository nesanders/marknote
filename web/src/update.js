// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// New versions. The app's files come from the service worker's cache, so a page
// keeps running the version it was loaded with while a new one is fetched. Once
// the new one is there, the page is loaded again if nothing was done in it yet;
// otherwise it says so ('marknote-update') and the user chooses when.

/** The version of the code that runs (of its sources; the same code, the same version). */
export const VERSION = typeof __APP_VERSION__ === 'undefined' ? 'dev' : __APP_VERSION__;

export let updateReady = false;

export function watchForUpdates() {
    const sw = navigator.serviceWorker;
    if (!sw) return;
    let touched = false;
    const touch = () => (touched = true);
    for (const type of ['pointerdown', 'keydown', 'input']) addEventListener(type, touch, { capture: true, passive: true });
    // The first worker ever takes over a page that is already the newest.
    let controlled = !!sw.controller;
    sw.addEventListener('controllerchange', () => {
        if (!controlled) {
            controlled = true;
            return;
        }
        if (updateReady) return;
        updateReady = true;
        if (!touched) location.reload();
        else dispatchEvent(new Event('marknote-update'));
    });
    sw.register('sw.js', { updateViaCache: 'none' }).then((reg) => {
        // A page left open: look when it is shown again, and every hour.
        const look = () => reg.update().catch(() => {});
        document.addEventListener('visibilitychange', () => document.visibilityState === 'visible' && look());
        setInterval(look, 3600 * 1000);
    }).catch(() => {});
}
