// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import { useEffect, useLayoutEffect, useMemo, useRef, useState } from 'preact/hooks';
import { Transaction } from '@codemirror/state';
import * as FM from '../frontmatter.js';
import { renderMarkdown } from '../markdown.js';
import { findCallouts, foldKeys, foldsOf, foldsToRemember, rememberFolds } from '../callouts.js';
import * as Todo from '../todo.js';
import { openDuePicker, closeDuePicker } from './duepicker.js';
import { startTodoDrag } from './tododrag.js';
import { mountDatabases, resetDatabaseState } from './DatabaseView.jsx';
import { CASES } from './blockhandles.js';
import { COLORS, colorsOf } from '../colors.js';
import { doneWith, fillSpot } from './filedrop.js';
import { blockTypes, currentBlockType, applyBlockType, insertBlockBelow, fillOrInsert } from './slash.js';
import { attachmentMarkdown, isEmptyAttachment, parseAttachment } from '../attachments.js';
import { isCsvName } from '../csv.js';
import { popupMenu } from './popup.js';
import { isolateHistory } from '@codemirror/commands';
import { enhance } from '../extras.js';
import { Editor, actions, headingLevel, leaveImage } from './Editor.jsx';
import { Icon, ItemIcon } from './icons.jsx';
import { PromptDialog, UnlockForm, NoteLinkPicker, ShareDocDialog, Menu, ActionDialog } from './dialogs.jsx';
import { mountActionCards } from './actioncards.js';
import { findCards } from '../actions.js';
import { setPageContext, decorateChips } from './pagechips.js';
import { imageAt } from './livepreview.js';
import { imageMarkdown } from '../images.js';
import { WordCount } from './WordCount.jsx';
import { findSlug } from '../turninto.js';
import { goToPlaceInArticle, goToPlaceInEditor, placeInArticle, placeInEditor } from './place.js';
import { colorCode } from './codecolors.js';
import { LockedError, isImageName } from '../library.js';
import * as Review from '../review.js';
import { ReviewPanel, openCount } from './ReviewPanel.jsx';
import { findRef } from './reviewedit.js';
import { adoptBody, dispatchBody } from './todoedit.js';
import { publish, syncNote, unlink, linkOf, docUrl, rebaseResult } from '../gdocs/sync.js';
import { theirsOnto } from '../gdocs/diff.js';

const SAVE_DELAY = 1200;
const DRAFT_DELAY = 400;

const TABS = { format: 'Format', lists: 'Lists', insert: 'Insert', review: 'Review' };

const countOf = (hay, needle) => {
    let n = 0;
    for (let i = hay.indexOf(needle); i >= 0; i = hay.indexOf(needle, i + 1)) ++n;
    return n;
};

/** The toast after a save whose edit overlapped another device's. */
export const conflictMessage = (copy) => `This note was also changed on another device. Your version stays here; the other device’s version was saved as “${copy.title}”.`;

export function formatCreated(date) {
    if (!date) return '';
    const now = new Date();
    const sameDay = date.toDateString() === now.toDateString();
    const minutes = (now - date) / 60000;
    if (minutes >= 0 && minutes < 1) return 'Just now';
    if (minutes >= 0 && minutes < 60) return `${Math.round(minutes)} minutes ago`;
    if (sameDay) return `Today at ${date.toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' })}`;
    const yesterday = new Date(now);
    yesterday.setDate(now.getDate() - 1);
    if (date.toDateString() === yesterday.toDateString()) return 'Yesterday';
    return date.toLocaleDateString([], { year: '2-digit', month: 'numeric', day: 'numeric' });
}

/**
 * One note: metadata strip, rendered Markdown, or the source editor.
 * Edits autosave; "status" reports Saving…/Saved/Waiting to upload/conflict.
 */
