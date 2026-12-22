// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

/** The browser's Web Locks, as far as the library uses them. Each tab of one browser gets its own from tab(). */
export class FakeLocks {
    constructor() {
        this.queues = new Map(); // name -> promise of the last one waiting
        this.held = new Set();
    }

    tab() {
        let close;
        const closed = new Promise((resolve) => (close = resolve));
        return {
            close, // the tab is gone: what it held is free
            query: async () => ({ held: [...this.held].map((name) => ({ name })) }),
            request: (name, fn) => {
                const run = (this.queues.get(name) ?? Promise.resolve()).then(async () => {
                    this.held.add(name);
                    try {
                        return await Promise.race([fn(), closed]);
                    } finally {
                        this.held.delete(name);
                    }
                });
                this.queues.set(name, run.catch(() => {}));
                return run;
            },
        };
    }
}
