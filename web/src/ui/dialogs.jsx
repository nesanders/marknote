// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { useEffect, useLayoutEffect, useMemo, useRef, useState } from 'preact/hooks';
import { Icon, ItemIcon } from './icons.jsx';
import { normalizeTag } from '../frontmatter.js';
import { EMOJI } from './emoji.js';
import { noteLinkHref } from '../notelinks.js';
import { find } from '../quickopen.js';
import * as Todo from '../todo.js';
import { cardLine } from '../actions.js';
import { capture, destinationsOf } from '../actionflow.js';
import { openDuePicker, closeDuePicker } from './duepicker.js';
import { openDestinationPicker, closeDestinationPicker, destinationPickerOpen } from './destpicker.js';

export function Dialog({ title, onClose, children, footer, wide, className = '' }) {
    const ref = useRef(null);
    // (At once: what is typed right after the key that opened it is for the dialog.)
    useLayoutEffect(() => {
        const key = (e) => e.key === 'Escape' && onClose();
        document.addEventListener('keydown', key);
        // A field first, then the main button; never the close button by accident.
        const root = ref.current;
        const focusable = root?.querySelector('.dialog-body input:not([type=hidden]):not([readonly]), .dialog-body textarea, .dialog-body select')
            ?? root?.querySelector('footer button.primary, footer button.danger, .dialog-body button, footer button');
        focusable?.focus();
        return () => document.removeEventListener('keydown', key);
    }, []);
    return (
        <div class="overlay" onClick={(e) => e.target === e.currentTarget && onClose()}>
            <div class={'dialog' + (wide ? ' wide' : '') + (className ? ' ' + className : '')} role="dialog" aria-modal="true" aria-label={title} ref={ref}>
                <header>
                    <h2>{title}</h2>
                    <button class="icon-button" onClick={onClose} aria-label="Close"><Icon name="close" /></button>
                </header>
                <div class="dialog-body">{children}</div>
                {footer && <footer>{footer}</footer>}
            </div>
        </div>
    );
}

export function PromptDialog({ title, label, initial = '', okText = 'OK', onOk, onClose, hint, optional = false }) {
    const [value, setValue] = useState(initial);
    const [error, setError] = useState('');
    const [busy, setBusy] = useState(false);
    const submit = async (e) => {
        e?.preventDefault();
        if (!value.trim() && !optional) return;
        setBusy(true);
        try {
            await onOk(value.trim());
            onClose();
        } catch (err) {
            setError(err.message);
            setBusy(false);
        }
    };
    return (
        <Dialog title={title} onClose={onClose}
            footer={<><button onClick={onClose}>Cancel</button><button class="primary" disabled={(!value.trim() && !optional) || busy} onClick={submit}>{okText}</button></>}>
            <form onSubmit={submit}>
                <label class="field">
                    <span>{label}</span>
                    <input value={value} autofocus onInput={(e) => setValue(e.target.value)}
                        onFocus={(e) => e.target.select()} />
                </label>
                {hint && <p class="hint">{hint}</p>}
                {error && <p class="error">{error}</p>}
            </form>
        </Dialog>
    );
}

export function ConfirmDialog({ title, message, okText = 'OK', danger, onOk, onClose }) {
    const [busy, setBusy] = useState(false);
    const [error, setError] = useState('');
    const ok = async () => {
        setBusy(true);
        try {
            await onOk();
            onClose();
        } catch (e) {
            setError(e.message);
            setBusy(false);
        }
    };
    return (
        <Dialog title={title} onClose={onClose}
            footer={<><button onClick={onClose}>Cancel</button><button class={danger ? 'danger' : 'primary'} disabled={busy} onClick={ok}>{okText}</button></>}>
            <p>{message}</p>
            {error && <p class="error">{error}</p>}
        </Dialog>
    );
}

/**
 * A note's Google Doc (docs/gdocs.md): its link to copy, and a button to its
 * sharing settings. No link opens Google's Share dialog by itself, so that
 * button opens the Doc, where Share is at the top right.
 */