export function NoteView({ library, item, editing, setEditing, focusOnOpen = false, onBack, onMenu, onIcon, onTags, onOpenPath, showBack, toast, onOpenItem, revision, live = true, setLive, panels = null, fontScale = 100, setFontScale,
    reviewName = '', setReviewName = () => {}, showReview = true, setShowReview = () => {}, gdocRequest = null, onGdocRequestDone = () => {}, goTo = null, onWentTo = () => {}, onCopyLink = null, pageLink = null }) {
    const [text, setText] = useState(() => library.text(item.id));
    const [error, setError] = useState('');
    const [status, setStatus] = useState('');
    const pending = useRef(null); // body waiting to be saved
    const base = useRef(null); // the library's text that the text on screen was made from (its body)
    const timer = useRef(null);
    const draftTimer = useRef(null);
    const mergeSaid = useRef(0);
    const viewRef = useRef(null);
    const pendingFind = useRef(false); // Search pressed while reading: open it once the editor is there
    const [styleOpen, setStyleOpen] = useState(false);
    useEffect(() => {
        if (!editing || !pendingFind.current) return;
        const t = setTimeout(() => {
            if (viewRef.current) actions.find(viewRef.current);
            pendingFind.current = false;
        }, 50);
        return () => clearTimeout(t);
    }, [editing]);
    // Ctrl+F while editing opens the note's search, wherever the focus is (the
    // editor handles it itself; reading, the browser's own find works on the page).
    useEffect(() => {
        if (!editing) return undefined;
        const key = (e) => {
            if (!(e.ctrlKey || e.metaKey) || e.altKey || e.shiftKey || e.key.toLowerCase() !== 'f') return;
            if (!viewRef.current || e.target.closest?.('.cm-editor, input, textarea, select, [role="dialog"]')) return;
            e.preventDefault();
            actions.find(viewRef.current);
        };
        document.addEventListener('keydown', key);
        return () => document.removeEventListener('keydown', key);
    }, [editing]);
    const articleRef = useRef(null);
    const fileInput = useRef(null);
    const attachInput = useRef(null);
    const [uploading, setUploading] = useState(0);
    const [blockMenu, setBlockMenu] = useState(null); // {current} while the toolbar's block menu is open

    const resolveImage = async (src) => {
        const r = library.resolveImage(item.id, src);
        if (r.external) return { url: r.external };
        if (r.path) return { url: await library.imageUrl(library.files.get(r.path)) };
        return r;
    };

    const resolveAttachment = (src) => library.resolveAttachment(item.id, src);

    // Where chosen files go: {pos} in the editor (an empty attachment block
    // there is filled), {line} in the rendered view, or null (below the cursor).
    const attachTarget = useRef(null);
    const chooseFile = (target = null) => {
        attachTarget.current = target;
        attachInput.current?.click();
    };

    const imageLink = async (file) => {
        const link = await library.addImage(item.id, file, file.name);
        return `![${(file.name || 'Image').replace(/\.[^.]+$/, '').replace(/[[\]]/g, '')}](${link})`;
    };

    // Files attached (docs/attachments.md), in the order picked or dropped; dropped images go in as images.
    const addFiles = async (files, target = attachTarget.current) => {
        attachTarget.current = null;
        if (!files.length) return;
        const view = viewRef.current;
        const { spot } = target ?? {}; // where they were dropped in the editor
        let line = target?.line ?? (spot ? view.state.doc.lineAt(spot.pos).number - 1 : null);
        if (library.vault && !confirm('Attachments are not encrypted: the file is stored on Google Drive as it is. Attach anyway?')) return doneWith(view, spot);
        let after = null; // each one goes after the previous one
        for (const file of files) {
            setUploading((n) => n + 1);
            try {
                let md;
                if (file.type.startsWith('image/') && isImageName(file.name) && (spot || target?.dropped)) md = await imageLink(file);
                else {
                    const { name, link } = await library.addAttachment(item.id, file);
                    md = attachmentMarkdown(name, link);
                }
                if (viewRef.current && (!spot || viewRef.current === view)) {
                    if (spot) fillSpot(view, spot, md);
                    else {
                        after = after === null && target?.pos !== undefined && target?.pos !== null
                            ? fillOrInsert(viewRef.current, md, target.pos)
                            : insertBlockBelow(viewRef.current, md, after);
                    }
                } else {
                    // The rendered view (or the editor closed during the upload):
                    // into the empty block it was dropped on, else at the end.
                    const latest = FM.split(library.text(item.id) ?? '');
                    const lines = latest.body.split('\n');
                    if (line !== null && isEmptyAttachment(lines[line] ?? '')) {
                        lines[line] = md;
                    } else if (line !== null && line < lines.length) {
                        lines.splice(line + 1, 0, '', md, ...(lines[line + 1]?.trim() ? [''] : []));
                        line += 2;
                    } else {
                        while (lines.length && !lines[lines.length - 1].trim()) lines.pop();
                        lines.push(...(lines.length ? ['', md] : [md]), '');
                        line = null;
                    }
                    await library.saveNote(item.id, FM.join(latest.raw, lines.join('\n')));
                    setText(library.text(item.id));
                }
            } catch (e) {
                toast(`Could not attach “${file.name}”: ${e.message}`, 'error');
            } finally {
                setUploading((n) => n - 1);
            }
        }
        doneWith(view, spot);
        return undefined;
    };

    /** Makes a table or a database block of a CSV attachment, in its place: at {pos} in the editor, or {line} of the note as shown. */
    const convertCsv = async (kind, at) => {
        const view = viewRef.current;
        const lineAt = () => (view ? view.state.doc.lineAt(Math.min(at.pos, view.state.doc.length)).text : (bodyRef.current ?? '').split('\n')[at.line]);
        const was = lineAt();
        const att = parseAttachment(was ?? '');
        if (!att || blocked()) return;
        setUploading((n) => n + 1);
        try {
            const { name, bytes } = await library.readAttachment(item.id, att.href);
            const { convert } = await import('../csv.js');
            const made = convert(bytes, name, kind);
            if ((view && viewRef.current !== view) || lineAt() !== was) throw new Error('the note was changed meanwhile. Try again.');
            if (view) {
                const line = view.state.doc.lineAt(at.pos);
                view.dispatch({ changes: { from: line.from, to: line.to, insert: made.markdown }, selection: { anchor: line.from ? line.from - 1 : 0 }, annotations: isolateHistory.of('full') });
            } else {
                const lines = bodyRef.current.split('\n');
                lines[at.line] = made.markdown;
                await saveBody(lines.join('\n'));
            }
            toast(`${made.rows === 1 ? '1 row' : `${made.rows} rows`} of “${name}” ${made.rows === 1 ? 'is' : 'are'} in the note now. The file stays in the notebook’s folder.`);
        } catch (e) {
            toast(`Could not convert the file: ${e.message}`, 'error');
        } finally {
            setUploading((n) => n - 1);
        }
    };
    const convertMenu = (button, at) => popupMenu(button, [
        ['Convert to table', 'table', () => convertCsv('table', at)],
        ['Convert to database', 'list', () => convertCsv('database', at)],
    ]);

    const addImages = async (files) => {
        // The line it was pasted on, in case the editor is closed before the upload ends.
        const v = viewRef.current;
        let line = v ? v.state.doc.lineAt(v.state.selection.main.head).number - 1 : null;
        for (const file of files) {
            setUploading((n) => n + 1);
            try {
                const md = await imageLink(file);
                if (viewRef.current) {
                    leaveImage(viewRef.current);
                    actions.insert(viewRef.current, md);
                } else {
                    // The editor was left meanwhile: into the saved note, after that line (else at the end).
                    const latest = FM.split(library.text(item.id) ?? '');
                    const lines = latest.body.split('\n');
                    if (line !== null && line < lines.length) {
                        lines.splice(line + 1, 0, '', md);
                        line += 2;
                    } else {
                        while (lines.length && !lines[lines.length - 1].trim()) lines.pop();
                        lines.push(...(lines.length ? ['', md] : [md]), '');
                    }
                    await library.saveNote(item.id, FM.join(latest.raw, lines.join('\n')));
                    setText(library.text(item.id));
                }
            } catch (e) {
                toast(library.online ? `Could not add the image: ${e.message}` : 'Adding images needs a connection.', 'error');
            } finally {
                setUploading((n) => n - 1);
            }
        }
    };

    const show = (full) => {
        setText(full);
        base.current = FM.split(full).body;
    };

    // Load (or reload when the note changes underneath, e.g. after a refresh).
    // Not while there is typing not saved yet. (A refresh never changes the
    // text of a note with a save on its way: library.applyListing.)
    useEffect(() => {
        let alive = true;
        const current = library.text(item.id);
        setError('');
        if (current !== undefined) {
            if (!pending.current) show(current);
        } else if (library.isLockedNote(item.id)) {
            setText(undefined);
            setEditing(false);
        } else {
            library.readNote(item.id).then((t) => alive && !pending.current && show(t))
                .catch((e) => alive && (e instanceof LockedError ? (setText(undefined), setEditing(false)) : setError(e.message)));
        }
        return () => {
            alive = false;
        };
    }, [item.id, revision, library.online]);

    const split = useMemo(() => FM.split(text ?? ''), [text]);

    const flush = async () => {
        clearTimeout(timer.current);
        const body = pending.current;
        if (body === null || body === undefined) return;
        pending.current = null;
        const release = () => pending.current === null && library.typing.delete(item.id);
        const edit = asEdit(body);
        const was = base.current;
        base.current = body;
        setStatus('Saving…');
        try {
            const saving = library.saveNote(item.id, edit.full, edit);
            release(); // (from here on the save itself keeps a refresh away)
            const r = await saving;
            if (r.superseded) return; // a later one says how it went
            if (r.merged) takeMerge();
            report(r);
            setStatus(r.queued ? `Saved on this device; will upload ${r.error ? 'later' : 'when online'}` : 'Saved');
        } catch (e) {
            // (Not even on this device: it stays here, to be saved with the next change.)
            if (library.text(item.id) !== edit.full) base.current = was;
            pending.current ??= body;
            library.typing.add(item.id);
            setStatus('');
            toast(`Could not save: ${e.message}`, 'error');
        }
    };

    /**
     * A body as {full, from} for the library: its front matter may have changed
     * meanwhile (tags, icon), so that is the latest; and so may the text (a
     * merge), so `from` says what this one was made from.
     */
    const asEdit = (body) => {
        const latest = FM.split(library.text(item.id) ?? '');
        return { full: FM.join(latest.raw, body), from: base.current === null || base.current === latest.body ? undefined : FM.join(latest.raw, base.current) };
    };

    /** What the user should know about a save. */
    const report = (r) => {
        if (r.merged && Date.now() - mergeSaid.current > 5000) toast('This note was also changed on another device: both changes are in it now.');
        if (r.merged) mergeSaid.current = Date.now(); // (once, also when the next save is merged with it too)
        if (r.conflictCopy) toast(conflictMessage(r.conflictCopy), 'warning');
        if (r.recreated) toast('This note was deleted on another device. What you wrote is kept: the note is back on Google Drive.', 'warning');
        if (r.error) toast(`Not on Google Drive yet: ${r.error} The change is kept on this device.`, 'error');
    };

    /**
     * A save came back merged with another device's edit: their changes go
     * into the editor as edits (the caret and anything typed since stay).
     */
    const takeMerge = () => {
        const merged = library.text(item.id);
        if (merged === undefined) return;
        const { body } = FM.split(merged);
        const view = viewRef.current;
        let whole = true; // everything of theirs is on screen
        if (view && base.current !== null) {
            const doc = view.state.doc.toString();
            const changes = theirsOnto(base.current, doc, body, () => (whole = false)).map((h) => ({ from: h.from, to: h.to, insert: h.text }));
            if (changes.length) view.dispatch({ changes, annotations: Transaction.addToHistory.of(false) });
        }
        if (whole) base.current = body; // (else the next save sorts it out: nothing of theirs counts as deleted here)
        if (!pending.current) setText(merged);
    };

    // Save when leaving the note, the editor, or the page (or before a version is restored).
    useEffect(() => {
        const away = () => flush();
        window.addEventListener('pagehide', away);
        library.addEventListener('before-lock', away);
        library.addEventListener('flush', away);
        document.addEventListener('visibilitychange', away);
        return () => {
            window.removeEventListener('pagehide', away);
            library.removeEventListener('before-lock', away);
            library.removeEventListener('flush', away);
            document.removeEventListener('visibilitychange', away);
            clearTimeout(draftTimer.current);
            draftTimer.current = null;
            flush();
        };
    }, [item.id]);
    useEffect(() => {
        if (!editing) flush();
    }, [editing]);

    // Links to notes are page chips (docs/pages.md), here and in database cells.
    setPageContext({ find: (href) => library.noteAt(item.id, href), open: (href) => onOpenPath(href, item) });
    const pageChips = (root) => decorateChips(root);

    const onChange = (body) => {
        setDocText(body);
        pending.current = body;
        library.typing.add(item.id);
        setStatus('Editing…');
        clearTimeout(timer.current);
        timer.current = setTimeout(flush, SAVE_DELAY);
        // Until then (and with someone typing on and on), kept on this device in case the page goes away.
        draftTimer.current ??= setTimeout(() => {
            draftTimer.current = null;
            if (pending.current === null) return;
            const edit = asEdit(pending.current);
            library.keepDraft(item.id, edit.full, edit);
        }, DRAFT_DELAY);
    };

    const html = useMemo(() => (editing || text === undefined ? '' : renderMarkdown(split.body)), [split.body, editing, text]);

    // Math, diagrams and images, once the HTML is in the page.
    useEffect(() => {
        if (!editing && articleRef.current) {
            enhance(articleRef.current, { images: resolveImage, attachments: resolveAttachment, convert: convertMenu }).catch(() => {});
            pageChips(articleRef.current);
            colorCode(articleRef.current);
        }
    }, [html, editing, revision, library.online]);

    // Saves a body changed in the rendered view (ticks, to-do edits).
    const saveBody = (body) => saveFull(FM.join(split.raw, body), text).catch(() => {}); // (already toasted)
    const saveFull = async (full, from = undefined) => {
        show(full);
        try {
            const r = await library.saveNote(item.id, full, { from });
            if (r.merged) show(library.text(item.id) ?? full);
            report(r);
            return r;
        } catch (err) {
            toast(`Could not save: ${err.message}`, 'error');
            throw err;
        }
    };

    // The note's current body, for callbacks that run later (the due picker).
    const bodyRef = useRef(split.body);
    bodyRef.current = split.body;
    useEffect(() => closeDuePicker, [html, editing, item.id]); // its line may be stale after a change

    // ---- Actions (docs/todo.md): this note as the holder of cards, for ../actionflow.js ----
    const [actionDialog, setActionDialog] = useState(false);
    const latest = useRef({});
    latest.current = { editing, saveFull, toast, onOpenItem };
    const actionEnv = useMemo(() => {
        let cache = { doc: null, text: '' };
        const ctx = {
            noteId: item.id,
            // The note's text as it is now: the editor's, when it is being edited (it may be newer than the saved one).
            text() {
                const v = viewRef.current;
                if (latest.current.editing && v) {
                    if (cache.doc !== v.state.doc) cache = { doc: v.state.doc, text: FM.join(FM.split(library.text(item.id) ?? '').raw, v.state.doc.toString()) };
                    return cache.text;
                }
                return library.text(item.id) ?? '';
            },
            async apply(next) {
                const v = viewRef.current;
                if (!latest.current.editing || !v) return latest.current.saveFull(next);
                const { raw, body } = FM.split(next);
                dispatchBody(v, body);
                if (raw !== FM.split(library.text(item.id) ?? '').raw) await library.editFrontMatter(item.id, () => raw);
                return {};
            },
            toast: (message, kind) => latest.current.toast(message, kind),
            open: (target) => latest.current.onOpenItem?.(target),
        };
        return { library, ctx };
    }, [item.id, library]);
    // The cards of the rendered note.
    useLayoutEffect(() => {
        if (editing || !articleRef.current || !bodyRef.current.includes('marknote-action')) return undefined;
        return mountActionCards(articleRef.current, { ...actionEnv, cards: findCards(bodyRef.current) });
    }, [html, editing]);

    // Which to-do blocks have their Done section open (by block number, as a
    // block may gain or lose its Done section), so they stay open across re-renders.
    const openDone = useRef(new Set());
    const refocus = useRef(null);
    const blockIndex = (el) => [...articleRef.current.querySelectorAll('.todo-block')].indexOf(el.closest('.todo-block'));
    useLayoutEffect(() => {
        if (editing || !articleRef.current) return;
        articleRef.current.querySelectorAll('details.todo-done').forEach((d) => {
            d.open = openDone.current.has(blockIndex(d));
        });
        if (refocus.current !== null) {
            articleRef.current.querySelectorAll('input.todo-new')[refocus.current]?.focus();
            refocus.current = null;
        }
    }, [html, editing]);
    useEffect(() => {
        openDone.current = new Set();
        resetDatabaseState();
    }, [item.id]);
    // Database blocks: their interactive tables go into the rendered placeholders.
    useLayoutEffect(() => {
        if (editing || !articleRef.current) return undefined;
        return mountDatabases(articleRef.current, () => bodyRef.current, saveBody);
    }, [html, split.body, editing]); // (a view change leaves the HTML as it was)
    // Toggles, and callouts that can be folded (docs/callouts.md): as they were left on this device, here and in the editor.
    const foldMemory = useMemo(() => {
        const secret = Boolean(library.vault); // titles of encrypted notes are not for the browser's storage
        return { load: () => foldsOf(item.id, secret), save: (folds) => rememberFolds(item.id, folds, secret) };
    }, [item.id, library]);
    const foldable = () => {
        const found = findCallouts(bodyRef.current);
        const keys = foldKeys(found);
        return [...articleRef.current.querySelectorAll('details[data-callout-line]')].map((el) => {
            const i = found.findIndex((c) => c.line === Number(el.dataset.calloutLine));
            return i < 0 ? null : { el, callout: found[i], key: keys[i] };
        }).filter(Boolean);
    };
    useLayoutEffect(() => {
        if (editing || !articleRef.current || !bodyRef.current.includes('[!')) return;
        const folds = foldMemory.load();
        for (const { el, callout, key } of foldable()) el.open = !(folds[key] ?? callout.folded);
    }, [html, editing]);
    const onToggleDetails = (e) => {
        if (e.target.matches?.('details[data-callout-line]')) {
            foldMemory.save(foldsToRemember(foldable().map(({ el, callout, key }) => [callout, key, !el.open])));
            return;
        }
        if (!e.target.matches?.('details.todo-done')) return;
        const i = blockIndex(e.target);
        if (e.target.open) openDone.current.add(i);
        else openDone.current.delete(i);
    };

    const onContentClick = async (e) => {
        const box = e.target.closest('input.task');
        if (box) {
            await saveBody(Todo.toggleLine(split.body, Number(box.dataset.line), box.checked));
            return;
        }
        const due = e.target.closest('[data-due-line]');
        if (due) {
            const line = Number(due.dataset.dueLine);
            openDuePicker(due, due.dataset.due ?? null, (date) => {
                const body = Todo.apply(bodyRef.current, { type: 'due', line, date });
                if (body !== null) saveBody(body);
            });
            return;
        }
        const copy = e.target.closest('.code-copy');
        if (copy) {
            const code = copy.closest('pre')?.querySelector('code')?.textContent ?? '';
            navigator.clipboard?.writeText(code).then(() => {
                copy.textContent = 'Copied';
                setTimeout(() => (copy.textContent = 'Copy'), 1500);
            }, () => toast('Could not copy', 'error'));
            return;
        }
        const empty = e.target.closest('.attachment-empty');
        if (empty) {
            chooseFile({ line: Number(empty.dataset.line) });
            return;
        }
        const sort = e.target.closest('[data-todo-sort]');
        if (sort) {
            const body = Todo.apply(split.body, { type: 'sort', line: Number(sort.dataset.line), sort: sort.dataset.todoSort });
            if (body !== null) await saveBody(body);
            return;
        }
        const rv = e.target.closest('[data-rv]');
        if (rv && !window.getSelection()?.toString()) {
            setActiveRef(rv.dataset.rv);
            setShowReview(true);
        }
        const link = e.target.closest('a[data-note-link]');
        if (link) {
            e.preventDefault();
            onOpenPath(decodeURIComponent(link.getAttribute('data-note-link')), item);
        }
    };

    // Dragging an open item by its grip: reorder, or move it to another to-do block.
    const onContentPointer = (e) => {
        startTodoDrag(e, articleRef.current, ({ line, block, to, same }) => {
            const op = same ? { type: 'move', line, to } : { type: 'transfer', line, toLine: block, to };
            const body = Todo.apply(bodyRef.current, op);
            if (body !== null) saveBody(body);
        });
    };

    const onContentKey = (e) => {
        const input = e.target.closest?.('input.todo-new');
        if (!input || e.key !== 'Enter' || e.isComposing) return;
        e.preventDefault();
        const text = input.value.trim();
        if (!text) return;
        const body = Todo.apply(split.body, { type: 'add', line: Number(input.dataset.todoAdd), text });
        if (body === null) return;
        const index = [...articleRef.current.querySelectorAll('input.todo-new')].indexOf(input);
        refocus.current = index; // keep typing: the same block's field, after the re-render
        saveBody(body);
    };

    // ---- Comments and suggested edits (docs/review.md) ----
    const [docText, setDocText] = useState(null); // the editor's text, while editing
    const [suggesting, setSuggesting] = useState(false); // suggesting mode: edits become suggestions
    // Viewing, Editing (the default) or Suggesting, as in Google Docs.
    const mode = !editing ? 'viewing' : suggesting ? 'suggesting' : 'editing';
    const focusEditor = useRef(false); // the editor takes the focus when you chose it (not on opening a note)
    const chooseMode = (m) => {
        focusEditor.current = m !== 'viewing';
        setSuggesting(m === 'suggesting');
        if ((m !== 'viewing') !== editing) place.current = editing ? placeInEditor(viewRef.current) : placeInArticle(articleRef.current);
        setEditing(m !== 'viewing');
        if (m !== 'viewing') setTimeout(() => viewRef.current?.focus(), 0);
    };
    // The note stays where it is scrolled to.
    const place = useRef(null);
    useEffect(() => {
        const at = place.current;
        place.current = null;
        if (!at) return;
        if (!editing) goToPlaceInArticle(articleRef.current, at);
        else setTimeout(() => viewRef.current && goToPlaceInEditor(viewRef.current, at), 0); // (once it is there)
    }, [editing]);
    useEffect(() => setDocText(null), [editing, item.id]);
    // A link to a block (its first words): the note opens there.
    useEffect(() => {
        if (!goTo || text === undefined) return;
        onWentTo();
        const line = findSlug(split.body, goTo);
        if (line < 0) return;
        setTimeout(() => {
            if (viewRef.current) goToPlaceInEditor(viewRef.current, { line, offset: 24 });
            else if (articleRef.current) goToPlaceInArticle(articleRef.current, { line, offset: 24 });
        }, 60); // (once it is drawn)
    }, [goTo, text === undefined]);
    const reviewText = editing && docText !== null ? docText : split.body;
    const [composer, setComposer] = useState(null); // {kind: comment|suggest, from, to, quote}
    const [activeRef, setActiveRef] = useState(null);
    const [panelWanted, setPanelWanted] = useState(false); // opened by hand on a note with nothing in it yet
    const [bubble, setBubble] = useState(null); // {x, y}: Comment/Suggest beside a selection in the rendered note
    const mainRef = useRef(null);
    // How wide the note itself is, whatever the window: beside two panels it has no room for the comments next to the text.
    const panelRef = useRef(null);
    const [compact, setCompact] = useState(false);
    useLayoutEffect(() => {
        if (typeof ResizeObserver === 'undefined' || !panelRef.current) return undefined;
        const seen = new ResizeObserver(() => setCompact(panelRef.current?.offsetWidth < 640));
        seen.observe(panelRef.current);
        return () => seen.disconnect();
    }, []);
    const reviewCount = useMemo(() => openCount(reviewText), [reviewText]);
    const hasReview = useMemo(() => reviewText.includes('marknote-review') || Review.parseMarks(reviewText).length > 0, [reviewText]);
    const reviewOpen = text !== undefined && (Boolean(composer) || (showReview && (hasReview || panelWanted)));
    const toggleReview = () => {
        if (reviewOpen) {
            setComposer(null);
            setPanelWanted(false);
            setShowReview(false);
        } else {
            setShowReview(true);
            setPanelWanted(true);
        }
    };

    /** Applies a review operation to the editor (one undo step) or the saved note. */
    const applyReview = (op) => {
        const view = viewRef.current;
        const current = editing && view ? view.state.doc.toString() : split.body;
        const body = Review.apply(current, op);
        if (body === null) {
            toast('That cannot be done here: the text may have changed.', 'warning');
            return false;
        }
        if (editing && view) dispatchBody(view, body);
        else saveBody(body);
        return true;
    };

    /** The suggestions (refs) the selection touches, in the editor or the rendered note. */
    const selectedSuggestions = () => {
        const view = viewRef.current;
        if (editing && view) {
            const { from, to } = view.state.selection.main;
            const marks = Review.parseMarks(view.state.doc.toString()).filter((m) => m.type !== 'comment');
            const hit = marks.filter((m) => (from === to ? m.start < from && from < m.end : m.start < to && from < m.end));
            return [...new Set(hit.map((m) => m.ref))];
        }
        const sel = window.getSelection();
        const article = articleRef.current;
        if (!sel || sel.isCollapsed || !article || !article.contains(sel.anchorNode)) return [];
        const r = sel.getRangeAt(0);
        return [...new Set([...article.querySelectorAll('ins[data-rv], del[data-rv]')].filter((el) => r.intersectsNode(el)).map((el) => el.dataset.rv))];
    };

    /** Accepts or rejects every suggestion the selection touches, as one change. */
    const resolveSelected = (accept, refs = selectedSuggestions()) => {
        setBubble(null);
        setContextMenu(null);
        if (!refs.length) return toast('Select text with suggested edits to accept or reject them all.', 'info');
        const view = viewRef.current;
        let body = editing && view ? view.state.doc.toString() : split.body;
        const pos = (ref) => Review.parseMarks(body).find((m) => m.ref === ref)?.start ?? -1;
        let n = 0;
        // Later ones first, so the offsets of unnamed ones ("@12") stay right.
        for (const ref of [...refs].sort((a, b) => pos(b) - pos(a))) {
            const next = Review.apply(body, { type: accept ? 'accept' : 'reject', id: ref });
            if (next !== null) {
                body = next;
                ++n;
            }
        }
        if (!n) return toast('That cannot be done here: the text may have changed.', 'warning');
        if (editing && view) dispatchBody(view, body);
        else saveBody(body);
        toast(`${accept ? 'Accepted' : 'Rejected'} ${n} suggested edit${n === 1 ? '' : 's'}.`, 'info');
    };

    // Right-click on a selection with suggestions: accept or reject them all.
    const [contextMenu, setContextMenu] = useState(null);
    const onReviewContextMenu = (e) => {
        const refs = selectedSuggestions();
        if (!refs.length) return;
        e.preventDefault();
        setContextMenu({ refs });
    };

    /** The selected text as a range of the body: {from, to, quote}, or a message why not. */
    const selectionRange = (kind) => {
        const view = viewRef.current;
        if (editing && view) {
            const { from, to } = view.state.selection.main;
            const quote = view.state.sliceDoc(from, to);
            if (quote.includes('\n')) return 'Select text within one paragraph line.';
            if (from === to && kind === 'comment') return 'Select the text to comment on.';
            return { from, to, quote };
        }
        const sel = window.getSelection();
        const article = articleRef.current;
        if (!sel || sel.isCollapsed || !article || !article.contains(sel.anchorNode)) return kind === 'comment' ? 'Select the text to comment on.' : 'Select the text to change.';
        const raw = sel.toString();
        const quote = raw.trim();
        if (!quote) return 'Select some text.';
        if (/\n/.test(quote)) return 'Select text within one paragraph line.';
        const body = split.body;
        const el = (n) => (n.nodeType === 1 ? n : n.parentElement);
        const block = el(sel.getRangeAt(0).startContainer)?.closest('[data-sl]');
        let lo = 0;
        let hi = body.length;
        let nth = 0;
        if (block && article.contains(block)) {
            const [a, b] = block.dataset.sl.split(',').map(Number);
            const ls = Review.lines(body);
            lo = ls[a]?.start ?? 0;
            hi = ls[Math.max(a, b - 1)]?.end ?? body.length;
            const before = document.createRange();
            before.setStart(block, 0);
            before.setEnd(sel.getRangeAt(0).startContainer, sel.getRangeAt(0).startOffset);
            const lead = raw.length - raw.trimStart().length;
            nth = countOf(before.toString() + raw.slice(0, lead), quote);
        }
        const hits = [];
        for (let i = body.indexOf(quote, lo); i >= 0 && i + quote.length <= hi; i = body.indexOf(quote, i + 1)) hits.push(i);
        const at = hits.length === 1 ? hits[0] : hits[nth];
        if (at === undefined) return 'Formatted text cannot be matched here: edit the note (✎) and select it there.';
        return { from: at, to: at + quote.length, quote };
    };

    const startCompose = (kind) => {
        const r = selectionRange(kind);
        setBubble(null);
        if (typeof r === 'string') {
            toast(r, 'info');
            return;
        }
        setActiveRef(null);
        setComposer({ kind, ...r });
    };

    const submitCompose = (value, who) => {
        const c = composer;
        const view = viewRef.current;
        const current = editing && view ? view.state.doc.toString() : split.body;
        if (current.slice(c.from, c.to) !== c.quote) {
            toast('The text changed meanwhile: select it again.', 'warning');
            setComposer(null);
            return;
        }
        const id = Review.newId(c.kind === 'comment' ? 'c' : 's');
        const op = c.kind === 'comment'
            ? { type: 'comment', from: c.from, to: c.to, id, author: who, time: Review.now(), text: value }
            : { type: 'suggest', from: c.from, to: c.to, insert: value, id, author: who, time: Review.now() };
        if (applyReview(op)) {
            setComposer(null);
            setActiveRef(id);
        }
    };

    /** Scrolls the note to a thread or suggestion. */
    const showRef = (ref) => {
        setActiveRef(ref);
        const view = viewRef.current;
        if (editing && view) {
            const m = findRef(view.state.doc.toString(), ref);
            if (m) view.dispatch({ selection: { anchor: m.from }, scrollIntoView: true });
            return;
        }
        const el = articleRef.current?.querySelector(`[data-rv="${CSS.escape(ref)}"]`);
        for (let d = el?.closest('details'); d; d = d.parentElement.closest('details')) d.open = true;
        el?.scrollIntoView({ block: 'center', behavior: 'smooth' });
    };

    // The active thread's text is outlined in the rendered note.
    useLayoutEffect(() => {
        const a = articleRef.current;
        if (editing || !a) return;
        a.querySelectorAll('.rv-active').forEach((n) => n.classList.remove('rv-active'));
        if (activeRef) a.querySelectorAll(`[data-rv="${CSS.escape(activeRef)}"]`).forEach((n) => n.classList.add('rv-active'));
    }, [activeRef, html, editing]);

    // Comment/Suggest beside a selection in the rendered note.
    const onSelectEnd = () => {
        setTimeout(() => {
            const sel = window.getSelection();
            const a = articleRef.current;
            const main = mainRef.current;
            if (!sel || sel.isCollapsed || !a || !main || !a.contains(sel.anchorNode) || !sel.toString().trim()) return setBubble(null);
            const r = sel.getRangeAt(0).getBoundingClientRect();
            const m = main.getBoundingClientRect();
            setBubble({ x: Math.min(Math.max(8, r.left - m.left + r.width / 2), m.width - 8), y: r.top - m.top, refs: selectedSuggestions() });
        }, 0);
    };

    // ---- Google Docs link (docs/gdocs.md) ----
    const link = useMemo(() => linkOf(reviewText), [reviewText]);
    const [gstate, setGstate] = useState({ status: 'idle', at: null, error: '', busy: false });
    const syncing = useRef(false);
    const syncAgain = useRef(null);
    const currentBody = () => (editing && viewRef.current ? viewRef.current.state.doc.toString() : bodyRef.current);
    /** Puts a sync's result in place, on top of anything typed meanwhile. */
    const adopt = (input, next) => {
        if (next === input) return true;
        // Typed on meanwhile: the result goes on top of that (it is never dropped: its link
        // state matches what was sent to the Doc, and the next sync needs it).
        const now = currentBody();
        const target = rebaseResult(input, next, now);
        if (target === now) return true;
        if (editing && viewRef.current) adoptBody(viewRef.current, target);
        else saveBody(target);
        return true;
    };
    // The Doc's link and sharing, after publishing or from the panel (ShareDocDialog).
    const [shareUrl, setShareUrl] = useState('');
    const runSync = async (how = syncNote) => {
        if (!library.docs || syncing.current) return;
        syncing.current = true;
        setGstate((g) => ({ ...g, status: 'syncing', error: '' }));
        const input = currentBody();
        try {
            const r = await how(input, library.docs, { pictures: library.picturesOf(item.id) });
            const placed = r.noteChanged ? adopt(input, r.text) : true;
            if (r.error) throw r.error; // refused halfway: what was sent is noted, the next sync goes on
            setGstate({ status: placed ? r.status : 'pending', at: new Date(), error: '', busy: false });
            if (!placed || r.status === 'pending') schedule(1500);
            return r;
        } catch (e) {
            if (e?.status === 429) {
                // Google's limit of edits a minute: try again when it has room.
                setGstate((g) => ({ ...g, status: 'pending', error: '', busy: false }));
                schedule(20000);
                return undefined;
            }
            const offline = e?.name === 'OfflineError' || /offline/i.test(e?.message ?? '');
            setGstate((g) => ({ ...g, status: offline ? 'offline' : 'error', error: offline ? '' : e.message, busy: false }));
        } finally {
            syncing.current = false;
        }
    };
    const schedule = (ms) => {
        clearTimeout(syncAgain.current);
        syncAgain.current = setTimeout(() => runSync(), ms);
    };
    // While a linked note is open: now, then every 10 s (when the page is visible), and soon after edits.
    useEffect(() => {
        if (!link || !library.docs || library.isLockedNote?.(item.id)) return undefined;
        runSync();
        const t = setInterval(() => document.visibilityState !== 'hidden' && runSync(), 10000);
        return () => {
            clearInterval(t);
            clearTimeout(syncAgain.current);
        };
    }, [link?.docId, item.id, editing]);
    useEffect(() => {
        if (link) schedule(2500);
    }, [reviewText]);
    const gdocs = !library.docs ? null : link ? {
        linked: true,
        url: docUrl(link.docId),
        status: gstate.status === 'idle' ? 'syncing' : gstate.status,
        at: gstate.at,
        error: gstate.error,
        onSync: () => runSync(),
        onShare: () => setShareUrl(docUrl(link.docId)),
        onCopy: () => navigator.clipboard.writeText(docUrl(link.docId)).then(() => toast('Google Doc link copied.')).catch(() => toast('Could not copy the link.', 'error')),
        onUnlink: () => {
            if (!confirm('Stop syncing this note with its Google Doc? The Doc stays as it is.')) return;
            const input = currentBody();
            adopt(input, unlink(input));
            setGstate({ status: 'idle', at: null, error: '', busy: false });
        },
    } : {
        linked: false,
        busy: gstate.busy,
        error: gstate.error,
        disabled: library.vault ? 'Notes in encrypted notebooks cannot be published: the Doc would hold their text unencrypted.' : '',
        onPublish: async () => {
            if (library.vault) return;
            setGstate({ status: 'syncing', at: null, error: '', busy: true });
            const r = await runSync((input, docs, opts) => publish(input, item.title, docs, opts));
            const made = r && linkOf(r.text);
            if (made) {
                flush(); // the link is saved now, so the menus know (no second Doc)
                setShareUrl(docUrl(made.docId));
            }
        },
    };

    // "Share as Google Doc…" from a menu: once the note is loaded, show the panel and publish.
    useEffect(() => {
        if (!gdocRequest || text === undefined || !gdocs) return;
        onGdocRequestDone();
        setShowReview(true);
        setPanelWanted(true);
        if (!gdocs.linked && !gdocs.disabled) gdocs.onPublish();
    }, [gdocRequest, text === undefined]);

    const onNoteKey = (e) => {
        if ((e.ctrlKey || e.metaKey) && e.altKey && !e.shiftKey && e.key.toLowerCase() === 'm') {
            e.preventDefault();
            startCompose('comment');
        } else if ((e.ctrlKey || e.metaKey) && !e.altKey && !e.shiftKey && e.key.toLowerCase() === 'j' && viewRef.current?.hasFocus) {
            e.preventDefault(); // (the browser's downloads)
            run('joinLines')();
        }
    };

    // ---- The formatting toolbar's groups (as on the desktop) ----
    const [tab, setTab] = useState('format');
    const [notePicker, setNotePicker] = useState(false);
    const [caseMenu, setCaseMenu] = useState(false); // the toolbar's Aa menu
    const [colorMenu, setColorMenu] = useState(null); // the toolbar's colors: {color, back} of what is selected
    const [, setCaret] = useState(0); // re-render the toolbar's ¶/H state as the caret moves
    // A tab whose buttons do not fit scrolls sideways: fade the edge that has more.
    const groupRef = useRef(null);
    const fadeEdges = (el) => {
        if (!el) return;
        el.classList.toggle('more-left', el.scrollLeft > 2);
        el.classList.toggle('more-right', el.scrollLeft + el.clientWidth < el.scrollWidth - 2);
    };
    useLayoutEffect(() => {
        fadeEdges(groupRef.current);
        const on = () => fadeEdges(groupRef.current);
        window.addEventListener('resize', on);
        return () => window.removeEventListener('resize', on);
    }, [tab, editing]);
    // Formatting cannot be a suggestion (docs/review.md): say so rather than change the text untracked.
    const blocked = () => {
        if (suggesting) toast('This cannot be suggested. Switch to Editing mode (top right) to change it.', 'info');
        return suggesting;
    };
    // What the blocks' menus and the keys need of the app.
    const openLink = (href) => {
        if (/^(https?|mailto):/i.test(href)) window.open(href, '_blank', 'noopener');
        else if (!/^[a-z][a-z0-9+.-]*:/i.test(href)) onOpenPath(href, item);
    };
    // An image's caption and width (docs/images.md), from the menu of its block or a click on the caption.
    const [captionOf, setCaptionOf] = useState(null); // {from, to, image}
    const changeImage = (at, to) => {
        viewRef.current?.dispatch({ changes: { from: at.from, to: at.to, insert: imageMarkdown({ ...at.image, ...to }) } });
    };
    const editCaption = (pos) => !blocked() && setCaptionOf(imageAt(viewRef.current.state, pos));
    const moreItems = (view, src) => {
        const text = view.state.sliceDoc(src.from, src.to);
        const file = parseAttachment(text);
        if (file && isCsvName(file.href)) {
            return [
                ['Convert to table', 'table', () => convertCsv('table', { pos: src.from })],
                ['Convert to database', 'list', () => convertCsv('database', { pos: src.from })],
            ];
        }
        const start = /^[ \t>]*(?:(?:[-*+]|\d{1,9}[.)])[ \t]+(?:\[[ xX]\][ \t]+)?)?(?=!\[)/.exec(text);
        const at = start && imageAt(view.state, src.from + start[0].length);
        if (!at || at.to < src.to) return [];
        return [
            [at.image.caption ? 'Edit caption…' : 'Add caption…', 'caption', () => editCaption(at.from)],
            at.image.width && ['Original size', 'image', () => !blocked() && changeImage(at, { width: 0 })],
        ].filter(Boolean);
    };
    const blockEnv = { blocked, suggesting, openLink, editCaption, more: moreItems, convertCsv: convertMenu, changeCase: actions.changeCase, color: actions.color, copyLink: onCopyLink && ((slug) => onCopyLink(item, slug)), pageLink: pageLink && ((url) => pageLink(url, item, viewRef.current.state.doc.toString())) };
    const run = (name, ...args) => () => {
        if (!viewRef.current || blocked()) return;
        actions[name](viewRef.current, ...args);
    };
    const level = editing && viewRef.current ? headingLevel(viewRef.current.state) : -1;
    const GROUPS = {
        format: [
            { icon: 'bold', title: 'Bold (Ctrl+B)', run: run('bold') },
            { icon: 'italic', title: 'Italic (Ctrl+I)', run: run('italic') },
            { icon: 'strike', title: 'Strikethrough (Ctrl+Shift+X)', run: run('strike') },
            { icon: 'code', title: 'Code', run: run('code') },
            { label: 'Aa', title: 'Change case (Ctrl+U, Ctrl+Shift+U, Ctrl+Alt+U)', run: () => setCaseMenu(!caseMenu), on: () => caseMenu },
            { icon: 'color', title: 'Text color and highlight (Ctrl+Shift+H: the last one again)', on: () => Boolean(colorMenu), run: () => {
                const { state } = viewRef.current;
                setColorMenu(colorMenu ? null : colorsOf(state.doc.toString(), state.selection.main.from, state.selection.main.to));
            } },
            '|',
            { label: '¶', title: 'Paragraph (Ctrl+Alt+0)', run: run('setHeading', 0), on: () => level === 0 },
            ...[1, 2, 3, 4, 5, 6].map((n) => ({ label: `H${n}`, title: n <= 4 ? `Heading ${n} (Ctrl+Alt+${n})` : `Heading ${n}`, run: run('setHeading', n), on: () => level === n })),
            '|',
            { icon: 'quote', title: 'Quote (Ctrl+Shift+.)', run: run('quote') },
        ],
        lists: [
            { icon: 'outdent', title: 'Decrease indent (Shift+Tab)', run: run('outdent') },
            { icon: 'indent', title: 'Increase indent (Tab)', run: run('indent') },
            '|',
            { icon: 'list', title: 'Bulleted list (Ctrl+Shift+8)', run: run('bullet') },
            { icon: 'numbered', title: 'Numbered list (Ctrl+Shift+7)', run: run('numbered') },
            { icon: 'checklist', title: 'Checklist (Ctrl+Shift+9)', run: run('task') },
        ],
        insert: [
            { icon: 'link', title: 'Insert link (Ctrl+K with text selected)', run: run('link') },
            { icon: 'noteLink', title: 'Insert note link', run: () => setNotePicker(true) },
            { icon: 'image', title: 'Insert image', run: () => fileInput.current?.click() },
            { icon: 'attach', title: 'Attach a file', run: () => chooseFile() },
            { icon: 'table', title: 'Insert table', run: () => viewRef.current && applyBlockType(viewRef.current, 'Table') },
        ],
        review: [
            { icon: 'comment', text: 'Comment', title: 'Comment on the selected text (Ctrl+Alt+M)', run: () => startCompose('comment') },
            { icon: 'suggest', text: 'Suggest Edit', title: 'Suggest a change to the selected text, for someone to accept or reject', run: () => startCompose('suggest') },
            { icon: 'check', text: 'Accept', title: 'Accept the suggested edits in the selection (or at the cursor)', run: () => resolveSelected(true) },
            { icon: 'close', text: 'Reject', title: 'Reject the suggested edits in the selection (or at the cursor)', run: () => resolveSelected(false) },
            { icon: 'comment', text: reviewCount ? String(reviewCount) : '', title: 'Comments and suggested edits', run: toggleReview, on: () => reviewOpen },
        ],
    };

    const locked = text === undefined && library.locked;
    const meta = FM.parse(split.raw);
    const created = meta.created ?? item.created;

    return (
        <section class={'note-panel' + (compact ? ' compact' : '')} ref={panelRef} aria-label={item.title} onKeyDown={onNoteKey}>
            <header class="toolbar">
                {showBack && <button class="icon-button" onClick={onBack} aria-label="Back to notes"><Icon name="back" /></button>}
                {panels && (!panels.sidebar || !panels.tree) && (
                    <button class="icon-button" aria-label="Show the panels" title={panels.focus ? 'Leave Focus Mode' : 'Show the hidden panels (F9, Shift+F9)'}
                        onClick={() => (panels.focus ? panels.toggleFocus() : (!panels.sidebar && panels.toggle('showSidebar'), !panels.tree && panels.toggle('showTree')))}><Icon name="sidebar" /></button>
                )}
                <div class="note-head">
                    <h1 class="note-title">{item.title}</h1>
                    <span class="save-status" aria-live="polite">{uploading ? 'Uploading…' : status}</span>
                </div>
                <button class="icon-button" aria-label="Search in note" title="Search in note (Ctrl+F)" disabled={locked} onClick={() => {
                    if (viewRef.current) return actions.find(viewRef.current);
                    pendingFind.current = true;
                    setEditing(true);
                }}><Icon name="search" /></button>
                {setFontScale && (
                    <span class="menu-anchor">
                        <button class={'icon-button' + (styleOpen ? ' active' : '')} aria-label="Note style" title="Text size" aria-expanded={styleOpen} onClick={() => setStyleOpen(!styleOpen)}><Icon name="font" /></button>
                        {styleOpen && (
                            <div class="mini-popover" role="dialog" aria-label="Text size">
                                <button class="icon-button" aria-label="Smaller" onClick={() => setFontScale(Math.max(70, fontScale - 10))}>A−</button>
                                <button class="text-button" title="Reset" onClick={() => setFontScale(100)}>{fontScale}%</button>
                                <button class="icon-button" aria-label="Larger" onClick={() => setFontScale(Math.min(160, fontScale + 10))}>A+</button>
                            </div>
                        )}
                    </span>
                )}
                {!locked && (
                    <button class={'icon-button rv-toggle' + (reviewOpen ? ' active' : '')} aria-pressed={reviewOpen} aria-label="Comments"
                        title={reviewCount ? `Comments and suggested edits (${reviewCount} open)` : 'Comments and suggested edits'} onClick={toggleReview}>
                        <Icon name="comment" />{reviewCount > 0 && <span class="badge">{reviewCount}</span>}
                    </button>
                )}
                {panels && (
                    <button class={'icon-button' + (panels.focus ? ' active' : '')} aria-pressed={panels.focus} aria-label="Focus Mode" title="Focus Mode: the note alone"
                        onClick={panels.toggleFocus}><Icon name="focus" /></button>
                )}
                {editing && setLive && (
                    <button class={'icon-button' + (live ? '' : ' active')} aria-pressed={!live} aria-label="Source" title="Show the Markdown source"
                        onMouseDown={(e) => e.preventDefault()} // the caret stays in the text: Enter would press the button again
                        onClick={() => setLive(!live)}><Icon name="braces" /></button>
                )}
                <ModeMenu mode={mode} setMode={chooseMode} disabled={locked} />
                <button class="icon-button" onClick={onMenu} aria-label="Note actions"><Icon name="menu" /></button>
            </header>
            {!locked && <div class="meta-strip">
                <button class="meta-button" onClick={onIcon} title="Set icon">
                    {item.icon ? <ItemIcon item={item} size={18} /> : <Icon name="smile" size={18} />}
                    <span>{item.icon ? 'Icon' : 'Add Icon'}</span>
                </button>
                {created && <span class="meta-created" title={created.toLocaleString()}><Icon name="calendar" size={16} /> Created {formatCreated(created)}</span>}
                <span class="meta-tags">
                    {meta.tags.map((t) => <span class="chip small">{t}</span>)}
                    <button class="meta-button" onClick={onTags} title="Edit tags"><Icon name="tag" size={16} /><span>{meta.tags.length ? 'Edit' : 'Add Tag'}</span></button>
                </span>
                {text !== undefined && <WordCount body={reviewText} viewRef={viewRef} articleRef={articleRef} />}
            </div>}
            {error && <p class="error pad">{error}</p>}
            {locked && (
                <div class="locked-note">
                    <Icon name="lock" size={48} />
                    <h2>This note is encrypted</h2>
                    <p class="hint">Unlock the notebook to read and edit it.</p>
                    <UnlockForm library={library} />
                </div>
            )}
            {text === undefined && !error && !locked && <p class="hint pad">Loading…</p>}
            {text !== undefined && <div class="note-row">
            <div class="note-main" ref={mainRef} onContextMenu={onReviewContextMenu}>
            {editing ? (
                <>
                    {suggesting && <div class="suggesting-banner" role="status"><Icon name="suggest" size={16} /> Suggesting: your edits become suggestions{reviewName ? ` by ${reviewName}` : ''}. <button class="text-button" onClick={() => chooseMode('editing')}>Back to editing</button></div>}
                    <Editor value={split.body} onChange={onChange} viewRef={viewRef} autoFocus={focusEditor.current || focusOnOpen || !split.body.trim()} live={live} suggesting={suggesting} author={reviewName} onCaret={() => setCaret((n) => n + 1)}
                        resolveImage={resolveImage} resolveAttachment={resolveAttachment} onImage={() => fileInput.current?.click()}
                        onFile={(pos) => chooseFile(typeof pos === 'number' ? { pos } : null)} onPage={() => setNotePicker(true)} onAction={() => setActionDialog(true)} actionEnv={actionEnv} onImageFiles={addImages}
                        onAttachFiles={(files, spot) => addFiles(files, { spot })} folds={foldMemory} blockEnv={blockEnv} />
                    <input ref={fileInput} type="file" accept="image/*" multiple hidden
                        onChange={(e) => {
                            addImages([...e.target.files]);
                            e.target.value = '';
                        }} />
                    {blockMenu && (
                        <div class="block-menu-overlay" onMouseDown={(e) => e.preventDefault()} onClick={() => setBlockMenu(null)}>
                            <div class="block-menu" role="menu" aria-label="Block type" onClick={(e) => e.stopPropagation()}>
                                {['Text', 'Lists', 'Blocks', 'Callouts'].map((section) => (
                                    <>
                                        <div class="block-menu-section">{section}</div>
                                        {blockTypes.filter((b) => b.section === section).map((b) => (
                                            <button role="menuitemradio" aria-checked={blockMenu.current === b.label} class={blockMenu.current === b.label ? 'on' : ''}
                                                onClick={() => {
                                                    setBlockMenu(null);
                                                    if (viewRef.current) applyBlockType(viewRef.current, b.label, () => fileInput.current?.click(), () => chooseFile(), () => setNotePicker(true), () => setActionDialog(true));
                                                }}>
                                                <span>{b.label}</span>{b.hint && <code>{b.hint}</code>}
                                            </button>
                                        ))}
                                    </>
                                ))}
                            </div>
                        </div>
                    )}
                    {caseMenu && (
                        <div class="block-menu-overlay" onMouseDown={(e) => e.preventDefault()} onClick={() => setCaseMenu(false)}>
                            <div class="block-menu case-menu" role="menu" aria-label="Change case" onClick={(e) => e.stopPropagation()}>
                                <div class="block-menu-section">Selected text, or the word at the cursor</div>
                                {CASES.map(([label, how, keys]) => (
                                    <button role="menuitem" onClick={() => {
                                        setCaseMenu(false);
                                        run('changeCase', how)();
                                    }}><span>{label}</span><code>{keys}</code></button>
                                ))}
                            </div>
                        </div>
                    )}
                    {colorMenu && (
                        <div class="block-menu-overlay" onMouseDown={(e) => e.preventDefault()} onClick={() => setColorMenu(null)}>
                            <div class="block-menu color-menu" role="menu" aria-label="Color" onClick={(e) => e.stopPropagation()}>
                                {[['color', 'Text color', 'text'], ['back', 'Highlight', 'back']].map(([key, title, part]) => (
                                    <>
                                        <div class="block-menu-section">{title}</div>
                                        <div class="color-swatches" role="group" aria-label={title}>
                                            {['', ...COLORS.map((c) => c[0])].map((name) => (
                                                <button role="menuitemradio" aria-checked={colorMenu[key] === name} class={`swatch${colorMenu[key] === name ? ' on' : ''}`} style={name ? { [key === 'back' ? 'background' : 'color']: `var(--${part}-${name})` } : undefined}
                                                    title={name ? name[0].toUpperCase() + name.slice(1) : 'None'} aria-label={`${title}: ${name || 'none'}`}
                                                    onClick={() => {
                                                        setColorMenu(null);
                                                        run('color', { [key]: name })();
                                                    }}>{name ? 'A' : <Icon name="close" size={16} />}</button>
                                            ))}
                                        </div>
                                    </>
                                ))}
                                <p>For the selected text, or the word at the cursor</p>
                            </div>
                        </div>
                    )}
                    {/* The card goes in as a block of its own, with the cursor below it so the card is drawn at once. */}
                    {actionDialog && (
                        <ActionDialog library={library} ctx={actionEnv.ctx}
                            onCard={(line) => viewRef.current && insertBlockBelow(viewRef.current, `${line}\n`)}
                            onClose={() => {
                                setActionDialog(false);
                                viewRef.current?.focus();
                            }} />
                    )}
                    {captionOf && (
                        <PromptDialog title="Caption" label="Shown under the image" initial={captionOf.image.caption} optional okText="Set"
                            onOk={(caption) => changeImage(captionOf, { caption })} onClose={() => {
                                setCaptionOf(null);
                                viewRef.current?.focus();
                            }} />
                    )}
                    {notePicker && (
                        <NoteLinkPicker library={library} from={item} onClose={() => setNotePicker(false)}
                            onPick={(md) => {
                                setNotePicker(false);
                                if (viewRef.current) actions.insert(viewRef.current, md);
                            }}
                            onCreate={library.online && !item.id.startsWith('local-') ? (title) => library.createSubpage(item.id, title) : null} />
                    )}
                    {/* The desktop's formatting toolbar: tabs (Format, Lists, Insert, Review), one group at a time, undo/redo on the right. */}
                    <div class="format-bar" role="toolbar" aria-label="Formatting">
                        <div class="format-row">
                            <button class={'icon-button block-type' + (blockMenu ? ' active' : '')} aria-label="Block type" title="Block type: change this block or insert one"
                                aria-haspopup="menu" aria-expanded={!!blockMenu} onMouseDown={(e) => e.preventDefault()}
                                onClick={() => setBlockMenu(blockMenu ? null : { current: viewRef.current ? currentBlockType(viewRef.current.state) : null })}>
                                <Icon name="plus" />
                            </button>
                            <div class="format-group" role="group" aria-label={TABS[tab]} ref={groupRef} onScroll={(e) => fadeEdges(e.currentTarget)}>
                                {(GROUPS[tab]).map((b) => (b === '|' ? <span class="format-sep" aria-hidden="true" /> : b.text ? (
                                    <button class={'text-tool' + (b.on?.() ? ' on' : '')} aria-pressed={b.on ? b.on() : undefined} title={b.title}
                                        onMouseDown={(e) => e.preventDefault()} onClick={b.run}>
                                        {b.icon && <Icon name={b.icon} size={16} />} {b.text}
                                    </button>
                                ) : (
                                    <button class={'icon-button' + (b.on?.() ? ' active' : '')} aria-label={b.title.replace(/ \(.*/, '')} title={b.title}
                                        onMouseDown={(e) => e.preventDefault()} onClick={b.run}>
                                        {b.icon ? <Icon name={b.icon} /> : <span class="tool-label">{b.label}</span>}
                                    </button>
                                )))}
                            </div>
                            <span class="format-end">
                                <span class="format-sep" aria-hidden="true" />
                                <button class="icon-button" aria-label="Undo" title="Undo (Ctrl+Z)" onMouseDown={(e) => e.preventDefault()} onClick={() => viewRef.current && actions.undo(viewRef.current)}><Icon name="undo" /></button>
                                <button class="icon-button" aria-label="Redo" title="Redo (Ctrl+Shift+Z)" onMouseDown={(e) => e.preventDefault()} onClick={() => viewRef.current && actions.redo(viewRef.current)}><Icon name="redo" /></button>
                            </span>
                        </div>
                        <div class="format-tabs" role="tablist" aria-label="Toolbar">
                            {Object.entries(TABS).map(([k, label]) => (
                                <button role="tab" aria-selected={tab === k} class={'format-tab' + (tab === k ? ' on' : '')} onMouseDown={(e) => e.preventDefault()} onClick={() => setTab(k)}>{label}</button>
                            ))}
                        </div>
                    </div>
                </>
            ) : (
                <article class="rendered" ref={articleRef} onClick={onContentClick} onKeyDown={onContentKey} onPointerDown={onContentPointer}
                    onDragOver={(e) => {
                        if (!e.dataTransfer?.types?.includes('Files')) return;
                        e.preventDefault();
                        e.target.closest?.('.attachment-empty')?.classList.add('drop-target');
                    }}
                    onDragLeave={(e) => e.target.closest?.('.attachment-empty')?.classList.remove('drop-target')}
                    onDrop={(e) => {
                        const files = [...(e.dataTransfer?.files ?? [])];
                        if (!files.length) return;
                        e.preventDefault();
                        const empty = e.target.closest?.('.attachment-empty');
                        empty?.classList.remove('drop-target');
                        addFiles(files, { dropped: true, ...(empty ? { line: Number(empty.dataset.line) } : {}) });
                    }} onToggleCapture={onToggleDetails}
                    onDblClick={(e) => !e.target.closest('a,input,button,summary') && chooseMode('editing')}
                    onMouseUp={onSelectEnd} onKeyUp={onSelectEnd}
                    dangerouslySetInnerHTML={{ __html: html || '<p class="hint">Empty note. Choose Editing to write.</p>' }} />
            )}
            {bubble && !editing && (
                <div class="rv-bubble" style={{ left: `${bubble.x}px`, top: `${bubble.y}px` }} onMouseDown={(e) => e.preventDefault()}>
                    <button class="text-button" onClick={() => startCompose('comment')}><Icon name="comment" size={16} /> Comment</button>
                    <button class="text-button" onClick={() => startCompose('suggest')}><Icon name="suggest" size={16} /> Suggest</button>
                    {bubble.refs?.length > 0 && <>
                        <button class="text-button" onClick={() => resolveSelected(true, bubble.refs)}><Icon name="check" size={16} /> Accept {bubble.refs.length > 1 ? `All (${bubble.refs.length})` : ''}</button>
                        <button class="text-button" onClick={() => resolveSelected(false, bubble.refs)}><Icon name="close" size={16} /> Reject {bubble.refs.length > 1 ? `All (${bubble.refs.length})` : ''}</button>
                    </>}
                </div>
            )}
            </div>
            {reviewOpen && (
                <ReviewPanel text={reviewText} onOp={applyReview} onShow={showRef} active={activeRef}
                    onClose={toggleReview} composer={composer} onCompose={submitCompose} onCancelCompose={() => setComposer(null)}
                    name={reviewName} setName={setReviewName} gdocs={gdocs} onStart={startCompose} />
            )}
            </div>}
            {contextMenu && (
                <Menu title={`${contextMenu.refs.length} suggested edit${contextMenu.refs.length === 1 ? '' : 's'} selected`} onClose={() => setContextMenu(null)} items={[
                    { label: contextMenu.refs.length > 1 ? `Accept ${contextMenu.refs.length} Suggestions` : 'Accept Suggestion', icon: 'check', action: () => resolveSelected(true, contextMenu.refs) },
                    { label: contextMenu.refs.length > 1 ? `Reject ${contextMenu.refs.length} Suggestions` : 'Reject Suggestion', icon: 'close', action: () => resolveSelected(false, contextMenu.refs) },
                ]} />
            )}
            {shareUrl && <ShareDocDialog url={shareUrl} onClose={() => setShareUrl('')} />}
            <input ref={attachInput} type="file" multiple hidden data-testid="attach-input"
                onChange={(e) => {
                    addFiles([...e.target.files]);
                    e.target.value = '';
                }} />
        </section>
    );
}

const MODES = [
    { id: 'editing', icon: 'edit', label: 'Editing', hint: 'Edit the note directly' },
    { id: 'suggesting', icon: 'suggest', label: 'Suggesting', hint: 'Edits become suggestions others can accept or reject' },
    { id: 'viewing', icon: 'eye', label: 'Viewing', hint: 'Read the note without changing it' },
];

/** The note's mode, as in Google Docs: Editing, Suggesting or Viewing. */
function ModeMenu({ mode, setMode, disabled }) {
    const [open, setOpen] = useState(false);
    const cur = MODES.find((m) => m.id === mode);
    useEffect(() => {
        if (!open) return undefined;
        const close = (e) => !e.target.closest?.('.mode-menu') && setOpen(false);
        const key = (e) => e.key === 'Escape' && setOpen(false);
        document.addEventListener('pointerdown', close);
        document.addEventListener('keydown', key);
        return () => {
            document.removeEventListener('pointerdown', close);
            document.removeEventListener('keydown', key);
        };
    }, [open]);
    return (
        <span class="menu-anchor mode-menu">
            <button class={'mode-button mode-' + mode} disabled={disabled} aria-haspopup="menu" aria-expanded={open}
                aria-label={`Mode: ${cur.label}`} title={`${cur.label} mode: ${cur.hint.toLowerCase()}`} onClick={() => setOpen(!open)}>
                <Icon name={cur.icon} size={18} /><span class="mode-label">{cur.label}</span><Icon name="chevronDown" size={14} />
            </button>
            {open && (
                <div class="mode-popover" role="menu" aria-label="Mode">
                    {MODES.map((m) => (
                        <button role="menuitemradio" aria-checked={m.id === mode} class={'mode-item' + (m.id === mode ? ' current' : '')}
                            onClick={() => {
                                setOpen(false);
                                setMode(m.id);
                            }}>
                            <Icon name={m.icon} size={18} />
                            <span><strong>{m.label}</strong><small>{m.hint}</small></span>
                        </button>
                    ))}
                </div>
            )}
        </span>
    );
}
