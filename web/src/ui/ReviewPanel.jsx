// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The review panel beside a note: comment threads and suggested edits
// (docs/review.md), in the note's order, plus the composer for a new comment
// or suggestion on the selected text.

import { useEffect, useRef, useState } from 'preact/hooks';
import * as Review from '../review.js';
import { Icon } from './icons.jsx';

export function relativeTime(iso, now = new Date()) {
    const d = new Date(iso);
    if (Number.isNaN(d.getTime())) return '';
    const minutes = (now - d) / 60000;
    if (minutes < 1) return 'just now';
    if (minutes < 60) return `${Math.round(minutes)} min ago`;
    if (minutes < 60 * 24 && d.toDateString() === now.toDateString()) return d.toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' });
    return d.toLocaleDateString([], { month: 'short', day: 'numeric', ...(d.getFullYear() !== now.getFullYear() ? { year: 'numeric' } : {}) });
}

/** Short quoted text for a list. */
const clip = (s, n = 80) => (s.length > n ? s.slice(0, n - 1) + '…' : s);

function Composer({ composer, name, setName, onSubmit, onCancel }) {
    const [text, setText] = useState(composer.kind === 'suggest' ? composer.quote : '');
    const [who, setWho] = useState(name);
    const field = useRef(null);
    const nameField = useRef(null);
    useEffect(() => {
        // Without a name yet, that comes first.
        if (!name && nameField.current) return nameField.current.focus();
        field.current?.focus();
        if (composer.kind === 'suggest') field.current?.select();
    }, [composer]);
    const ok = composer.kind === 'suggest' ? text !== composer.quote : text.trim() !== '';
    const submit = (e) => {
        e.preventDefault();
        if (!ok) return;
        if (who.trim() !== name) setName(who.trim());
        onSubmit(composer.kind === 'suggest' ? text.replace(/[\r\n]+/g, ' ') : text.trim(), who.trim());
    };
    return (
        <form class="rv-composer" onSubmit={submit} onKeyDown={(e) => e.key === 'Escape' && onCancel()}>
            <div class="rv-quote">{composer.quote ? `“${clip(composer.quote)}”` : 'Insert at the cursor'}</div>
            {!name && (
                <input ref={nameField} class="rv-name" type="text" placeholder="Your name" aria-label="Your name" value={who} onInput={(e) => setWho(e.target.value)} />
            )}
            {composer.kind === 'suggest' ? (
                <input ref={field} type="text" aria-label="Replace with" placeholder="Replace with (empty: delete)" value={text} onInput={(e) => setText(e.target.value)} />
            ) : (
                <textarea ref={field} rows={3} aria-label="Comment" placeholder="Add a comment" value={text} onInput={(e) => setText(e.target.value)}
                    onKeyDown={(e) => e.key === 'Enter' && (e.ctrlKey || e.metaKey) && submit(e)} />
            )}
            <div class="rv-actions">
                <button type="button" class="text-button" onClick={onCancel}>Cancel</button>
                <button type="submit" class="primary small" disabled={!ok}>{composer.kind === 'suggest' ? 'Suggest' : 'Comment'}</button>
            </div>
        </form>
    );
}

function Post({ p }) {
    return (
        <div class="rv-post">
            <div class="rv-post-head"><span class="rv-author">{p.author || 'Someone'}</span><span class="rv-time" title={p.time}>{relativeTime(p.time)}</span></div>
            <div class="rv-text">{p.text}</div>
        </div>
    );
}