export function ShareDocDialog({ url, onClose }) {
    const [copied, setCopied] = useState(false);
    const copy = async () => {
        try {
            await navigator.clipboard.writeText(url);
            setCopied(true);
        } catch {
            document.querySelector('.share-doc-url')?.select();
        }
    };
    return (
        <Dialog title="Google Doc" onClose={onClose}
            footer={<>
                <button onClick={onClose}>Done</button>
                <button class="primary" onClick={() => window.open(url, '_blank', 'noopener')}
                    title="Opens the Doc in Google Docs; choose Share at the top right">Open Sharing Settings</button>
            </>}>
            <p>This note is shared as a Google Doc. Comments and suggested edits made there sync back here.</p>
            <label class="field">
                <span>Link</span>
                <div class="share-doc-row">
                    <input class="share-doc-url" value={url} readonly onFocus={(e) => e.target.select()} aria-label="Google Doc link" />
                    <button onClick={copy}>{copied ? 'Copied' : 'Copy'}</button>
                </div>
            </label>
            <p class="hint">Only you can open the Doc until you share it. Open Sharing Settings opens the Doc in Google Docs: choose <strong>Share</strong> at the top right to add people or let anyone with the link comment.</p>
        </Dialog>
    );
}

/** A menu: a popover on wide screens, an action sheet on phones. */
export function Menu({ title, items, onClose }) {
    return (
        <div class="overlay sheet-overlay" onClick={(e) => e.target === e.currentTarget && onClose()}>
            <div class="sheet" role="menu" aria-label={title}>
                {title && <div class="sheet-title">{title}</div>}
                {items.filter((it) => it && !it.hidden).map((it) => it.separator ? <hr /> : (
                    <button role="menuitem" class={'sheet-item' + (it.danger ? ' danger-text' : '')} disabled={it.disabled}
                        onClick={() => {
                            onClose();
                            it.action();
                        }}>
                        <Icon name={it.icon ?? 'note'} /> <span class="sheet-label">{it.label}{it.hint && <small class="sheet-hint">{it.hint}</small>}</span>
                    </button>
                ))}
                <button class="sheet-item sheet-cancel" onClick={onClose}>Cancel</button>
            </div>
        </div>
    );
}

export function IconPicker({ title, current, onPick, onClose }) {
    const [query, setQuery] = useState('');
    const [custom, setCustom] = useState('');
    const results = useMemo(() => {
        const q = query.trim().toLowerCase();
        if (!q) return EMOJI;
        return EMOJI.filter(([, words]) => words.includes(q));
    }, [query]);
    const pick = async (icon) => {
        await onPick(icon);
        onClose();
    };
    return (
        <Dialog title={title} onClose={onClose} wide
            footer={<><button onClick={() => pick('')} disabled={!current}>Remove Icon</button><button onClick={onClose}>Cancel</button></>}>
            <div class="picker-search">
                <Icon name="search" />
                <input placeholder="Search emoji (e.g. book, idea, heart)" value={query} autofocus onInput={(e) => setQuery(e.target.value)} />
            </div>
            <div class="emoji-grid" role="listbox">
                {results.map(([e, words]) => (
                    <button class={'emoji-cell' + (e === current ? ' selected' : '')} title={words.split(' ')[0]} aria-label={words.split(' ')[0]} onClick={() => pick(e)}>{e}</button>
                ))}
                {!results.length && <p class="hint">No match. Paste any emoji below.</p>}
            </div>
            <form class="row" onSubmit={(e) => {
                e.preventDefault();
                if (custom.trim()) pick(custom.trim());
            }}>
                <input placeholder="Or paste an emoji" value={custom} onInput={(e) => setCustom(e.target.value)} maxLength={16} />
                <button type="submit" disabled={!custom.trim()}>Use</button>
            </form>
        </Dialog>
    );
}

