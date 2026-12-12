// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "actionflow.h"

#include "commands/commandmanager.h"
#include "mdtreemodel/mdtreemodel.h"
#include "mdtreemodel/treeitem.h"
#include "notemetadata/frontmatter.h"

#include "crypto/vaults.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>

using namespace Qt::StringLiterals;

// ---------------------------------------------------------------------------
// The note being edited

ActionLive::ActionLive(MDTreeModel *model)
    : QObject(model)
    , m_model(model)
{
    const auto dirty = [this]() {
        markDirty();
    };
    connect(model, &QAbstractItemModel::dataChanged, this, dirty);
    connect(model, &QAbstractItemModel::rowsInserted, this, dirty);
    connect(model, &QAbstractItemModel::rowsRemoved, this, dirty);
    connect(model, &QAbstractItemModel::rowsMoved, this, dirty);
    connect(model, &QAbstractItemModel::modelReset, this, dirty);
    connect(model, &QAbstractItemModel::layoutChanged, this, dirty);
}

ActionLive *ActionLive::of(MDTreeModel *model)
{
    if (!model) {
        return nullptr;
    }
    if (auto *live = model->findChild<ActionLive *>(QString(), Qt::FindDirectChildrenOnly)) {
        return live;
    }
    return new ActionLive(model);
}

void ActionLive::markDirty()
{
    if (!m_dirty) {
        m_dirty = true;
    }
    Q_EMIT changed();
}

const ActionLive::Note &ActionLive::note()
{
    if (!m_dirty || !m_model || !m_model->rootItem()) {
        return m_note;
    }
    m_dirty = false;
    Note n;
    QStringList pieces;
    for (TreeItem *child : m_model->rootItem()->children()) {
        if (!child) {
            continue;
        }
        if (child->type() == MDOptions::ElementType::Heading) {
            QString md = child->data().value(u"md"_s).toString().trimmed();
            if (!md.startsWith(u'#')) {
                md = QString(child->data().value(u"level"_s).toInt(), u'#') + u' ' + md;
            }
            pieces << md.section(u'\n', 0, 0);
        } else if (child->type() == MDOptions::ElementType::Todo) {
            const QString md = child->todoMarkdown();
            n.blocks << child;
            n.mds << md;
            pieces << md;
        }
    }
    n.text = pieces.join(u"\n\n"_s) + u'\n';
    n.index = ActionBlock::buildIndex(n.text);
    m_note = n;
    return m_note;
}

bool ActionLive::apply(CommandManager *commands, const QString &newText, const QList<TreeItem *> &extra, const QStringList &extraMds)
{
    const Note old = note();
    const auto blocks = TodoBlock::findBlocks(newText);
    if (!commands || blocks.size() != old.blocks.size()) {
        return false;
    }
    const QStringList lines = QString(newText).replace(u"\r\n"_s, u"\n"_s).split(u'\n');
    QList<TreeItem *> items;
    QStringList mds;
    for (int i = 0; i < blocks.size(); ++i) {
        const QString md = lines.mid(blocks.at(i).start, blocks.at(i).end - blocks.at(i).start).join(u'\n');
        if (md != old.mds.at(i)) {
            items << old.blocks.at(i);
            mds << md;
        }
    }
    items << extra;
    mds << extraMds;
    return commands->editBlocks(items, mds);
}

// ---------------------------------------------------------------------------
// Flows

