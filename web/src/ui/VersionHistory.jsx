// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// Version History (docs/sync.md): a note's earlier texts, from this device's
// snapshots and from Google Drive's revisions, with what each would change.

import { useEffect, useMemo, useState } from 'preact/hooks';
import { Dialog } from './dialogs.jsx';
import { Icon } from './icons.jsx';
import { LockedError } from '../library.js';
import { lineDiff } from '../merge.js';

const REASONS = {
    edit: 'Before later edits',
    replaced: 'Before a newer version from Google Drive',
    'other-device': 'Another device’s version',
    'before-merge': 'Your text before merging',
    'before-restore': 'Before restoring a version',
};

export function formatWhen(date) {
    const now = new Date();
    const time = date.toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' });
    if (date.toDateString() === now.toDateString()) return `Today at ${time}`;
    const yesterday = new Date(now);
    yesterday.setDate(now.getDate() - 1);
    if (date.toDateString() === yesterday.toDateString()) return `Yesterday at ${time}`;
    return `${date.toLocaleDateString([], { year: 'numeric', month: 'short', day: 'numeric' })} at ${time}`;
}

const sourceOf = (v) => (v.source === 'drive' ? `Google Drive${v.user ? ` · ${v.user}` : ''}` : `This device · ${REASONS[v.reason] ?? 'Earlier text'}`);

export function VersionHistory({ library, item, onClose, toast }) {
    const [list, setList] = useState(null); // {versions, driveError}
    const [selected, setSelected] = useState(0);
    const [texts, setTexts] = useState(() => new Map()); // key -> {text} | {error}
    const [showText, setShowText] = useState(false);
    const [busy, setBusy] = useState(false);
    const current = library.text(item.id) ?? '';

    useEffect(() => {
        library.emit('flush'); // what is typed counts as the current text
        library.versions(item.id).then(setList, (e) => setList({ versions: [], driveError: e.message }));
    }, [item.id]);

    const version = list?.versions[selected] ?? null;
    const loaded = version ? texts.get(version.key) : null;
    useEffect(() => {
        if (!version || texts.has(version.key)) return;
        let alive = true;
        library.versionText(item.id, version).then(
            (text) => alive && setTexts((m) => new Map(m).set(version.key, { text })),
            (e) => alive && setTexts((m) => new Map(m).set(version.key, { error: e instanceof LockedError ? 'Unlock the notebook to see this version.' : e.message })),
        );
        return () => {
            alive = false;
        };
    }, [version?.key]);

    const rows = useMemo(() => (loaded?.text !== undefined ? lineDiff(current, loaded.text) : []), [loaded, current]);
    const same = loaded?.text === current;

    const restore = async () => {
        setBusy(true);
        try {
            await library.restoreVersion(item.id, loaded.text);
            toast(`Restored the version from ${formatWhen(version.at)}. The text before it is kept in Version History.`);
            onClose();
        } catch (e) {
            toast(`Could not restore: ${e.message}`, 'error');
            setBusy(false);
        }
    };
    const saveCopy = async () => {
        setBusy(true);
        try {
            const copy = await library.saveVersionAsCopy(item.id, loaded.text, version.at);
            toast(`Saved as “${copy.title}”.`);
            onClose();
        } catch (e) {
            toast(`Could not save a copy: ${e.message}`, 'error');
            setBusy(false);
        }
    };

    return (
        <Dialog title="Version History" onClose={onClose} className="history-dialog"
            footer={<>
                <button onClick={onClose}>Close</button>
                <button onClick={saveCopy} disabled={busy || loaded?.text === undefined || !library.online}
                    title={library.online ? 'A new note next to this one with this version’s text' : 'Needs a connection'}>Save as Copy</button>
                <button class="primary" onClick={restore} disabled={busy || loaded?.text === undefined || same}
                    title="Make this the note’s text (the current text is kept here)">Restore</button>
            </>}>
            <p class="hint history-intro">Earlier versions of “{item.title}”: kept on this device, and by Google Drive (about 30 days).</p>
            {!list && <p class="hint">Loading versions…</p>}
            {list && !list.versions.length && <p class="hint">No earlier versions yet.{list.driveError ? ` ${list.driveError}` : ''}</p>}
            {list && list.versions.length > 0 && (
                <div class="history">
                    <div class="history-list" role="listbox" aria-label="Versions">
                        {list.versions.map((v, i) => (
                            <button key={v.key} role="option" aria-selected={i === selected} class={'history-item' + (i === selected ? ' selected' : '')} onClick={() => setSelected(i)}>
                                <Icon name={v.source === 'drive' ? 'drive' : 'history'} size={18} />
                                <span class="history-label">
                                    <span class="history-time">{formatWhen(v.at)}</span>
                                    <small class="history-source">{sourceOf(v)}</small>
                                </span>
                            </button>
                        ))}
                        {list.driveError && <p class="hint history-note">{list.driveError}</p>}
                    </div>
                    <div class="history-preview" aria-live="polite">
                        <div class="history-preview-head">
                            <span>{version ? sourceOf(version) : ''}</span>
                            <span class="segmented" role="group" aria-label="Preview">
                                <button class={showText ? '' : 'on'} aria-pressed={!showText} onClick={() => setShowText(false)}>Changes</button>
                                <button class={showText ? 'on' : ''} aria-pressed={showText} onClick={() => setShowText(true)}>Text</button>
                            </span>
                        </div>
                        {!loaded && <p class="hint">Loading…</p>}
                        {loaded?.error && <p class="hint">{loaded.error}</p>}
                        {loaded?.text !== undefined && (showText
                            ? <pre class="history-text">{loaded.text}</pre>
                            : same
                                ? <p class="hint">Same as the current text.</p>
                                : (
                                    <>
                                        <p class="hint history-legend"><span class="diff-add">Green</span>: only in this version. <span class="diff-del">Red</span>: only in the current text.</p>
                                        <pre class="history-diff">{rows.map((r) => (r.type === 'skip'
                                            ? <div class="diff-skip">⋯ {r.count} unchanged line{r.count === 1 ? '' : 's'}</div>
                                            : <div class={'diff-' + r.type}>{r.type === 'add' ? '+ ' : r.type === 'del' ? '− ' : '  '}{r.text.replace(/\n$/, '') || ' '}</div>))}</pre>
                                    </>
                                ))}
                    </div>
                </div>
            )}
        </Dialog>
    );
}