export function TagEditor({ noteTitle, tags, allTags, onChange, onClose }) {
    const [current, setCurrent] = useState(tags);
    const [input, setInput] = useState('');
    const [error, setError] = useState('');
    const q = normalizeTag(input).toLowerCase();
    const suggestions = allTags.filter((t) => !current.includes(t.name) && (!q || t.name.toLowerCase().includes(q))).slice(0, 8);
    const canCreate = q && !allTags.some((t) => t.name.toLowerCase() === q) && !current.includes(normalizeTag(input));
    const apply = async (next) => {
        setCurrent(next);
        try {
            await onChange(next);
            setError('');
        } catch (e) {
            setError(e.message);
        }
    };
    const add = (tag) => {
        const t = normalizeTag(tag);
        if (t && !current.includes(t)) apply([...current, t]);
        setInput('');
    };
    return (
        <Dialog title={noteTitle ? `Tags for “${noteTitle}”` : 'Tags'} onClose={onClose} footer={<button class="primary" onClick={onClose}>Done</button>}>
            <div class="chips">
                {current.length === 0 && <span class="hint">No tags yet.</span>}
                {current.map((t) => (
                    <span class="chip">
                        {t}
                        <button aria-label={`Remove ${t}`} onClick={() => apply(current.filter((x) => x !== t))}><Icon name="close" size={14} /></button>
                    </span>
                ))}
            </div>
            <form onSubmit={(e) => {
                e.preventDefault();
                if (suggestions.length && !canCreate) add(suggestions[0].name);
                else if (input.trim()) add(input);
            }}>
                <input placeholder="Add a tag" value={input} autofocus onInput={(e) => setInput(e.target.value)} />
            </form>
            <div class="suggestions">
                {canCreate && <button class="suggestion" onClick={() => add(input)}><Icon name="plus" size={16} /> Create “{normalizeTag(input)}”</button>}
                {suggestions.map((t) => <button class="suggestion" onClick={() => add(t.name)}><Icon name="tag" size={16} /> {t.name} <span class="count">{t.count}</span></button>)}
            </div>
            {error && <p class="error">{error}</p>}
        </Dialog>
    );
}

/** Pick a destination folder in the current notebook. */
export function MovePicker({ library, item, onClose, onMoved }) {
    const [error, setError] = useState('');
    const folders = [];
    const walk = (parentId, depth) => {
        for (const f of library.children(parentId).filter((c) => c.isFolder).sort((a, b) => a.title.localeCompare(b.title))) {
            if (item.isFolder && library.isInside(item.id, f.id)) continue;
            folders.push({ f, depth });
            walk(f.id, depth + 1);
        }
    };
    walk(null, 1);
    const move = async (to) => {
        try {
            await library.move(item.id, to);
            onMoved?.();
            onClose();
        } catch (e) {
            setError(e.message);
        }
    };
    return (
        <Dialog title={`Move “${item.title}”`} onClose={onClose} footer={<button onClick={onClose}>Cancel</button>}>
            <div class="folder-list">
                <button class="folder-choice" disabled={item.parentId === null} onClick={() => move(null)}>
                    <Icon name="notebook" /> {library.notebook.name} <span class="hint">(top level)</span>
                </button>
                {folders.map(({ f, depth }) => (
                    <button class="folder-choice" style={{ paddingLeft: `${depth * 1.1 + 0.6}rem` }} disabled={item.parentId === f.id} onClick={() => move(f.id)}>
                        <ItemIcon item={f} /> {f.title}
                    </button>
                ))}
            </div>
            {error && <p class="error">{error}</p>}
        </Dialog>
    );
}

/** Password (or recovery key) for an encrypted notebook. Used inline and in a dialog. */
export function UnlockForm({ library, onUnlocked, autoFocus }) {
    const [secret, setSecret] = useState('');
    const [recovery, setRecovery] = useState(false);
    const [error, setError] = useState('');
    const [busy, setBusy] = useState(false);
    const submit = async (e) => {
        e?.preventDefault();
        if (!secret || busy) return;
        setBusy(true);
        setError('');
        try {
            if (await library.unlock(secret, { recovery })) {
                setSecret('');
                onUnlocked?.();
                return;
            }
            setError(recovery ? 'That recovery key does not fit this notebook.' : 'Wrong password.');
        } catch (err) {
            setError(err.message);
        } finally {
            setBusy(false);
        }
    };
    return (
        <form class="unlock-form" onSubmit={submit}>
            <label class="field">
                <span>{recovery ? 'Recovery key' : 'Password'}</span>
                <input type={recovery ? 'text' : 'password'} value={secret} autofocus={autoFocus} autocomplete={recovery ? 'off' : 'current-password'}
                    spellcheck={false} placeholder={recovery ? 'ABCD-EFGH-…' : ''} class={recovery ? 'mono' : ''}
                    onInput={(e) => setSecret(e.target.value)} />
            </label>
            {error && <p class="error" role="alert">{error}</p>}
            <div class="unlock-actions">
                <button type="button" class="link-button" onClick={() => {
                    setRecovery(!recovery);
                    setSecret('');
                    setError('');
                }}>{recovery ? 'Use password instead' : 'Use recovery key…'}</button>
                <button type="submit" class="primary" disabled={!secret || busy}>{busy ? 'Unlocking…' : 'Unlock'}</button>
            </div>
        </form>
    );
}

