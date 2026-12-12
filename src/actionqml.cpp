// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "actionqml.h"

#include <QDateTime>
#include <cstdio>
#include <QElapsedTimer>
#include <QLoggingCategory>
#include <QDir>
#include <QCoreApplication>
#include <QPointer>
#include <QThreadPool>

using namespace Qt::StringLiterals;

namespace
{
/// MARKNOTE_ACTION_TRACE=1: how long cards and the destination list take (printed to stderr).
bool trace()
{
    static const bool on = qEnvironmentVariableIsSet("MARKNOTE_ACTION_TRACE");
    return on;
}

ActionFlow::Dest destOf(const QVariantMap &d)
{
    ActionFlow::Dest dest;
    dest.path = d.value(u"file"_s).toString();
    dest.block = d.value(u"block"_s).toInt();
    dest.inbox = d.value(u"inbox"_s).toBool();
    return dest;
}
}

// ---------------------------------------------------------------------------
// ActionCard

ActionCard::ActionCard(QObject *parent)
    : QObject(parent)
{
    ActionNotes *notes = ActionNotes::instance();
    connect(notes, &ActionNotes::noteChanged, this, [this](const QString &path) {
        if (!m_target.isEmpty() && path == m_target) {
            scheduleRefresh();
        }
    });
    connect(notes, &ActionNotes::treeChangedSignal, this, &ActionCard::scheduleRefresh);
}

ActionCard::~ActionCard()
{
    if (!m_target.isEmpty()) {
        ActionNotes::instance()->unwatch(m_target);
    }
}

void ActionCard::setModel(MDTreeModel *model)
{
    if (m_model != model) {
        m_model = model;
        Q_EMIT modelChanged();
        scheduleRefresh();
    }
}

void ActionCard::setCommands(CommandManager *commands)
{
    if (m_commands != commands) {
        m_commands = commands;
        Q_EMIT commandsChanged();
    }
}

void ActionCard::setNotePath(const QString &path)
{
    if (m_notePath != path) {
        m_notePath = path;
        Q_EMIT notePathChanged();
        scheduleRefresh();
    }
}

void ActionCard::setNotebookPath(const QString &path)
{
    if (m_notebookPath != path) {
        m_notebookPath = path;
        Q_EMIT notebookPathChanged();
        scheduleRefresh();
    }
}

void ActionCard::setBlock(TreeItem *block)
{
    if (m_block != block) {
        m_block = block;
        Q_EMIT blockChanged();
    }
}

void ActionCard::setMarkdown(const QString &markdown)
{
    if (m_markdown == markdown) {
        return;
    }
    m_markdown = markdown;
    const auto card = ActionBlock::parseCardLine(markdown.section(u'\n', 0, 0));
    m_id = card ? card->id : QString();
    m_to = card ? card->to : QString();
    Q_EMIT markdownChanged();
    scheduleRefresh();
}

ActionFlow::Holder ActionCard::holder() const
{
    return {m_notePath, m_notebookPath, m_model, m_commands};
}

void ActionCard::scheduleRefresh()
{
    if (m_pending) {
        return;
    }
    m_pending = true;
    QTimer::singleShot(0, this, [this]() {
        m_pending = false;
        refresh();
    });
}

void ActionCard::follow(const QString &path, bool live)
{
    ActionNotes *notes = ActionNotes::instance();
    if (path != m_target) {
        if (!m_target.isEmpty()) {
            notes->unwatch(m_target);
        }
        m_target = path;
        if (!m_target.isEmpty() && !live) {
            notes->watch(m_target);
        }
    }
    // The note being edited: what is typed in it shows on the card.
    if (live && !m_liveConnection) {
        if (ActionLive *l = ActionLive::of(m_model)) {
            m_liveConnection = connect(l, &ActionLive::changed, this, &ActionCard::scheduleRefresh);
        }
    } else if (!live && m_liveConnection) {
        disconnect(m_liveConnection);
        m_liveConnection = {};
    }
}

