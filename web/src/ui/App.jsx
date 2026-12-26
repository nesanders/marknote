// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { VERSION, updateReady } from '../update.js';
import { useEffect, useLayoutEffect, useMemo, useRef, useState } from 'preact/hooks';
import * as Auth from '../auth.js';
import { DriveApi } from '../drive.js';
import { FakeDrive, seedDemo, seedEncryptedDemo } from '../fakedrive.js';
import { FakeDocs } from '../gdocs/fakedocs.js';
import { DocsApi } from '../gdocs/docsapi.js';
import { linkOf, docUrl } from '../gdocs/sync.js';
import { localToday } from '../todo.js';
import * as FM from '../frontmatter.js';
import { findSlug } from '../turninto.js';
import { textMask } from '../words.js';
import { noteLinkHref } from '../notelinks.js';
import { Library } from '../library.js';
import { loadSettings, saveSettings } from '../settings.js';
import { createStore, MemoryStore } from '../store.js';
import { ConfirmDialog, Dialog, IconPicker, Menu, MovePicker, PromptDialog, QuickOpen, TagEditor, UnlockDialog, ShareDocDialog } from './dialogs.jsx';
import { VersionHistory } from './VersionHistory.jsx';
import { Icon } from './icons.jsx';
import { NoteView } from './NoteView.jsx';
import { Tree } from './Tree.jsx';

/** A drag handle between two panes that sets the width of the one on its left. */
function Splitter({ width, min, max, onWidth, label }) {
    const down = (e) => {
        if (e.button !== 0) return;
        e.preventDefault();
        const start = e.clientX;
        const pane = e.currentTarget.previousElementSibling;
        let w = width;
        const move = (ev) => {
            w = Math.max(min, Math.min(max, width + ev.clientX - start));
            if (pane) pane.style.width = `${w}px`;
        };
        const up = () => {
            removeEventListener('pointermove', move);
            removeEventListener('pointerup', up);
            document.body.classList.remove('resizing');
            onWidth(Math.round(w));
        };
        document.body.classList.add('resizing');
        addEventListener('pointermove', move);
        addEventListener('pointerup', up);
    };
    const key = (e) => {
        const step = e.key === 'ArrowLeft' ? -16 : e.key === 'ArrowRight' ? 16 : 0;
        if (step) onWidth(Math.max(min, Math.min(max, width + step)));
    };
    return <div class="splitter" role="separator" aria-orientation="vertical" aria-label={label} tabIndex={0} aria-valuenow={width}
        aria-valuemin={min} aria-valuemax={max} onPointerDown={down} onKeyDown={key} onDblClick={() => onWidth(min === 170 ? 240 : 384)} />;
}