export function UnlockDialog({ library, name, onClose }) {
    return (
        <Dialog title={`Unlock “${name}”`} onClose={onClose}>
            <p class="hint">This notebook is encrypted. Note titles and folders are visible; their contents need the password.</p>
            <UnlockForm library={library} onUnlocked={onClose} autoFocus />
        </Dialog>
    );
}

/** Insert › Note link: pick a note of this notebook; onPick gets the Markdown link. */
export function NoteLinkPicker({ library, from, onPick, onClose, onCreate = null }) {
    const [q, setQ] = useState('');
    const [busy, setBusy] = useState(false);
    const [error, setError] = useState('');
    const pathOf = (i) => library.pathOf?.(i.id) ?? i.path;
    const notes = [...library.items.values()]
        .filter((i) => !i.isFolder && i.id !== from.id && pathOf(i))
        .filter((i) => !q || i.title.toLowerCase().includes(q.toLowerCase()) || pathOf(i).toLowerCase().includes(q.toLowerCase()))
        .sort((a, b) => a.title.localeCompare(b.title));
    const link = (n) => `[${n.title.replace(/[[\]]/g, '')}](${noteLinkHref(pathOf(from) ?? '', pathOf(n))})`;
    const pick = (n) => onPick(link(n));
    const title = q.trim() || 'Untitled';
    // A new sub-page of this note (docs/pages.md), linked from here.
    const create = async () => {
        setBusy(true);
        try {
            pick(await onCreate(title));
        } catch (e) {
            setError(e.message);
            setBusy(false);
        }
    };
    return (
        <Dialog title="Link to a Page" onClose={onClose}>
            <input type="search" placeholder="Find a note, or name a new sub-page" aria-label="Find a note" value={q} autoFocus onInput={(e) => setQ(e.target.value)}
                onKeyDown={(e) => e.key === 'Enter' && (notes[0] ? pick(notes[0]) : onCreate && !busy && create())} />
            <div class="note-pick" role="listbox" aria-label="Notes">
                {notes.length ? notes.slice(0, 200).map((n) => (
                    <button role="option" class="sheet-item" onClick={() => pick(n)}>
                        <ItemIcon item={n} /> <span class="sheet-label">{n.title}<small class="sheet-hint">{pathOf(n).replace(/\.md$/, '')}</small></span>
                    </button>
                )) : <p class="hint">No notes match.</p>}
                {onCreate && (
                    <button role="option" class="sheet-item new-subpage" disabled={busy} onClick={create}>
                        <Icon name="plus" /> <span class="sheet-label">New sub-page “{title}”<small class="sheet-hint">Under “{from.title}”</small></span>
                    </button>
                )}
            </div>
            {error && <p class="error">{error}</p>}
        </Dialog>
    );
}