void ActionCard::refresh()
{
    QElapsedTimer timer;
    if (trace()) {
        timer.start();
    }
    const ActionFlow::Resolved r = m_id.isEmpty() || m_notebookPath.isEmpty() ? ActionFlow::Resolved() : ActionFlow::resolve(holder(), m_id, m_to);
    follow(r.path, r.live);

    const auto set = [this](auto &field, const auto &value, auto signal) {
        if (field != value) {
            field = value;
            Q_EMIT(this->*signal)();
        }
    };
    QString status = u"no-note"_s;
    switch (r.status) {
    case ActionFlow::Resolved::Ok:
        status = u"ok"_s;
        break;
    case ActionFlow::Resolved::NoRow:
        status = u"no-row"_s;
        break;
    case ActionFlow::Resolved::Locked:
        status = u"locked"_s;
        break;
    case ActionFlow::Resolved::NoNote:
        break;
    }
    const bool ok = r.status == ActionFlow::Resolved::Ok;
    set(m_status, status, &ActionCard::statusChanged);
    set(m_text, ok ? r.loc.item.text : QString(), &ActionCard::textChanged);
    set(m_checked, ok && r.loc.item.checked, &ActionCard::checkedChanged);
    set(m_due, ok ? r.loc.item.due : QString(), &ActionCard::dueChanged);
    set(m_done, ok ? r.loc.item.done : QString(), &ActionCard::doneChanged);
    const int blockIndex = ok ? r.loc.block : -1;
    const bool placeChanged = m_place != r.place || m_title != r.title || m_inbox != r.inbox || m_blockIndex != blockIndex;
    m_place = r.place;
    m_title = r.title;
    m_inbox = r.inbox;
    m_blockIndex = blockIndex;
    if (placeChanged) {
        Q_EMIT this->placeChanged();
    }
    if (trace()) {
        static qint64 totalNs = 0;
        static int count = 0;
        totalNs += timer.nsecsElapsed();
        if (++count == 1 || count % 10 == 0) {
            fprintf(stderr, "action trace: %lld ms epoch: %d card refreshes, %.2f ms in all, %d note parses\n", QDateTime::currentMSecsSinceEpoch(), count, totalNs / 1e6, ActionBlock::parseCount());
        }
    }
}

QString ActionCard::setChecked(bool checked)
{
    QElapsedTimer timer;
    timer.start();
    ActionBlock::Edit e;
    e.type = ActionBlock::Edit::Toggle;
    e.checked = checked;
    const auto out = ActionFlow::edit(holder(), m_id, m_to, e);
    scheduleRefresh();
    if (trace()) {
        fprintf(stderr, "action trace: tick took %.2f ms\n", timer.nsecsElapsed() / 1e6);
    }
    return out.ok ? QString() : out.error;
}

QString ActionCard::setDue(const QString &date)
{
    ActionBlock::Edit e;
    e.type = ActionBlock::Edit::Due;
    e.date = date.isEmpty() ? QString() : date;
    const auto out = ActionFlow::edit(holder(), m_id, m_to, e);
    scheduleRefresh();
    return out.ok ? QString() : out.error;
}

QString ActionCard::setText(const QString &text)
{
    if (text.simplified().isEmpty()) {
        return QString(); // the text must not be empty: the card shows the row's text again
    }
    ActionBlock::Edit e;
    e.type = ActionBlock::Edit::Text;
    e.text = text;
    const auto out = ActionFlow::edit(holder(), m_id, m_to, e);
    scheduleRefresh();
    return out.ok ? QString() : out.error;
}

QVariantMap ActionCard::moveTo(const QVariantMap &destination)
{
    const auto out = ActionFlow::move(holder(), m_block, m_id, m_to, destOf(destination));
    // The card's own line changed (its target): the block's markdown follows through the model.
    scheduleRefresh();
    return {{u"ok"_s, out.ok}, {u"error"_s, out.error}, {u"warning"_s, out.warning}};
}