namespace
{
QString holderId(const ActionFlow::Holder &holder)
{
    return ActionNotes::instance()->noteId(holder.path);
}

bool isHolder(const ActionFlow::Holder &holder, const QString &path)
{
    return holder.model && !holder.path.isEmpty() && QDir::cleanPath(path) == QDir::cleanPath(holder.path);
}

QString titleOf(const QString &path)
{
    return QFileInfo(path).completeBaseName();
}

/// A note as the flows work on it: a file's text, or the to-do blocks of the note being edited.
struct Slot {
    QString path;
    bool live = false;
    bool create = false; ///< a new Inbox, written with the row
    QString text;
    QString id;
};

ActionFlow::Outcome fail(const QString &message)
{
    ActionFlow::Outcome o;
    o.error = message;
    return o;
}

/// The Inbox note for a capture or a move: the existing one, or a new one (not written yet).
std::optional<Slot> inboxSlot(const ActionFlow::Holder &holder)
{
    ActionNotes *notes = ActionNotes::instance();
    Slot s;
    const QString path = notes->inboxPath(holder.notebook);
    if (path.isEmpty()) {
        s.path = ActionNotes::freeInboxPath(holder.notebook);
        s.create = true;
        s.text = ActionBlock::newInboxText(QDateTime::currentDateTime());
        return s;
    }
    s.path = path;
    return s;
}

/// Loads a slot's text (a file, or the note being edited). An error message when it cannot be.
QString loadSlot(const ActionFlow::Holder &holder, Slot &s)
{
    if (s.create) {
        return {};
    }
    if (isHolder(holder, s.path)) {
        s.live = true;
        s.text = ActionLive::of(holder.model)->note().text;
        return {};
    }
    const ActionNotes::Info n = ActionNotes::instance()->info(s.path);
    if (n.state == ActionNotes::Info::Locked) {
        return u"That note is locked."_s;
    }
    if (n.state != ActionNotes::Info::Ok) {
        return u"That list is gone."_s;
    }
    // Notes without to-do blocks keep no text in the cache; read it.
    s.text = n.text;
    if (s.text.isEmpty() && n.size > 0) {
        QString text;
        if (NoteIO::read(s.path, &text) != NoteIO::Status::Ok) {
            return u"That list is gone."_s;
        }
        s.text = text;
    }
    s.id = n.id;
    return {};
}
}

QString ActionFlow::ensureNoteId(const QString &path)
{
    ActionNotes *notes = ActionNotes::instance();
    const QString have = notes->noteId(path);
    if (!have.isEmpty()) {
        return have;
    }
    QString text;
    if (NoteIO::read(path, &text) != NoteIO::Status::Ok) {
        return {};
    }
    const ActionBlock::NoteId noted = ActionBlock::withNoteId(text);
    // The editor re-reads the front matter when it saves, so the id is kept.
    return notes->write(path, noted.text) ? noted.id : QString();
}

ActionFlow::Resolved ActionFlow::resolve(const Holder &holder, const QString &id, const QString &to)
{
    Resolved r;
    ActionNotes *notes = ActionNotes::instance();
    if (holder.model && !to.isEmpty() && to == holderId(holder)) {
        // The list is in this very note: what is typed in it now.
        const ActionLive::Note &live = ActionLive::of(holder.model)->note();
        r.path = holder.path;
        r.live = true;
        r.title = titleOf(holder.path);
        r.text = live.text;
        r.index = live.index;
        const auto loc = ActionBlock::findRow(*r.index, id);
        if (!loc) {
            r.status = Resolved::NoRow;
            return r;
        }
        r.loc = *loc;
        r.status = Resolved::Ok;
        r.inbox = notes->inboxPath(holder.notebook) == holder.path;
        r.place = ActionBlock::locationLabel(r.title, *r.index, loc->block, r.inbox);
        return r;
    }
    r.path = notes->pathForId(holder.notebook, to);
    if (r.path.isEmpty()) {
        return r;
    }
    const ActionNotes::Info n = notes->info(r.path);
    r.title = n.title;
    if (n.state == ActionNotes::Info::Locked) {
        r.status = Resolved::Locked;
        return r;
    }
    if (n.state != ActionNotes::Info::Ok) {
        r.status = Resolved::NoNote;
        return r;
    }
    r.text = n.text;
    r.index = n.index ? n.index : ActionBlock::buildIndex(QString());
    const auto loc = ActionBlock::findRow(*r.index, id);
    if (!loc) {
        r.status = Resolved::NoRow;
        return r;
    }
    r.loc = *loc;
    r.status = Resolved::Ok;
    r.inbox = n.inbox && notes->inboxPath(holder.notebook) == r.path;
    r.place = ActionBlock::locationLabel(r.title, *r.index, loc->block, r.inbox);
    return r;
}