/** Quick open (Ctrl+P): some letters of a note's name, and Enter. Before that, the notes opened last. */
export function QuickOpen({ library, recent, onPick, onClose }) {
    const [q, setQ] = useState('');
    const [at, setAt] = useState(0);
    const list = useRef(null);
    const [elsewhere, setElsewhere] = useState(null); // the notes of other notebooks; null: not there yet
    const enter = useRef(false); // pressed before that
    useEffect(() => {
        library.notesElsewhere().then((all) => setElsewhere(all.map((n) => ({ ...n, key: n.id, elsewhere: true })))).catch(() => setElsewhere([]));
    }, []);
    const here = useMemo(() => {
        const hidden = library.hiddenInboxId();
        return [...library.items.values()].filter((i) => !i.isFolder && i.id !== hidden).map((item) => {
            const path = library.pathOf(item.id) ?? '';
            return { item, key: item.id, title: item.title, folder: path.split('/').slice(0, -1).join('/') };
        });
    }, []);
    const found = useMemo(() => (elsewhere ? find([...here, ...elsewhere], q, recent).slice(0, 50) : []), [q, elsewhere]);
    useEffect(() => list.current?.children[at]?.scrollIntoView({ block: 'nearest' }), [at, q]);
    const pick = (n) => {
        onClose();
        onPick(n);
    };
    useEffect(() => {
        if (enter.current && found[at]) pick(found[at]);
    }, [elsewhere]);
    const onKeyDown = (e) => {
        const step = { ArrowDown: 1, ArrowUp: -1, PageDown: 8, PageUp: -8 }[e.key];
        if (step) {
            e.preventDefault();
            setAt((i) => Math.max(0, Math.min((elsewhere ? found.length : 50) - 1, i + step)));
        } else if (e.key === 'Enter') {
            e.preventDefault();
            if (found[at]) pick(found[at]);
            else enter.current = !elsewhere;
        }
    };
    return (
        <Dialog title="Quick Open" className="quick-open" onClose={onClose}>
            <input type="search" placeholder="Part of a note’s name" aria-label="Open a note" role="combobox" aria-expanded="true" aria-controls="quick-open-notes"
                aria-activedescendant={found[at] ? `quick-open-${at}` : undefined} value={q} onKeyDown={onKeyDown} onInput={(e) => {
                    setQ(e.target.value);
                    setAt(0);
                }} />
            <div class="note-pick" role="listbox" id="quick-open-notes" aria-label="Notes" ref={list}>
                {found.map((n, i) => (
                    <button role="option" id={`quick-open-${i}`} tabIndex={-1} class={'sheet-item' + (i === at ? ' active' : '')} aria-selected={i === at} onMouseMove={() => at !== i && setAt(i)} onClick={() => pick(n)}>
                        <ItemIcon item={n.item ?? { icon: '' }} /> <span class="sheet-label">{n.title}{n.folder && <small class="sheet-hint">{n.folder}</small>}</span>
                    </button>
                ))}
                {elsewhere && !found.length && <p class="hint">No notes match.</p>}
            </div>
        </Dialog>
    );
}

/**
 * New action (docs/todo.md, "Actions"): text, an optional due date and the
 * list it goes to (Inbox by default). OK adds the row to that list and gives
 * the card's line to onCard, which puts it in the note.
 */
export function ActionDialog({ library, ctx, onCard, onClose }) {
    const [text, setText] = useState('');
    const [due, setDue] = useState(null);
    // Built now, when the dialog opens (not while typing in a note).
    const dests = useMemo(() => destinationsOf(library, ctx), []);
    const [dest, setDest] = useState(dests.entries[0]);
    const [busy, setBusy] = useState(false);
    const [error, setError] = useState('');
    useEffect(() => () => {
        closeDuePicker();
        closeDestinationPicker();
    }, []);
    // Escape closes a picker first, the dialog next.
    const close = () => {
        if (!destinationPickerOpen() && !document.querySelector('.due-picker')) onClose();
    };
    const submit = async (e) => {
        e?.preventDefault();
        if (!text.trim() || busy) return;
        setBusy(true);
        try {
            const card = await capture(library, ctx, { text, due, dest });
            onCard(cardLine(card));
            onClose();
        } catch (err) {
            setError(err.message);
            setBusy(false);
        }
    };
    const dueInfo = due ? Todo.dueInfo(due) : null;
    return (
        <Dialog title="New Action" onClose={close}
            footer={<><button onClick={onClose}>Cancel</button><button class="primary" disabled={!text.trim() || busy} onClick={submit}>OK</button></>}>
            <form onSubmit={submit}>
                <label class="field">
                    <span>Text</span>
                    <input value={text} autofocus aria-label="Text" placeholder="What needs doing?" onInput={(e) => setText(e.target.value)} />
                </label>
                <div class="field">
                    <span>Due date</span>
                    <span class="action-fields">
                        <button type="button" class={'due-chip' + (dueInfo?.state ? ' ' + dueInfo.state : '')} aria-label="Due date"
                            onClick={(e) => openDuePicker(e.currentTarget, due, setDue)}>{due ? `📅 ${dueInfo.label}` : '📅 Add due date'}</button>
                        {due && <button type="button" class="text-button" onClick={() => setDue(null)}>Clear</button>}
                    </span>
                </div>
                <div class="field">
                    <span>Destination</span>
                    <button type="button" class="action-dest dest-button" aria-label="Destination" aria-haspopup="listbox"
                        onClick={(e) => openDestinationPicker(e.currentTarget, { load: () => dests, isCurrent: (x) => x.key === dest.key, onPick: setDest })}>
                        <span>{dest.label.replace(/ \(\d+ open\)$/, '')}</span> ▾
                    </button>
                </div>
                {error && <p class="error">{error}</p>}
                <button type="submit" hidden />
            </form>
        </Dialog>
    );
}