void ActionCard::removeCard()
{
    if (m_block && m_commands) {
        m_commands->removeBlocks({m_block});
    }
}

QString ActionCard::listPath() const
{
    if (m_target.isEmpty()) {
        return {};
    }
    return QDir(m_notebookPath).relativeFilePath(m_target);
}

// ---------------------------------------------------------------------------
// ActionHelper

ActionHelper::ActionHelper(QObject *parent)
    : QObject(parent)
{
}

bool ActionHelper::prepare(const QString &notebookPath)
{
    ActionNotes *notes = ActionNotes::instance();
    if (m_warm.value(notebookPath, -1) == notes->generation()) {
        return true;
    }
    if (m_warming.contains(notebookPath)) {
        return false;
    }
    m_warming.insert(notebookPath);
    const int generation = notes->generation();
    QElapsedTimer started;
    started.start();
    QPointer<ActionHelper> self(this);
    // Reads every note that changed since last time (the rest costs a stat each), off the GUI thread.
    QThreadPool::globalInstance()->start([notebookPath, generation, self, started]() mutable {
        ActionNotes *n = ActionNotes::instance();
        const QStringList paths = n->notePaths(notebookPath);
        for (const QString &p : paths) {
            n->info(p);
        }
        QMetaObject::invokeMethod(
            qApp,
            [self, notebookPath, generation, started]() {
                if (trace()) {
                    fprintf(stderr, "action trace: notebook read in the background in %.2f ms\n", started.nsecsElapsed() / 1e6);
                }
                if (self) {
                    self->m_warming.remove(notebookPath);
                    self->m_warm.insert(notebookPath, generation);
                    Q_EMIT self->ready(notebookPath);
                }
            },
            Qt::QueuedConnection);
    });
    return false;
}

QVariantMap ActionHelper::destinations(MDTreeModel *model, const QString &notePath, const QString &notebookPath)
{
    ActionNotes *notes = ActionNotes::instance();
    const QString liveText = model ? ActionLive::of(model)->note().text : QString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_cache.generation == notes->generation() && m_cache.notebook == notebookPath && m_cache.notePath == notePath && m_cache.liveText == liveText
        && now - m_cache.at < 10000) {
        return m_cache.result;
    }
    const ActionFlow::Holder holder{notePath, notebookPath, model, nullptr};
    QElapsedTimer timer;
    timer.start();
    const ActionBlock::Destinations d = ActionFlow::destinations(holder);
    if (trace()) {
        fprintf(stderr, "action trace: destination list built in %.2f ms (%lld entries)\n", timer.nsecsElapsed() / 1e6, qint64(d.entries.size()));
    }
    QVariantList entries;
    for (const ActionBlock::Dest &e : d.entries) {
        entries << QVariantMap{
            {u"key"_s, e.key},
            {u"label"_s, e.label},
            {u"open"_s, e.open},
            {u"inbox"_s, e.inbox},
            {u"file"_s, e.file},
            {u"block"_s, e.block},
        };
    }
    QVariantMap result{{u"entries"_s, entries}, {u"skipped"_s, d.skipped}};
    m_cache = Cache{notebookPath, notePath, notes->generation(), liveText, now, result};
    return result;
}

QVariantMap ActionHelper::capture(MDTreeModel *model, CommandManager *commands, const QString &notePath, const QString &notebookPath, const QString &text, const QString &due, const QVariantMap &destination)
{
    const ActionFlow::Holder holder{notePath, notebookPath, model, commands};
    const auto out = ActionFlow::capture(holder, text, due, destOf(destination));
    QVariantMap map{{u"ok"_s, out.ok}, {u"error"_s, out.error}};
    if (out.ok) {
        map[u"markdown"_s] = ActionBlock::cardLine(out.id, out.to);
    }
    return map;
}