/** Like the desktop app, the open notebook's colour is the accent (selection, bullets, quotes). */
function accentStyle(color) {
    if (!color || !/^#[0-9a-f]{3,8}$|^[a-z]+$/i.test(color)) return undefined;
    return {
        '--accent': color,
        '--accent-strong': `color-mix(in srgb, ${color} 80%, black)`,
        '--selection': `color-mix(in srgb, ${color} 24%, transparent)`,
        '--hover': `color-mix(in srgb, ${color} 10%, transparent)`,
    };
}

const DEMO = new URLSearchParams(location.search).has('demo');
const README = 'https://github.com/nesanders/marknote/blob/master/web/README.md';

// ---- Links to notes ----------------------------------------------------------
// ?note=<the note's front-matter id>&nb=<notebook id>: stable across renames and
// moves, and says nothing about the note's title or place. The address bar
// always shows the open note's link, so it can be copied from there.
const LINK_KEY = 'marknote.link';

/** A link this page was opened with; kept over a sign-in redirect (which drops the query). */
function incomingLink() {
    const p = new URLSearchParams(location.search);
    try {
        if (p.get('note')) {
            const link = { note: p.get('note'), nb: p.get('nb') ?? '', at: p.get('at') ?? '' };
            sessionStorage.setItem(LINK_KEY, JSON.stringify(link));
            return link;
        }
        return JSON.parse(sessionStorage.getItem(LINK_KEY) ?? 'null');
    } catch {
        return null;
    }
}
const INCOMING_LINK = incomingLink();

/** The address of a note, from its front-matter id; `at` is a block of it (blockSlug). */
export function noteUrl(noteId, notebookId, at = '') {
    const p = new URLSearchParams(location.search);
    p.set('note', noteId);
    if (notebookId) p.set('nb', notebookId);
    else p.delete('nb');
    if (at) p.set('at', at);
    else p.delete('at');
    return `${location.origin}${location.pathname}?${p}`;
}

function useWide() {
    const query = '(min-width: 900px)';
    const [wide, setWide] = useState(() => matchMedia(query).matches);
    useEffect(() => {
        const mq = matchMedia(query);
        const on = () => setWide(mq.matches);
        mq.addEventListener('change', on);
        return () => mq.removeEventListener('change', on);
    }, []);
    return wide;
}

function applyTheme(settings) {
    const root = document.documentElement;
    if (settings.theme === 'auto') root.removeAttribute('data-theme');
    else root.setAttribute('data-theme', settings.theme);
    root.style.setProperty('--font-scale', String(settings.fontScale / 100));
}

// ---- Setup and sign-in screens ----------------------------------------------

function Welcome({ children }) {
    return (
        <main class="welcome">
            <div class="welcome-card">
                <img src="icon.svg" alt="" width="72" height="72" />
                <h1>Marknote</h1>
                {children}
            </div>
        </main>
    );
}

function ClientIdForm({ onSaved, initial = '' }) {
    const [value, setValue] = useState(initial);
    const valid = Auth.looksLikeClientId(value);
    return (
        <form class="client-form" onSubmit={(e) => {
            e.preventDefault();
            if (valid) {
                Auth.setClientId(value);
                onSaved();
            }
        }}>
            <label class="field">
                <span>OAuth client ID (type “Web application”)</span>
                <input value={value} onInput={(e) => setValue(e.target.value)} placeholder="1234-abc.apps.googleusercontent.com"
                    autocomplete="off" autocapitalize="off" spellcheck={false} />
            </label>
            {value && !valid && <p class="error">That does not look like a Google OAuth client ID.</p>}
            <button class="primary" type="submit" disabled={!valid}>Save</button>
        </form>
    );
}

function Setup({ onReady, message }) {
    return (
        <Welcome>
            <p>Your notes from Google Drive, on any device.</p>
            {message && <p class="error">{message}</p>}
            <div class="notice">
                <Icon name="info" />
                <div>
                    <p><strong>First, connect your own Google OAuth client.</strong> Marknote ships without one, so nothing about your
                        Google setup is in the app or its public repository. It is kept only in this browser.</p>
                    <p>In the Google Cloud project you use for Marknote desktop, create an OAuth client of type
                        <em> Web application</em> with:</p>
                    <dl class="kv">
                        <dt>Authorized JavaScript origin</dt><dd><code>{location.origin}</code></dd>
                        <dt>Authorized redirect URI</dt><dd><code>{Auth.redirectUri()}</code></dd>
                    </dl>
                    <p><a href={README} target="_blank" rel="noopener noreferrer">Step-by-step guide</a></p>
                </div>
            </div>
            <ClientIdForm onSaved={onReady} />
            <p class="hint">Just looking? <a href="?demo">Try the demo</a> with sample notes (nothing is saved).</p>
        </Welcome>
    );
}

function SignIn({ error, onSettings }) {
    return (
        <Welcome>
            <p>Sign in to open your notebooks in Google Drive.</p>
            {error && <p class="error">{error}</p>}
            <button class="primary big" onClick={() => Auth.signIn({})}>Sign in with Google</button>
            <p class="hint">Marknote can only see files it created in your Drive (the desktop app's synced notebooks and notes made here).</p>
            <button class="link-button" onClick={onSettings}>Change OAuth client…</button>
        </Welcome>
    );
}

// ---- Settings ------------------------------------------------------------------

function SettingsDialog({ settings, setSettings, library, account, onClose, onSignOut }) {
    const [root, setRoot] = useState(settings.rootPath);
    const [extra, setExtra] = useState(settings.extraNotebooks.join('\n'));
    const [editClient, setEditClient] = useState(false);
    const [copied, setCopied] = useState(false);
    const mayLeave = () => !library.pending || confirm(`${library.pending} change(s) have not been uploaded yet and will be lost. Sign out anyway?`);
    const setupLink = `${Auth.redirectUri()}#setup=${encodeURIComponent(Auth.clientId())}`;
    const saveFolders = () => {
        const extraNotebooks = extra.split('\n').map((l) => l.trim().replace(/^\/+|\/+$/g, '')).filter(Boolean);
        const rootPath = root.trim().replace(/^\/+|\/+$/g, '') || 'Marknote';
        if (rootPath !== settings.rootPath || extraNotebooks.join('\n') !== settings.extraNotebooks.join('\n')) {
            setSettings({ ...settings, rootPath, extraNotebooks });
        }
    };
    return (
        <Dialog title="Settings" onClose={() => {
            saveFolders();
            onClose();
        }} wide footer={<button class="primary" onClick={() => {
            saveFolders();
            onClose();
        }}>Done</button>}>
            <h3>Notebooks</h3>
            <label class="field">
                <span>Drive folder that holds your notebooks</span>
                <input value={root} onInput={(e) => setRoot(e.target.value)} placeholder="Marknote" />
            </label>
            <label class="field">
                <span>Other notebook folders (one Drive path per line)</span>
                <textarea rows={3} value={extra} onInput={(e) => setExtra(e.target.value)} placeholder="Work/Notes/Projects" />
            </label>
            <p class="hint">Use the same paths as the desktop app's sync settings. Marknote only sees folders it created.</p>

            <h3>Appearance</h3>
            <div class="row wrap">
                <label class="field inline"><span>Theme</span>
                    <select value={settings.theme} onChange={(e) => setSettings({ ...settings, theme: e.target.value })}>
                        <option value="auto">System</option><option value="light">Light</option><option value="dark">Dark</option>
                    </select>
                </label>
                <label class="field inline"><span>Text size</span>
                    <select value={settings.fontScale} onChange={(e) => setSettings({ ...settings, fontScale: Number(e.target.value) })}>
                        {[85, 100, 115, 130, 150].map((v) => <option value={v}>{v}%</option>)}
                    </select>
                </label>
                <label class="field inline"><span>Sort notes</span>
                    <select value={settings.sort ?? 'name'} onChange={(e) => setSettings({ ...settings, sort: e.target.value })}>
                        <option value="name">By name</option><option value="created">Newest first</option><option value="modified">Recently changed</option><option value="manual">Manual (drag to arrange)</option>
                    </select>
                </label>
                <label class="field inline" title="Encrypted notebooks lock themselves when unused for this long"><span>Lock encrypted notebooks after</span>
                    <select value={settings.autoLockMinutes ?? 15} onChange={(e) => setSettings({ ...settings, autoLockMinutes: Number(e.target.value) })}>
                        {[5, 15, 30, 60].map((m) => <option value={m}>{m} minutes idle</option>)}
                        <option value={0}>Never (until the page is closed)</option>
                    </select>
                </label>
            </div>
            <label class="field" title="Shown on your comments and suggested edits"><span>Your name (on comments)</span>
                <input type="text" value={settings.reviewName ?? ''} placeholder="Anonymous" onChange={(e) => setSettings({ ...settings, reviewName: e.target.value.trim() })} />
            </label>
            <label class="check"><input type="checkbox" checked={settings.showTags} onChange={(e) => setSettings({ ...settings, showTags: e.target.checked })} /> Show tags in the list</label>
            <label class="check"><input type="checkbox" checked={settings.showCreated} onChange={(e) => setSettings({ ...settings, showCreated: e.target.checked })} /> Show created date in the list</label>

            {!DEMO && <>
                <h3>Google account</h3>
                <p>{account ? <>Signed in as <strong>{account}</strong>.</> : 'Signed in.'}</p>
                <div class="row wrap">
                    <button onClick={() => mayLeave() && onSignOut()}>Sign Out</button>
                    <button disabled={library.pending > 0} title={library.pending ? 'Upload waiting changes first' : ''} onClick={async () => {
                        await library.store.clear();
                        location.reload();
                    }}>Clear Offline Copy</button>
                </div>
                <h3>OAuth client (this device only)</h3>
                <p class="hint">Stored in this browser, not in the app or its repository. To set up another device quickly, open this
                    link there; the part after “#” is never sent to the web server.</p>
                <div class="row">
                    <input readOnly value={setupLink} onFocus={(e) => e.target.select()} aria-label="Setup link" />
                    <button onClick={async () => {
                        try {
                            await navigator.clipboard.writeText(setupLink);
                            setCopied(true);
                        } catch {
                            setCopied(false);
                        }
                    }}>{copied ? 'Copied' : 'Copy'}</button>
                </div>
                {editClient ? <ClientIdForm initial={Auth.clientId()} onSaved={() => location.reload()} /> : (
                    <div class="row wrap">
                        <button onClick={() => setEditClient(true)}>Change Client ID…</button>
                        <button class="danger" onClick={() => {
                            if (!mayLeave()) return;
                            onSignOut();
                            Auth.setClientId('');
                            location.reload();
                        }}>Forget Client ID</button>
                    </div>
                )}
            </>}
            <p class="hint">Marknote web · Version {VERSION} · <a href={README} target="_blank" rel="noopener noreferrer">Help</a></p>
        </Dialog>
    );
}

// ---- Main app ------------------------------------------------------------------

/**
 * Draws again when the library changes. Returns {rev, status}: `rev` counts changes of what is
 * in it. Whether it is online or busy is counted apart: what loads something when the library
 * changes makes it busy, and would go round in circles.
 */
function useLibraryRevision(library) {
    const [rev, setRev] = useState(0);
    const [status, setStatus] = useState(0);
    useEffect(() => {
        if (!library) return undefined;
        const bump = () => setRev((r) => r + 1);
        const tell = () => setStatus((r) => r + 1);
        const events = [['notebooks', bump], ['tree', bump], ['vault', bump], ['status', tell]];
        for (const [ev, on] of events) library.addEventListener(ev, on);
        return () => {
            for (const [ev, on] of events) library.removeEventListener(ev, on);
        };
    }, [library]);
    return { rev, status };
}

const LOOK_EVERY = 120000; // ms between looks for changes made elsewhere

function Workspace({ library, settings, setSettings, account, onSignOut }) {
    const { rev, status: statusRev } = useLibraryRevision(library);
    const wide = useWide();
    const [screen, setScreen] = useState('notebooks'); // narrow layout: notebooks | tree | note
    const [notebook, setNotebook] = useState(null);
    const [noteId, setNoteId] = useState(null);
    const openId = useRef(null);
    const idTried = useRef(new Set()); // notes given an id here
    const viewKeys = useRef(new Map()); // a note made offline keeps its open view (caret, undo) once it is uploaded
    openId.current = noteId;
    const [link, setLink] = useState(INCOMING_LINK); // a note link still to open
    const [editing, setEditing] = useState(true); // notes open in Editing mode
    const [focusNote, setFocusNote] = useState(null); // the note whose editor takes the focus on opening
    const [dialog, setDialog] = useState(null);
    const [toasts, setToasts] = useState([]);
    const [newVersion, setNewVersion] = useState(updateReady);
    useEffect(() => {
        const ready = () => setNewVersion(true);
        addEventListener('marknote-update', ready);
        return () => removeEventListener('marknote-update', ready);
    }, []);
    const [filterText, setFilterText] = useState('');
    const [filterTags, setFilterTags] = useState([]);
    const [authNeeded, setAuthNeeded] = useState(false);
    const [loading, setLoading] = useState(false);
    const filterRef = useRef(null);

    const toast = (message, kind = 'info') => {
        const id = Math.random();
        setToasts((t) => [...t, { id, message, kind }]);
        setTimeout(() => setToasts((t) => t.filter((x) => x.id !== id)), kind === 'info' ? 3500 : 8000);
    };

    const go = (next) => {
        if (wide) return;
        if (next !== screen) history.pushState({ screen: next }, '');
        setScreen(next);
    };

    useEffect(() => {
        const pop = (e) => setScreen(e.state?.screen ?? 'notebooks');
        addEventListener('popstate', pop);
        const authReq = () => setAuthNeeded(!DEMO);
        const conflicts = (e) => toast(e.detail.length === 1
            ? `“${library.items.get(e.detail[0].id) ? e.detail[0].title.replace(/ \(conflict [^)]*\)$/, '') : 'A note'}” was also changed on another device while you were offline. Your version stays in the note; the other device’s version was saved as “${e.detail[0].title}”.`
            : `${e.detail.length} notes were also changed on another device while you were offline. Your versions stay in the notes; the other device’s versions were saved as conflict copies.`, 'warning');
        const replaced = (e) => {
            viewKeys.current.set(e.detail.to, viewKeys.current.get(e.detail.from) ?? e.detail.from);
            setNoteId((id) => (id === e.detail.from ? e.detail.to : id));
        };
        const notice = (e) => toast(e.detail.text, 'warning');
        library.addEventListener('auth-required', authReq);
        library.addEventListener('conflicts', conflicts);
        library.addEventListener('notice', notice);
        library.addEventListener('replaced', replaced);
        const online = () => {
            library.setOnline(true);
            library.refresh().catch(() => {});
        };
        // What other devices did meanwhile, when this page is looked at again, and while it is.
        const look = (age) => () => document.visibilityState === 'visible' && !DEMO && library.lookForChanges(age);
        const [shown, focused] = [look(5000), look(30000)];
        document.addEventListener('visibilitychange', shown);
        addEventListener('focus', focused);
        const looking = setInterval(look(LOOK_EVERY), LOOK_EVERY / 4);
        addEventListener('online', online);
        const offline = () => library.setOnline(false);
        addEventListener('offline', offline);
        library.countPending();
        return () => {
            removeEventListener('popstate', pop);
            library.removeEventListener('auth-required', authReq);
            library.removeEventListener('conflicts', conflicts);
            library.removeEventListener('notice', notice);
            library.removeEventListener('replaced', replaced);
            removeEventListener('online', online);
            removeEventListener('offline', offline);
            document.removeEventListener('visibilitychange', shown);
            removeEventListener('focus', focused);
            clearInterval(looking);
        };
    }, [library]);

    const openNotebook = async (nb, { keepNote } = {}) => {
        setNotebook(nb);
        if (!keepNote) {
            setNoteId(null);
            setEditing(false);
        }
        setFilterTags([]);
        setLoading(true);
        try {
            await library.openNotebook(nb);
        } catch (e) {
            toast(e.message, 'error');
        } finally {
            setLoading(false);
        }
        setSettings((s) => ({ ...s, lastNotebook: nb.id }));
    };

    // Start: notebooks, then the last notebook/note.
    useEffect(() => {
        (async () => {
            setLoading(true);
            try {
                await library.loadNotebooks();
            } catch (e) {
                toast(e.message, 'error');
            }
            setLoading(false);
            const linkedNb = link && library.notebooks.find((n) => n.id === link.nb);
            const last = linkedNb ?? library.notebooks.find((n) => n.id === settings.lastNotebook) ?? (wide || link ? library.notebooks[0] : null);
            if (link && !last && !library.online) setLink({ ...link, offline: true }); // nothing cached yet
            if (last) {
                await openNotebook(last, { keepNote: true });
                const linked = link ? await openLink(link, last) : false;
                if (linked === true) {
                    // the linked note is open
                } else if (linked === 'waiting') {
                    if (!wide) {
                        history.replaceState({ screen: 'notebooks' }, '');
                        history.pushState({ screen: 'tree' }, '');
                        setScreen('tree');
                    }
                } else if (openId.current && library.items.has(openId.current)) {
                    // a note was opened while the notebook was loading
                } else if (settings.lastNote && library.items.has(settings.lastNote)) {
                    showNote(settings.lastNote);
                } else if (!wide) {
                    history.replaceState({ screen: 'notebooks' }, '');
                    history.pushState({ screen: 'tree' }, '');
                    setScreen('tree');
                }
            }
        })();
    }, [library, settings.rootPath, settings.extraNotebooks.join('\n')]);

    const note = noteId ? library.items.get(noteId) : null;

    /** Shows a note at start-up (on phones: notebooks › tree › note, so Back works). */
    const [goTo, setGoTo] = useState(null); // {id, at}: a block of a note to go to
    const showNote = (id, at = '') => {
        setNoteId(id);
        if (at) setGoTo({ id, at });
        if (!wide) {
            if (screen !== 'tree') {
                history.replaceState({ screen: 'notebooks' }, '');
                history.pushState({ screen: 'tree' }, '');
            }
            history.pushState({ screen: 'note' }, '');
            setScreen('note');
        }
    };

    const doneWithLink = () => {
        setLink(null);
        try {
            sessionStorage.removeItem(LINK_KEY);
        } catch {
            // private mode
        }
    };

    /** Waits for `nb` to be unlocked, then opens the linked note (see the effect below). */
    const waitForUnlock = (l, nb) => {
        setLink({ ...l, waiting: true });
        setDialog(<UnlockDialog library={library} name={nb.name} onClose={() => {
            setDialog(null);
            if (library.hasLockedNotes()) {
                doneWithLink(); // cancelled
                toast('The linked note was not found in your unlocked notebooks.', 'warning');
            }
        }} />);
        return 'waiting';
    };

    /**
     * Opens a linked note: in the open notebook, else in the others. A note in
     * a locked notebook (its id is encrypted too) waits for the unlock.
     */
    const openLink = async (l, opened) => {
        let item = library.findByNoteId(l.note);
        let locked = !item && library.hasLockedNotes() ? opened : null;
        for (const nb of library.notebooks) {
            if (item) break;
            if (nb === opened) continue;
            await openNotebook(nb, { keepNote: true });
            item = library.findByNoteId(l.note);
            if (!item && !locked && library.hasLockedNotes()) locked = nb;
        }
        if (!item && locked) {
            if (library.notebook !== locked) await openNotebook(locked, { keepNote: true });
            return waitForUnlock(l, locked);
        }
        if (!item && !library.online) {
            // Offline: this device may not have the note yet. Try again once online.
            setLink({ ...l, offline: true });
            toast('You are offline: the linked note opens when the connection is back.', 'warning');
            return false;
        }
        doneWithLink();
        if (!item) {
            toast('The linked note was not found. It may have been deleted, or be in a notebook that is not added here.', 'warning');
            return false;
        }
        showNote(item.id, l.at);
        return true;
    };

    // A link opened offline: try again when the connection is back.
    useEffect(() => {
        if (!link?.offline) return undefined;
        const retry = async () => {
            if (!library.notebooks.length) await library.loadNotebooks().catch(() => {});
            const start = library.notebooks.find((n) => n.id === link.nb) ?? library.notebook ?? library.notebooks[0];
            if (!start) return;
            if (library.notebook !== start) await openNotebook(start, { keepNote: true });
            else await library.refresh().catch(() => {});
            openLink({ note: link.note, nb: link.nb, at: link.at }, start);
        };
        addEventListener('online', retry);
        return () => removeEventListener('online', retry);
    }, [link]);

    // A link into a locked notebook: open the note once it is unlocked.
    useEffect(() => {
        if (!link?.waiting || !notebook) return;
        const item = library.findByNoteId(link.note);
        if (item) {
            doneWithLink();
            showNote(item.id, link.at);
        } else if (!library.hasLockedNotes()) {
            doneWithLink(); // unlocked, but the note is not in this notebook
            toast('The linked note was not found in this notebook.', 'warning');
        }
    }, [rev, link]);

    // Every note gets a stable id (as the desktop app does when it saves), so it can be linked.
    useEffect(() => {
        if (!note || note.isFolder || note.noteId || library.isLockedNote(note.id) || library.text(note.id) === undefined) return;
        // Only on text known to be Drive's current version: writing to a stale
        // cached copy (offline, or before the refresh is done) makes a conflict copy.
        if (!library.isCurrent(note.id)) return;
        if (idTried.current.has(note.id)) return; // (once: one that fails is not tried again and again)
        idTried.current.add(note.id);
        library.editFrontMatter(note.id, (raw) => raw).catch(() => {});
    }, [noteId, rev, statusRev]);

    // The notes opened last, for Quick open.
    useEffect(() => {
        if (!noteId || !library.items.has(noteId)) return;
        setSettings((s) => (s.recentNotes?.[0] === noteId ? s : { ...s, recentNotes: [noteId, ...(s.recentNotes ?? []).filter((id) => id !== noteId)].slice(0, 50) }));
    }, [noteId, Boolean(note)]);

    // The address bar shows the open note's link.
    useEffect(() => {
        if (link) return; // still opening one
        const p = new URLSearchParams(location.search);
        if (note && !note.isFolder && note.noteId) {
            p.set('note', note.noteId);
            p.set('nb', notebook?.id ?? '');
        } else {
            p.delete('note');
            p.delete('nb');
        }
        p.delete('at');
        const query = p.toString();
        const url = location.pathname + (query ? `?${query}` : '');
        if (url !== location.pathname + location.search) history.replaceState(history.state, '', url);
    }, [noteId, note?.noteId, notebook?.id, link]);

    const copyLink = async (item, at = '') => {
        try {
            if (item.noteId) {
                // Right away: Safari only allows copying during the click itself.
                await navigator.clipboard.writeText(noteUrl(item.noteId, notebook?.id, at));
            } else {
                const url = library.editFrontMatter(item.id, (raw) => raw).then(() => noteUrl(library.items.get(item.id)?.noteId, notebook?.id, at));
                if (typeof ClipboardItem !== 'undefined' && navigator.clipboard.write) {
                    await navigator.clipboard.write([new ClipboardItem({ 'text/plain': url.then((u) => new Blob([u], { type: 'text/plain' })) })]);
                } else {
                    await navigator.clipboard.writeText(await url);
                }
            }
            toast('Link copied');
        } catch (e) {
            toast(`Could not copy the link: ${e.message}`, 'error');
        }
    };

    /** A copied link to a note of this notebook as a page link (docs/pages.md) for the note `from`; null for any other text. */
    const pageLink = (text, from, now) => {
        if (!/^https?:\/\/\S+$/.test(text.trim())) return null;
        const url = new URL(text.trim());
        const id = url.origin === location.origin && url.pathname === location.pathname && url.searchParams.get('note');
        const target = id && library.findByNoteId(id);
        if (!target) return null;
        const at = url.searchParams.get('at') ?? '';
        const body = at && (target.id === from.id ? now : FM.split(library.text(target.id) ?? '').body);
        const line = body ? findSlug(body, at) : -1;
        // (A heading: with its text.)
        const heading = line >= 0 && /^[ \t>]*(?:\[!\w+\][+-]?[ \t]*)?#{1,6}[ \t]/.test(body.split('\n')[line]) ? textMask(body).split('\n')[line].replaceAll('\0', '').trim() : '';
        const name = `${target.title}${heading && heading !== target.title ? ` › ${heading}` : ''}`.replace(/[[\]]/g, '');
        const href = noteLinkHref(library.pathOf(from.id) ?? '', library.pathOf(target.id));
        return `[${name}](${href}${at ? `#${encodeURIComponent(at)}` : ''})`;
    };

    const openNote = (item) => {
        if (link) doneWithLink(); // picking a note yourself replaces a link still waiting
        setNoteId(item.id);
        setEditing(true);
        setSettings((s) => ({ ...s, lastNote: item.id }));
        go('note');
    };

    const visible = useMemo(() => library.withIndex(() => library.filter({ text: filterText, tags: filterTags, any: settings.tagAny, contents: settings.searchContents })),
        [rev, filterText, filterTags.join('\n'), settings.tagAny, settings.searchContents]);
    const tags = useMemo(() => library.tagCounts(), [rev]);
    const counts = useMemo(() => library.withIndex(() => {
        let folders = 0;
        let notes = 0;
        const hiddenInbox = library.hiddenInboxId(); // an empty Inbox is not counted (docs/todo.md)
        for (const i of library.items.values()) {
            if (visible && !visible.has(i.id)) continue;
            if (i.id === hiddenInbox) continue;
            if (i.isFolder) folders += library.isSubpagesFolder(i) ? 0 : 1; // sub-pages folders are not shown as folders
            else ++notes;
        }
        return { folders, notes };
    }), [rev, visible]);

    // Encrypted notebooks lock themselves after a while without use.
    useEffect(() => {
        const t = setInterval(() => library.autoLock(settings.autoLockMinutes ?? 15), 30000);
        return () => clearInterval(t);
    }, [library, settings.autoLockMinutes]);

    const lockNow = () => {
        library.lock(); // the open note saves its edit first ('before-lock')
        setEditing(false);
    };

    // Wide layout: either panel can be hidden; Focus Mode hides both.
    const showSidebar = settings.showSidebar && !settings.focusMode;
    const showTree = settings.showTree && !settings.focusMode;
    const togglePanel = (which) => setSettings((x) => (x.focusMode
        ? { ...x, focusMode: false, showSidebar: which === 'showSidebar' ? true : x.showSidebar, showTree: which === 'showTree' ? true : x.showTree }
        : { ...x, [which]: !x[which] }));
    const toggleFocus = () => setSettings((x) => ({ ...x, focusMode: !x.focusMode }));

    // Keyboard shortcuts (desktop browsers). (At once: the next key may come right after a dialog closes.)
    useLayoutEffect(() => {
        const key = (e) => {
            if (dialog) return;
            const mod = e.ctrlKey || e.metaKey;
            if (mod && e.key.toLowerCase() === 'e' && !e.shiftKey) {
                e.preventDefault();
                filterRef.current?.focus();
            } else if (mod && notebook && !e.shiftKey && ((e.code === 'KeyP' && !e.altKey) || (e.code === 'KeyO' && e.altKey))) {
                e.preventDefault(); // (the browser's printing)
                quickOpen();
            } else if (mod && e.key.toLowerCase() === 'n' && notebook) {
                e.preventDefault();
                newNote(null);
            } else if (mod && e.shiftKey && e.key.toLowerCase() === 'l') {
                e.preventDefault();
                lockNow();
            } else if (e.key === 'F9' && wide && !mod) {
                e.preventDefault();
                togglePanel(e.shiftKey ? 'showTree' : 'showSidebar');
            } else if (e.key === 'Escape' && editing && !e.defaultPrevented) { // (not when it closed the find box or a list in the editor)
                setEditing(false);
            }
        };
        addEventListener('keydown', key);
        return () => removeEventListener('keydown', key);
    });

    const toggleTag = (t) => setFilterTags((cur) => (cur.includes(t) ? cur.filter((x) => x !== t) : [...cur, t]));

    // ---- actions ----
    const quickOpen = () => setDialog(<QuickOpen library={library} recent={settings.recentNotes ?? []} onClose={() => setDialog(null)} onPick={async (n) => {
        if (n.notebook) await openNotebook(n.notebook, { keepNote: true });
        const item = n.item ?? library.items.get(n.id);
        if (item) openNote(item);
        else toast(`“${n.title}” is not in “${n.notebook.name}” anymore.`, 'warning');
    }} />);
    const newNote = (parentId) => setDialog(
        <PromptDialog title="New Note" label="Name" initial="" okText="Create"
            onOk={async (name) => {
                const item = await library.createNote(parentId, name);
                if (parentId) setSettings((s) => ({ ...s, expanded: { ...s.expanded, [parentId]: true } }));
                openNote(item);
                setEditing(true);
                setFocusNote(item.id); // a new note: ready to type
            }} onClose={() => setDialog(null)} />,
    );
    // The hover button on a folder: a note named by today's date, at once (a second one that day gets " 2", " 3"…).
    const quickNote = async (folder) => {
        try {
            const item = await library.createNote(folder.id, localToday());
            setSettings((s) => ({ ...s, expanded: { ...s.expanded, [folder.id]: true } }));
            openNote(item);
            setEditing(true);
            setFocusNote(item.id);
        } catch (e) {
            toast(`Could not create the note: ${e.message}`, 'error');
        }
    };
    // A sub-page of a note (docs/pages.md).
    const newSubpage = (parent) => setDialog(
        <PromptDialog title="New Sub-page" label={`Name (under “${parent.title}”)`} initial="" okText="Create" hint={library.online ? null : 'Needs a connection.'}
            onOk={async (name) => {
                const item = await library.createSubpage(parent.id, name);
                setSettings((s) => ({ ...s, expanded: { ...s.expanded, [parent.id]: true } }));
                openNote(item);
                setEditing(true);
                setFocusNote(item.id);
            }} onClose={() => setDialog(null)} />,
    );
    const newFolder = (parentId) => setDialog(
        <PromptDialog title="New Folder" label="Name" okText="Create" hint={library.online ? null : 'Needs a connection.'}
            onOk={async (name) => {
                await library.createFolder(parentId, name);
                if (parentId) setSettings((s) => ({ ...s, expanded: { ...s.expanded, [parentId]: true } }));
            }} onClose={() => setDialog(null)} />,
    );
    const rename = (item) => setDialog(
        <PromptDialog title={item.isFolder ? 'Rename Folder' : 'Rename Note'} label="Name" initial={item.title} okText="Rename"
            onOk={(name) => library.rename(item.id, name)} onClose={() => setDialog(null)} />,
    );
    const remove = (item) => setDialog(
        <ConfirmDialog title={item.isFolder ? 'Delete Folder' : 'Delete Note'} danger okText="Move to Trash"
            message={item.isFolder ? `Move “${item.title}” and everything in it to the Google Drive trash?`
                : library.subpageCount(item.id) ? `Move “${item.title}” and its ${library.subpageCount(item.id)} sub-page${library.subpageCount(item.id) === 1 ? '' : 's'} to the Google Drive trash? You can restore them from there.`
                    : `Move “${item.title}” to the Google Drive trash? You can restore it from there.`}
            onOk={async () => {
                await library.trash(item.id);
                if (noteId && !library.items.has(noteId)) {
                    setNoteId(null);
                    go('tree');
                }
            }} onClose={() => setDialog(null)} />,
    );
    const pickIcon = (item) => setDialog(
        <IconPicker title={`Icon for “${item.title}”`} current={item.icon}
            onPick={(icon) => (item.isFolder ? library.setFolderIcon(item.id, icon) : library.setIcon(item.id, icon)).catch((e) => toast(e.message, 'error'))}
            onClose={() => setDialog(null)} />,
    );
    const editTags = (item) => setDialog(
        <TagEditor noteTitle={item.title} tags={item.tags} allTags={tags} onChange={(t) => library.setTags(item.id, t)} onClose={() => setDialog(null)} />,
    );
    const move = (item) => setDialog(<MovePicker library={library} item={item} onClose={() => setDialog(null)} />);
    const versionHistory = (item) => setDialog(<VersionHistory library={library} item={item} toast={toast} onClose={() => setDialog(null)} />);

    // The file on drive.google.com, where Google's own Share dialog is.
    const driveUrl = (id, isFolder) => (isFolder ? `https://drive.google.com/drive/folders/${id}` : `https://drive.google.com/file/d/${id}/view`);
    // A note's own Markdown file on Drive, unlike its Google Doc (googleDocItem).
    const showInDrive = (id, isFolder) => ({
        label: isFolder ? 'Show in Google Drive' : 'Show Markdown File in Google Drive', icon: 'drive',
        hint: isFolder ? undefined : 'The note itself: its .md file, as Marknote stores it', hidden: DEMO, disabled: id.startsWith('local-') || !library.online,
        action: () => window.open(driveUrl(id, isFolder), '_blank', 'noopener'),
    });

    // Share as Google Doc (docs/gdocs.md): opens the note, which publishes it.
    const [gdocRequest, setGdocRequest] = useState(null);
    // The linked Google Doc's link, to paste elsewhere (hidden for notes without one).
    const copyDocLinkItem = (item) => {
        const link = linkOf(library.text(item.id) ?? '');
        return {
            label: 'Copy Google Doc Link', icon: 'link', hidden: !link,
            action: () => navigator.clipboard.writeText(docUrl(link.docId))
                .then(() => toast('Google Doc link copied.'))
                .catch(() => toast('Could not copy the link.', 'error')),
        };
    };
    const googleDocItem = (item) => {
        const link = linkOf(library.text(item.id) ?? '');
        if (link) return { label: 'Share Linked Google Doc…', icon: 'gdoc', hint: 'Its link, and Google’s sharing settings', action: () => setDialog(<ShareDocDialog url={docUrl(link.docId)} onClose={() => setDialog(null)} />) };
        const why = !library.docs ? 'Not available' : library.vault ? 'Notes in encrypted notebooks cannot be published' : '';
        return {
            label: 'Share as Google Doc…',
            icon: 'gdoc',
            hint: 'Publish a formatted copy others can comment on; it stays in sync',
            disabled: Boolean(why) || !library.online || library.isLockedNote(item.id) || item.pending,
            action: () => setDialog(
                <ConfirmDialog title="Share as Google Doc" okText="Share"
                    message={`Publish “${item.title}” as a Google Doc in your Google Drive? Text, comments and suggested edits stay in sync both ways while the note is open in Marknote.`}
                    onOk={() => {
                        openNote(item);
                        setGdocRequest({ id: item.id, at: Date.now() });
                    }} onClose={() => setDialog(null)} />,
            ),
        };
    };

    const itemMenu = (item) => setDialog(
        <Menu title={item.title} onClose={() => setDialog(null)} items={item.isFolder ? [
            { label: 'New Note Here…', icon: 'plus', action: () => newNote(item.id) },
            { label: 'New Folder Here…', icon: 'folderNew', action: () => newFolder(item.id), disabled: !library.online },
            { separator: true },
            { label: 'Rename…', icon: 'rename', action: () => rename(item), disabled: !library.online },
            { label: 'Move…', icon: 'move', action: () => move(item), disabled: !library.online },
            { label: 'Set Icon…', icon: 'smile', action: () => pickIcon(item), disabled: !library.online },
            showInDrive(item.id, true),
            { separator: true },
            { label: 'Delete Folder…', icon: 'trash', danger: true, action: () => remove(item), disabled: !library.online },
        ] : [
            { label: 'Open', icon: 'eye', action: () => openNote(item) },
            { label: 'New Sub-page…', icon: 'plus', action: () => newSubpage(item), disabled: !library.online || item.pending || item.id.startsWith('local-') },
            { label: 'Rename…', icon: 'rename', action: () => rename(item), disabled: !library.online || item.pending },
            { label: 'Move…', icon: 'move', action: () => move(item), disabled: !library.online || item.pending },
            { label: 'Set Icon…', icon: 'smile', action: () => pickIcon(item) },
            { label: 'Edit Tags…', icon: 'tag', action: () => editTags(item) },
            { label: 'Copy Link', icon: 'link', action: () => copyLink(item), disabled: library.isLockedNote(item.id) },
            { label: 'Version History…', icon: 'history', hint: 'Earlier versions: restore one or save it as a copy', action: () => versionHistory(item), disabled: library.isLockedNote(item.id) },
            showInDrive(item.id, false),
            googleDocItem(item),
            copyDocLinkItem(item),
            { separator: true },
            { label: 'Delete Note…', icon: 'trash', danger: true, action: () => remove(item), disabled: !library.online && !item.id.startsWith('local-') },
        ]} />,
    );

    const notebookMenu = () => setDialog(
        <Menu title={notebook.name} onClose={() => setDialog(null)} items={[
            { label: 'New Note', icon: 'plus', action: () => newNote(null) },
            { label: 'Quick Open…', icon: 'search', hint: 'A note by part of its name (Ctrl+P)', action: quickOpen },
            { label: 'New Folder…', icon: 'folderNew', action: () => newFolder(null), disabled: !library.online },
            { label: 'Set Notebook Icon…', icon: 'smile', action: () => setDialog(
                <IconPicker title={`Icon for “${notebook.name}”`} current={notebook.dir?.['X-Marknote-Emoji']}
                    onPick={(icon) => library.setFolderIcon(null, icon).then(() => library.loadNotebooks())} onClose={() => setDialog(null)} />), disabled: !library.online },
            { separator: true },
            { label: 'Expand All', icon: 'chevron', action: () => setSettings((s) => ({ ...s, expanded: Object.fromEntries([...library.items.values()].filter((i) => i.isFolder).map((i) => [i.id, true])) })) },
            { label: 'Collapse All', icon: 'back', action: () => setSettings((s) => ({ ...s, expanded: {} })) },
            { label: 'Refresh', icon: 'refresh', action: () => library.refresh().catch((e) => toast(e.message, 'error')) },
            showInDrive(notebook.id, true),
            ...(library.encrypted ? [
                { separator: true },
                library.locked
                    ? { label: 'Unlock…', icon: 'unlock', action: () => setDialog(<UnlockDialog library={library} name={notebook.name} onClose={() => setDialog(null)} />) }
                    : { label: 'Lock Notebook', icon: 'lock', action: lockNow },
            ] : []),
        ]} />,
    );

    const openPath = (href, from) => {
        const target = library.noteAt(from.id, href);
        let at = href.split('#')[1] ?? '';
        try {
            at = decodeURIComponent(at);
        } catch {
            // keep it as written
        }
        if (target) {
            openNote(target);
            if (at) setGoTo({ id: target.id, at });
        } else toast(`No note at “${href.split('#')[0]}” in this notebook.`, 'warning');
    };

    // ---- layout ----
    const status = !library.online ? { icon: 'offline', text: 'Offline — showing the copy on this device' }
        : library.pending ? { icon: 'cloud', text: `${library.pending} change(s) waiting to upload${library.flushError ? ` (${library.flushError})` : ''}` } : null;

    const sidebar = (
        <nav class="sidebar" aria-label="Notebooks">
            <header class="toolbar">
                <h1 class="app-title">Marknote</h1>
                {wide && <button class="icon-button" aria-label="Hide notebooks" title="Hide notebooks (F9)" onClick={() => togglePanel('showSidebar')}><Icon name="sidebar" /></button>}
                <button class="icon-button" aria-label="New notebook" title="New notebook" disabled={!library.online} onClick={() => setDialog(
                    <PromptDialog title="New Notebook" label="Name" okText="Create" hint={`Created in “${settings.rootPath}” on Google Drive.`}
                        onOk={async (name) => {
                            const nb = await library.createNotebook(name);
                            if (nb) {
                                await openNotebook(nb);
                                go('tree');
                            }
                        }} onClose={() => setDialog(null)} />)}><Icon name="plus" /></button>
                <button class="icon-button" aria-label="Settings" title="Settings" onClick={() => setDialog(
                    <SettingsDialog settings={settings} setSettings={setSettings} library={library} account={account}
                        onSignOut={onSignOut} onClose={() => setDialog(null)} />)}><Icon name="gear" /></button>
            </header>
            <div class="notebooks">
                {library.notebooks.map((nb) => (
                    <button class={'notebook' + (notebook?.id === nb.id ? ' selected' : '')} onClick={() => {
                        openNotebook(nb);
                        go('tree');
                    }}>
                        <span class="nb-icon" style={{ '--nb-color': nb.dir?.['X-MarkNote-Color'] || 'var(--default-accent)' }}>
                            {nb.dir?.['X-Marknote-Emoji'] ? <span class="emoji">{nb.dir['X-Marknote-Emoji']}</span> : <Icon name="notebook" />}
                        </span>
                        <span class="nb-name">{nb.name}</span>
                        {nb.encrypted && <span class="nb-lock" title={notebook?.id === nb.id && !library.locked ? 'Encrypted, unlocked' : 'Encrypted'}>
                            <Icon name={notebook?.id === nb.id && !library.locked ? 'unlock' : 'lock'} size={14} /></span>}
                        {notebook?.id === nb.id && <span class="count">{counts.notes}</span>}
                    </button>
                ))}
                {!library.notebooks.length && !loading && (
                    <p class="hint pad">No notebooks in “{settings.rootPath}” yet. Sync one from Marknote desktop, or create one with +.</p>
                )}
            </div>
            {notebook && tags.length > 0 && (
                <div class="side-tags">
                    <h2>Tags</h2>
                    {tags.map((t) => (
                        <button class={'side-tag' + (filterTags.includes(t.name) ? ' selected' : '')} onClick={() => {
                            toggleTag(t.name);
                            go('tree');
                        }}>
                            <Icon name="tag" size={16} /> <span>{t.name}</span> <span class="count">{t.count}</span>
                        </button>
                    ))}
                </div>
            )}
            {account && <footer class="account" title={account}>{account}</footer>}
        </nav>
    );

    const treePanel = notebook && (
        <section class="tree-panel" aria-label={notebook.name}>
            <header class="toolbar">
                {!wide && <button class="icon-button" onClick={() => history.back()} aria-label="Notebooks"><Icon name="back" /></button>}
                <h1>{notebook.name}</h1>
                {library.encrypted && (library.locked
                    ? <button class="icon-button" aria-label="Unlock notebook" title="Encrypted and locked: unlock"
                        onClick={() => setDialog(<UnlockDialog library={library} name={notebook.name} onClose={() => setDialog(null)} />)}><Icon name="lock" /></button>
                    : <button class="icon-button" aria-label="Lock notebook" title="Encrypted: lock now (Ctrl+Shift+L)" onClick={lockNow}><Icon name="unlock" /></button>)}
                <button class="icon-button" aria-label="New note" title="New note (Ctrl+N)" disabled={library.locked}
                    onClick={() => newNote(null)}><Icon name="plus" /></button>
                <button class="icon-button" aria-label="New folder" title="New folder" disabled={!library.online} onClick={() => newFolder(null)}><Icon name="folderNew" /></button>
                <button class="icon-button" aria-label="Notebook actions" onClick={notebookMenu}><Icon name="menu" /></button>
                {wide && <button class="icon-button" aria-label="Hide note list" title="Hide note list (Shift+F9)" onClick={() => togglePanel('showTree')}><Icon name="sidebar" /></button>}
            </header>
            {loading && !library.items.size ? <p class="hint pad">Loading…</p> : (
                <Tree library={library} visible={visible} selectedId={noteId} settings={settings} setSettings={setSettings}
                    onOpen={openNote} onMenu={itemMenu} onNewNote={quickNote}
                    onPlace={(item, overId, after) => {
                        if (!library.online) {
                            toast('Arranging notes needs a connection.', 'warning');
                            return;
                        }
                        library.placeInOrder(item.id, overId, after).catch((e) => toast(e.message, 'error'));
                    }}
                    onMove={(item, parentId, underNote) => {
                        if (!library.online) {
                            toast('Moving needs a connection.', 'warning');
                            return;
                        }
                        if (underNote) {
                            const note = library.items.get(underNote);
                            library.moveUnder(item.id, underNote)
                                .then(() => {
                                    setSettings((s) => ({ ...s, expanded: { ...s.expanded, [underNote]: true } }));
                                    toast(`Moved “${item.title}” under “${note?.title}”.`);
                                })
                                .catch((e) => toast(e.message, 'error'));
                            return;
                        }
                        library.move(item.id, parentId)
                            .then(() => {
                                if (parentId) setSettings((s) => ({ ...s, expanded: { ...s.expanded, [parentId]: true } }));
                                toast(`Moved “${item.title}” to ${parentId ? `“${library.items.get(parentId)?.title}”` : 'the top level'}.`);
                            })
                            .catch((e) => toast(e.message, 'error'));
                    }} />
            )}
            <footer class="tree-footer">{counts.folders} folders, {counts.notes} notes{loading && library.items.size ? ' · updating…' : ''}</footer>
            <div class="filter-bar" role="search">
                {filterTags.length > 0 && (
                    <div class="filter-tags">
                        {filterTags.map((t) => <span class="chip">{t}<button aria-label={`Remove ${t}`} onClick={() => toggleTag(t)}><Icon name="close" size={14} /></button></span>)}
                        {filterTags.length > 1 && (
                            <button class={'toggle small' + (settings.tagAny ? ' on' : '')} aria-pressed={settings.tagAny}
                                onClick={() => setSettings((s) => ({ ...s, tagAny: !s.tagAny }))}>{settings.tagAny ? 'Any tag' : 'All tags'}</button>
                        )}
                    </div>
                )}
                <div class="filter-input">
                    <Icon name="search" size={18} />
                    <input ref={filterRef} type="search" placeholder="Filter by name, or tag:name…" value={filterText}
                        onInput={(e) => setFilterText(e.target.value)} aria-label="Filter notes" />
                </div>
                <button class={'toggle' + (settings.searchContents ? ' on' : '')} aria-pressed={settings.searchContents}
                    title="Also search inside notes" onClick={() => setSettings((s) => ({ ...s, searchContents: !s.searchContents }))}><Icon name="note" size={16} /> Contents</button>
                <button class={'toggle' + (filterTags.length ? ' on' : '')} title="Filter by tag" disabled={!tags.length} onClick={() => setDialog(
                    <Menu title="Filter by tag" onClose={() => setDialog(null)} items={tags.map(({ name: t, count: n }) => ({
                        label: `${filterTags.includes(t) ? '✓ ' : ''}${t} (${n})`, icon: 'tag', action: () => toggleTag(t),
                    }))} />)}><Icon name="tag" size={16} /> Tags</button>
                {(filterText || filterTags.length > 0) && (
                    <button class="icon-button" aria-label="Clear filter" title="Clear filter" onClick={() => {
                        setFilterText('');
                        setFilterTags([]);
                    }}><Icon name="close" size={18} /></button>
                )}
            </div>
        </section>
    );

    const notePanel = note ? (
        <NoteView key={viewKeys.current.get(note.id) ?? note.id} library={library} item={note} editing={editing} setEditing={setEditing} focusOnOpen={focusNote === note.id} revision={rev}
            live={settings.editorMode !== 'source'} setLive={(on) => setSettings((s) => ({ ...s, editorMode: on ? 'live' : 'source' }))}
            showBack={!wide} onBack={() => history.back()} toast={toast} onOpenPath={openPath} onOpenItem={openNote}
            onMenu={() => itemMenu(note)} onIcon={() => pickIcon(note)} onTags={() => editTags(note)}
            panels={wide ? { sidebar: showSidebar, tree: showTree, focus: settings.focusMode, toggle: togglePanel, toggleFocus } : null}
            fontScale={settings.fontScale} setFontScale={(v) => setSettings((x) => ({ ...x, fontScale: v }))}
            reviewName={settings.reviewName ?? ''} setReviewName={(v) => setSettings((x) => ({ ...x, reviewName: v }))}
            showReview={settings.showReview} setShowReview={(v) => setSettings((x) => ({ ...x, showReview: v }))}
            gdocRequest={gdocRequest?.id === note.id ? gdocRequest : null} onGdocRequestDone={() => setGdocRequest(null)}
            goTo={goTo?.id === note.id ? goTo.at : null} onWentTo={() => setGoTo(null)} onCopyLink={library.isLockedNote(note.id) ? null : copyLink} pageLink={pageLink} />
    ) : (
        <section class="note-panel empty"><p class="hint">{notebook ? 'Choose a note, or create one with +.' : 'Choose a notebook.'}</p></section>
    );

    return (
        <div class={'app ' + (wide ? 'wide' : 'narrow screen-' + screen)} style={{ ...accentStyle(notebook?.dir?.['X-MarkNote-Color']), '--sidebar-w': `${settings.sidebarWidth}px`, '--tree-w': `${settings.treeWidth}px` }}>
            {(authNeeded || status) && (
                <div class={'banner' + (authNeeded ? ' warn' : '')} role="status">
                    {authNeeded ? (
                        <>
                            <Icon name="info" /> <span>Your Google sign-in expired. Changes are kept on this device.</span>
                            <button class="primary" onClick={() => Auth.signIn({})}>Sign in again</button>
                        </>
                    ) : <><Icon name={status.icon} /> <span>{status.text}</span></>}
                </div>
            )}
            <div class="panes">
                {(wide ? showSidebar : screen === 'notebooks') && sidebar}
                {wide && showSidebar && <Splitter width={settings.sidebarWidth} min={170} max={420} onWidth={(w) => setSettings((x) => ({ ...x, sidebarWidth: w }))} label="Resize the notebooks panel" />}
                {(wide ? showTree : screen === 'tree') && (treePanel || <section class="tree-panel empty"><p class="hint pad">Choose a notebook.</p></section>)}
                {wide && showTree && <Splitter width={settings.treeWidth} min={220} max={640} onWidth={(w) => setSettings((x) => ({ ...x, treeWidth: w }))} label="Resize the note list" />}
                {(wide || screen === 'note') && notePanel}
            </div>
            {dialog}
            <div class="toasts" aria-live="polite">
                {newVersion && <div class="toast update">
                    <span>A new version of Marknote is ready.</span>
                    <button onClick={() => location.reload()}>Reload</button>
                    <button onClick={() => setNewVersion(false)}>Later</button>
                </div>}
                {toasts.map((t) => <div class={'toast ' + t.kind}>{t.message}</div>)}
            </div>
        </div>
    );
}

export function App() {
    const [settings, setSettingsState] = useState(loadSettings);
    const setSettings = (next) => setSettingsState((prev) => {
        const value = typeof next === 'function' ? next(prev) : next;
        saveSettings(value);
        return value;
    });
    useEffect(() => applyTheme(settings), [settings.theme, settings.fontScale]);

    const [phase, setPhase] = useState('start'); // start | setup | signin | ready
    const [message, setMessage] = useState('');
    const [account, setAccount] = useState(DEMO ? 'Demo' : Auth.accountHint());
    const [showClient, setShowClient] = useState(false);

    const library = useMemo(() => {
        if (phase !== 'ready') return null;
        if (DEMO) {
            const drive = seedDemo(new FakeDrive());
            drive.ready = seedEncryptedDemo(drive).catch((e) => console.error("demo seeding failed", e)).then(() => {
                drive.ready = null;
            });
            drive.latency = 120;
            const lib = new Library({ drive, store: new MemoryStore(), rootPath: 'Marknote' });
            lib.docs = drive.docs = new FakeDocs(); // Google Docs links (docs/gdocs.md), in memory
            window.marknoteDemo = { drive, docs: lib.docs }; // for the end-to-end tests
            return lib;
        }
        const lib = new Library({
            drive: new DriveApi(() => Auth.token()),
            store: createStore(),
            rootPath: settings.rootPath,
            extraNotebooks: settings.extraNotebooks,
        });
        lib.docs = new DocsApi(() => Auth.token());
        return lib;
    }, [phase === 'ready']);

    useEffect(() => {
        if (library) {
            library.rootPath = settings.rootPath;
            library.extraNotebooks = settings.extraNotebooks;
        }
    }, [library, settings.rootPath, settings.extraNotebooks.join('\n')]);

    useEffect(() => {
        if (DEMO) {
            setPhase('ready');
            return;
        }
        const r = Auth.handleRedirect({
            mayReplace: (id) => confirm(`This link sets up Marknote with another Google OAuth client:\n\n${id}\n\nWhoever owns that client is asked for access to your notes when you sign in. Only go on if it is your own. Use it?`),
        });
        if (r.error) setMessage(r.error);
        if (!Auth.clientId()) {
            setPhase('setup');
            return;
        }
        if (Auth.token()) {
            setPhase('ready');
            if (r.signedIn || !Auth.accountHint()) {
                new DriveApi(() => Auth.token()).about().then((u) => {
                    const email = u.emailAddress ?? u.displayName ?? '';
                    Auth.setAccountHint(email);
                    setAccount(email);
                }).catch(() => {});
            }
            return;
        }
        if (!navigator.onLine) {
            setPhase('ready'); // offline: work from this device's copy
            return;
        }
        if (Auth.canTrySilent() && !r.silentFailed) {
            Auth.signIn({ silent: true });
            return;
        }
        setPhase('signin');
    }, []);

    if (phase === 'start') return <Welcome><p class="hint">Starting…</p></Welcome>;
    if (phase === 'setup') return <Setup message={message} onReady={() => setPhase('signin')} />;
    if (phase === 'signin' || showClient) {
        return showClient ? (
            <Welcome>
                <p>Change the OAuth client used on this device.</p>
                <ClientIdForm initial={Auth.clientId()} onSaved={() => {
                    Auth.forgetToken();
                    setShowClient(false);
                    setPhase('signin');
                }} />
                <button class="link-button" onClick={() => setShowClient(false)}>Cancel</button>
            </Welcome>
        ) : <SignIn error={message} onSettings={() => setShowClient(true)} />;
    }
    return (
        <>
            {DEMO && <div class="demo-banner">Demo with sample notes — changes are not saved. The “Private” notebook’s password is “demo password”. <a href="./">Leave demo</a></div>}
            <Workspace library={library} settings={settings} setSettings={setSettings} account={account}
                onSignOut={() => {
                    Auth.signOut();
                    library.store.clear().finally(() => location.reload());
                }} />
        </>
    );
}