function Thread({ c, active, onOp, onShow, name, author }) {
    const [reply, setReply] = useState('');
    const send = (e) => {
        e.preventDefault();
        if (!reply.trim() || !c.id) return;
        onOp({ type: 'reply', id: c.id, author: author(), time: Review.now(), text: reply.trim() });
        setReply('');
    };
    const resolved = c.status === 'resolved';
    return (
        <div class={'rv-item rv-thread' + (active ? ' active' : '') + (resolved ? ' resolved' : '')} data-ref={c.ref} onClick={() => c.anchored && onShow(c.ref)}>
            <div class="rv-quote">{c.anchored ? `“${clip(c.quote)}”` : <><em>Text removed</em>{c.quote ? ` · “${clip(c.quote, 40)}”` : ''}</>}</div>
            {c.posts.length ? c.posts.map((p) => <Post p={p} />) : <div class="rv-text hint">Highlight without a comment</div>}
            {c.id && !resolved && (
                <form class="rv-reply" onSubmit={send} onClick={(e) => e.stopPropagation()}>
                    <input type="text" placeholder={name ? 'Reply' : 'Reply (set your name in Settings)'} aria-label="Reply" value={reply} onInput={(e) => setReply(e.target.value)} />
                </form>
            )}
            <div class="rv-actions" onClick={(e) => e.stopPropagation()}>
                {c.id && (resolved
                    ? <button class="text-button" onClick={() => onOp({ type: 'reopen', id: c.id })}>Reopen</button>
                    : <button class="text-button" onClick={() => onOp({ type: 'resolve', id: c.id })}><Icon name="check" size={14} /> Resolve</button>)}
                <button class="text-button danger" aria-label="Delete comment" title="Delete the comment (the text stays)" onClick={() => onOp({ type: 'deleteComment', id: c.ref })}>Delete</button>
            </div>
        </div>
    );
}

function Suggestion({ s, active, onOp, onShow }) {
    const what = s.deleted && s.inserted ? <>Replace <del>{clip(s.deleted, 50)}</del> with <ins>{clip(s.inserted, 50)}</ins></>
        : s.inserted ? <>Insert <ins>{clip(s.inserted, 60)}</ins></> : <>Delete <del>{clip(s.deleted, 60)}</del></>;
    return (
        <div class={'rv-item rv-suggestion' + (active ? ' active' : '')} data-ref={s.ref} onClick={() => onShow(s.ref)}>
            <div class="rv-post-head"><span class="rv-author">{s.author || 'Suggested edit'}</span>{s.time && <span class="rv-time" title={s.time}>{relativeTime(s.time)}</span>}</div>
            <div class="rv-text">{what}</div>
            <div class="rv-actions" onClick={(e) => e.stopPropagation()}>
                <button class="text-button accept" onClick={() => onOp({ type: 'accept', id: s.ref })}><Icon name="check" size={14} /> Accept</button>
                <button class="text-button danger" onClick={() => onOp({ type: 'reject', id: s.ref })}><Icon name="close" size={14} /> Reject</button>
            </div>
        </div>
    );
}

/**
 * text: the note body (with its review data line); onOp(op) applies an
 * operation; onShow(ref) scrolls the note to a thread; composer: {kind,
 * from, to, quote} while writing a new comment/suggestion.
 */
export function ReviewPanel({ text, onOp, onShow, onClose, composer, onCompose, onCancelCompose, name, setName, active, gdocs = null, onStart = null }) {
    const [showResolved, setShowResolved] = useState(false);
    const o = Review.overview(text);
    const author = () => name || 'Anonymous';
    const comments = o.comments.filter((c) => showResolved || c.status !== 'resolved');
    const resolvedCount = o.comments.length - o.comments.filter((c) => c.status !== 'resolved').length;
    // Comments and suggestions together, in the note's order.
    const items = [...comments.map((c) => ({ c, at: c.start })), ...o.suggestions.map((s) => ({ s, at: s.start }))].sort((a, b) => a.at - b.at);
    const listRef = useRef(null);
    useEffect(() => {
        if (active) listRef.current?.querySelector(`[data-ref="${CSS.escape(active)}"]`)?.scrollIntoView({ block: 'nearest' });
    }, [active]);
    return (
        <aside class="review-panel" aria-label="Comments and suggestions">
            <div class="rv-head">
                <strong>Comments</strong>
                {o.suggestions.length > 1 && (
                    <>
                        <button class="text-button accept" title="Accept every suggested edit" onClick={() => onOp({ type: 'acceptAll' })}>Accept all</button>
                        <button class="text-button danger" title="Reject every suggested edit" onClick={() => onOp({ type: 'rejectAll' })}>Reject all</button>
                    </>
                )}
                <span class="spacer" />
                {onStart && <button class="icon-button" aria-label="Comment" title="Comment on the selected text (Ctrl+Alt+M)" onMouseDown={(e) => e.preventDefault()} onClick={() => onStart('comment')}><Icon name="comment" /></button>}
                {onStart && <button class="icon-button" aria-label="Suggest Edit" title="Suggest a change to the selected text" onMouseDown={(e) => e.preventDefault()} onClick={() => onStart('suggest')}><Icon name="suggest" /></button>}
                <button class="icon-button" aria-label="Close the comments" title="Close" onClick={onClose}><Icon name="close" /></button>
            </div>
            {gdocs && <GoogleDocRow g={gdocs} />}
            <div class="rv-list" ref={listRef}>
                {composer && (
                    <Composer composer={composer} name={name} setName={setName} onCancel={onCancelCompose}
                        onSubmit={(value, who) => onCompose(value, who || 'Anonymous')} />
                )}
                {!composer && !items.length && (
                    <div class="rv-empty">
                        <Icon name="comment" size={56} />
                        <strong>No comments</strong>
                        <p>To comment, select text and choose Comment (Ctrl+Alt+M).</p>
                        <p>To suggest a change, select the text and choose Suggest Edit, or switch the mode at the top right to Suggesting: the change shows for others to accept or reject.</p>
                    </div>
                )}
                {items.map((it) => (it.c
                    ? <Thread c={it.c} active={active === it.c.ref} onOp={onOp} onShow={onShow} name={name} author={author} />
                    : <Suggestion s={it.s} active={active === it.s.ref} onOp={onOp} onShow={onShow} />))}
            </div>
            {resolvedCount > 0 && (
                <label class="rv-foot"><input type="checkbox" checked={showResolved} onChange={(e) => setShowResolved(e.target.checked)} /> Show resolved ({resolvedCount})</label>
            )}
        </aside>
    );
}

