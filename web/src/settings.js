// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Per-device preferences in localStorage (never synced, never in the repo).

const KEY = 'marknote.settings';

export const defaults = {
    rootPath: 'Marknote',
    extraNotebooks: [],
    theme: 'auto', // auto | light | dark
    fontScale: 100,
    showTags: true,
    showCreated: true,
    tagAny: false,
    searchContents: false,
    lastNotebook: '',
    lastNote: '',
    recentNotes: [], // the notes opened last, the latest first (Quick open)
    expanded: {},
    editorMode: 'live', // live | source
    sidebarWidth: 240, // wide layout: the notebooks sidebar and the note list (px), and whether they show
    treeWidth: 384,
    showSidebar: true,
    showTree: true,
    focusMode: false, // the note alone (both panels hidden), like the desktop's Focus Mode
    reviewName: '', // the author of comments and suggested edits
    showReview: true, // the comments panel beside notes that have comments or suggestions
    autoLockMinutes: 15, // encrypted notebooks: lock after this idle time (0: never)
};

export function loadSettings() {
    try {
        return { ...defaults, ...JSON.parse(localStorage.getItem(KEY) ?? '{}') };
    } catch {
        return { ...defaults };
    }
}

export function saveSettings(settings) {
    try {
        localStorage.setItem(KEY, JSON.stringify(settings));
    } catch {
        // storage full or blocked: preferences just are not remembered
    }
}