ActionFlow::Outcome ActionFlow::edit(const Holder &holder, const QString &id, const QString &to, const ActionBlock::Edit &edit)
{
    const Resolved r = resolve(holder, id, to);
    if (r.status != Resolved::Ok) {
        return fail(u"That action is not in its list any more."_s);
    }
    const auto out = ActionBlock::editRow(r.text, id, edit);
    if (!out) {
        return fail(u"That action is not in its list any more."_s);
    }
    Outcome o;
    if (r.live) {
        o.ok = ActionLive::of(holder.model)->apply(holder.commands, *out);
        if (!o.ok) {
            o.error = u"The note could not be changed."_s;
        }
        return o;
    }
    QString error;
    o.ok = ActionNotes::instance()->write(r.path, *out, &error);
    o.error = error;
    return o;
}

ActionFlow::Outcome ActionFlow::capture(const Holder &holder, const QString &rawText, const QString &due, const Dest &dest)
{
    const QString text = rawText.simplified();
    if (text.isEmpty()) {
        return fail(u"Write what to do."_s);
    }
    Slot slot;
    if (dest.inbox) {
        slot = *inboxSlot(holder);
    } else {
        slot.path = dest.path;
    }
    if (const QString error = loadSlot(holder, slot); !error.isEmpty()) {
        return fail(error);
    }
    int block = dest.block;
    if (dest.inbox) {
        block = 0;
        if (ActionBlock::buildIndex(slot.text)->blocks.isEmpty()) {
            slot.text = ActionBlock::withTodoBlock(slot.text);
        }
    }
    QString id;
    if (slot.live) {
        id = ensureNoteId(slot.path);
        if (id.isEmpty()) {
            return fail(u"This note could not get an id."_s);
        }
    } else {
        const ActionBlock::NoteId noted = ActionBlock::withNoteId(slot.text);
        slot.text = noted.text;
        id = noted.id;
    }
    const auto put = ActionBlock::appendRow(slot.text, block, text, due);
    if (!put) {
        return fail(u"That list is gone."_s);
    }
    Outcome o;
    if (slot.live) {
        o.ok = ActionLive::of(holder.model)->apply(holder.commands, put->text);
        if (!o.ok) {
            return fail(u"The note could not be changed."_s);
        }
    } else {
        QString error;
        if (!ActionNotes::instance()->write(slot.path, put->text, &error)) {
            return fail(error);
        }
        o.ok = true;
    }
    o.id = put->id;
    o.to = id;
    return o;
}