const STATUS = { syncing: 'Syncing…', synced: 'Synced', pending: 'Waiting for the Doc', error: 'Not synced', offline: 'Offline' };

/** The Google Docs link (docs/gdocs.md): publish, or its sync state and actions. */
function GoogleDocRow({ g }) {
    const [menu, setMenu] = useState(false);
    if (!g.linked) {
        return (
            <div class="rv-gdoc">
                <button class="text-button" disabled={g.busy || g.disabled} title={g.disabled || 'Publish this note as a Google Doc; comments and suggested edits sync both ways'} onClick={g.onPublish}>
                    <Icon name="gdoc" size={16} /> {g.busy ? 'Publishing…' : 'Share as Google Doc'}
                </button>
                {g.error && <div class="rv-gdoc-error">{g.error}</div>}
            </div>
        );
    }
    const when = g.at ? relativeTime(g.at.toISOString()) : '';
    return (
        <div class="rv-gdoc-box">
        <div class="rv-gdoc linked">
            <a class="rv-gdoc-link" href={g.url} target="_blank" rel="noopener noreferrer" title="Open the linked Google Doc (a formatted copy of this note, kept in sync)"><Icon name="gdoc" size={16} /> Google Doc</a>
            <span class={'rv-gdoc-state ' + g.status} title={g.error || ''}>{STATUS[g.status] ?? ''}{g.status === 'synced' && when ? ` ${when}` : ''}</span>
            <span class="spacer" />
            <button class="icon-button" aria-label="Sync now" title="Sync now" disabled={g.status === 'syncing'} onClick={g.onSync}><Icon name="refresh" size={16} /></button>
            <span class="menu-anchor">
                <button class="icon-button" aria-label="Google Doc actions" aria-expanded={menu} onClick={() => setMenu(!menu)}><Icon name="menu" size={16} /></button>
                {menu && (
                    <div class="mini-popover rv-gdoc-menu" role="menu" onClick={() => setMenu(false)}>
                        <button class="text-button" role="menuitem" onClick={g.onShare}>Link and Sharing…</button>
                        <button class="text-button" role="menuitem" onClick={g.onCopy}>Copy Google Doc Link</button>
                        <a class="text-button" role="menuitem" href={g.url} target="_blank" rel="noopener noreferrer">Open Linked Google Doc</a>
                        <button class="text-button" role="menuitem" onClick={g.onUnlink}>Stop syncing</button>
                    </div>
                )}
            </span>
        </div>
        {g.error && <div class="rv-gdoc-error">{g.error}</div>}
        </div>
    );
}

/** How many open threads and suggestions a note has (for the toolbar badge). */
export function openCount(text) {
    if (!text || !text.includes('{')) return 0;
    const o = Review.overview(text);
    return o.comments.filter((c) => c.status !== 'resolved').length + o.suggestions.length;
}