ActionFlow::Outcome ActionFlow::move(const Holder &holder, TreeItem *card, const QString &id, const QString &to, const Dest &dest)
{
    const QString gone = u"That action is not in its list any more."_s;
    const Resolved from = resolve(holder, id, to);
    if (from.status != Resolved::Ok || !card || !holder.commands || card->actionMarkdown().isNull()) {
        return fail(gone);
    }
    ActionNotes *notes = ActionNotes::instance();
    // Working copies of the notes involved, written once each.
    Slot src;
    src.path = from.path;
    if (const QString error = loadSlot(holder, src); !error.isEmpty()) {
        return fail(error);
    }
    Slot dst;
    if (dest.inbox) {
        dst = *inboxSlot(holder);
    } else {
        dst.path = dest.path;
    }
    const bool same = QDir::cleanPath(dst.path) == QDir::cleanPath(src.path) && !dst.create;
    if (same) {
        dst = src;
    } else if (const QString error = loadSlot(holder, dst); !error.isEmpty()) {
        return fail(error);
    }

    const auto taken = ActionBlock::takeRow(src.text, id);
    if (!taken) {
        return fail(gone);
    }
    QString dstText = same ? taken->text : dst.text;
    int block = dest.block;
    if (dest.inbox) {
        block = 0;
        if (ActionBlock::buildIndex(dstText)->blocks.isEmpty()) {
            dstText = ActionBlock::withTodoBlock(dstText);
        }
    }
    QString dstId;
    if (dst.live) {
        dstId = ensureNoteId(dst.path);
        if (dstId.isEmpty()) {
            return fail(u"This note could not get an id."_s);
        }
    } else {
        const ActionBlock::NoteId noted = ActionBlock::withNoteId(dstText);
        dstText = noted.text;
        dstId = noted.id;
    }
    const auto put = ActionBlock::putRow(dstText, block, taken->row);
    if (!put) {
        return fail(u"That list is gone."_s);
    }

    // The card, in the note that holds it.
    const QString cardMd = card->actionMarkdown();
    const auto parsed = ActionBlock::parseCardLine(cardMd.section(u'\n', 0, 0));
    if (!parsed) {
        return fail(gone);
    }
    const QString newCard = ActionBlock::cardLine(put->id, dstId, parsed->meta) + (cardMd.endsWith(u'\r') ? u"\r"_s : QString());

    Outcome o;
    o.id = put->id;
    o.to = dstId;

    // 1. The new place first (a file: written now; the note being edited: with the card, below).
    if (!dst.live) {
        QString error;
        if (!notes->write(dst.path, put->text, &error)) {
            return fail(error); // nothing changed yet: the row is where it was
        }
    }
    // 2. The note that holds the card (and, in it, the new place and the old one, as one undo step).
    ActionLive *live = holder.model ? ActionLive::of(holder.model) : nullptr;
    QString liveText;
    bool liveChanged = false;
    if (live && (dst.live || src.live)) {
        // Both can be this note: the new text has the row taken out and put in.
        liveText = dst.live ? put->text : taken->text;
        liveChanged = true;
    }
    bool applied;
    if (liveChanged) {
        applied = live->apply(holder.commands, liveText, {card}, {newCard});
    } else {
        applied = holder.commands->editBlocks({card}, {newCard}, u"Move action"_s);
    }
    if (!applied) {
        // The card could not be changed: the row stays in both lists (the old one still has it).
        o.warning = u"The action was copied to the new list, but the card could not be updated."_s;
        o.ok = false;
        o.error = o.warning;
        return o;
    }
    // 3. The old place last.
    if (!src.live && !same) {
        QString error;
        if (!notes->write(src.path, taken->text, &error)) {
            o.warning = u"The action is now in both lists: the old one could not be changed (%1)."_s.arg(error);
        }
    }
    o.ok = true;
    return o;
}

ActionBlock::Destinations ActionFlow::destinations(const Holder &holder)
{
    ActionNotes *notes = ActionNotes::instance();
    QList<ActionBlock::NoteRef> refs;
    const QStringList paths = notes->notePaths(holder.notebook);
    refs.reserve(paths.size());
    for (const QString &path : paths) {
        ActionBlock::NoteRef ref;
        ref.path = QDir(holder.notebook).relativeFilePath(path);
        ref.file = path;
        if (isHolder(holder, path)) {
            const ActionLive::Note &live = ActionLive::of(holder.model)->note();
            ref.id = notes->noteId(path);
            ref.title = titleOf(path);
            ref.text = live.text;
            ref.index = live.index;
            // The note being edited may have no id yet; its blocks still count.
            if (ref.id.isEmpty()) {
                ref.id = u"@editing"_s;
            }
        } else {
            const ActionNotes::Info n = notes->info(path);
            if (n.state == ActionNotes::Info::Locked) {
                ref.loaded = false;
            } else if (n.state != ActionNotes::Info::Ok) {
                continue;
            }
            ref.id = n.id;
            ref.title = n.title;
            ref.text = n.text;
            ref.index = n.index;
            if (n.id.isEmpty() && !n.index) {
                continue; // no to-do blocks, no id: nothing to show
            }
        }
        refs << ref;
    }
    const QString inboxPathValue = notes->inboxPath(holder.notebook);
    QString inboxId;
    if (!inboxPathValue.isEmpty()) {
        inboxId = isHolder(holder, inboxPathValue) ? notes->noteId(inboxPathValue) : notes->info(inboxPathValue).id;
    }
    return ActionBlock::destinations(refs, inboxId, {}, inboxPathValue);
}
