// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "gdocslink.h"
#include "commandmanager.h"
#include "gdocsfake.h"
#include "gdocspicturefiles.h"
#include "mdtreemodel.h"
#include "notehistory.h"
#include "notemetadata/frontmatter.h"
#include "notemetadata/notemetadata.h"
#include "reviewblock.h"
#include "sync/googleauth.h"
#include "sync/syncmanager.h"
#include "vaults.h"

#include <KLocalizedString>
#include <QCoreApplication>
#include <QFileInfo>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::Literals::StringLiterals;

namespace
{
GDocs::Api *s_override = nullptr;

GDocs::Api *fakeFromEnvironment()
{
    static std::unique_ptr<GDocs::FakeApi> fake;
    if (!fake && qEnvironmentVariableIsSet("MARKNOTE_FAKE_GDOCS")) {
        fake = std::make_unique<GDocs::FakeApi>();
    }
    return fake.get();
}
}

QHash<QString, QFuture<GoogleDocLink::Outcome>> GoogleDocLink::s_leftRunning;

GoogleDocLink::GoogleDocLink(QObject *parent)
    : QObject(parent)
{
    m_poll.setInterval(10000);
    connect(&m_poll, &QTimer::timeout, this, &GoogleDocLink::syncNow);
    m_soon.setSingleShot(true);
    m_soon.setInterval(2500);
    connect(&m_soon, &QTimer::timeout, this, &GoogleDocLink::syncNow);
    connect(&m_watcher, &QFutureWatcher<Outcome>::finished, this, &GoogleDocLink::finished);
    // Signing in to (or out of) Google changes whether a note can be
    // published, and starts or stops the sync of a linked one.
    if (Sync::GoogleAuth *google = Sync::SyncManager::instance()->google()) {
        connect(google, &Sync::GoogleAuth::signedInChanged, this, &GoogleDocLink::authChanged);
        connect(google, &Sync::GoogleAuth::configuredChanged, this, &GoogleDocLink::authChanged);
    }
}

void GoogleDocLink::authChanged()
{
    refresh();
    Q_EMIT stateChanged(); // publishBlocked
}

GoogleDocLink::~GoogleDocLink()
{
    writeDeferred();
    if (!m_busy) {
        return;
    }
    // The sync goes on by itself (waiting here for Google's answers froze the window), and its
    // result goes into the note's file: without it, the next sync takes what was sent for the Doc's own.
    if (!m_syncingDoc.isEmpty()) {
        s_leftRunning.insert(m_syncingDoc, m_watcher.future());
    }
    auto *watcher = new QFutureWatcher<Outcome>(QCoreApplication::instance());
    connect(watcher, &QFutureWatcher<Outcome>::finished, watcher, [watcher, path = m_syncingPath, input = m_input, doc = m_syncingDoc]() {
        const GDocs::SyncResult r = watcher->result().result;
        if (r.ok && r.noteChanged) {
            writeResult(path, input, r.text);
        }
        s_leftRunning.remove(doc);
        watcher->deleteLater();
    });
    watcher->setFuture(m_watcher.future());
}

void GoogleDocLink::writeResult(const QString &notePath, const QString &input, const QString &result)
{
    const QString path = notePath.startsWith(u"file:"_s) ? QUrl(notePath).toLocalFile() : notePath;
    QString disk;
    if (path.isEmpty() || result.isEmpty() || NoteIO::read(path, &disk) != NoteIO::Status::Ok) {
        return;
    }
    const FrontMatter::Split parts = FrontMatter::split(disk);
    if (GDocs::linkOf(parts.body).value(u"docId"_s) != GDocs::linkOf(input).value(u"docId"_s)) {
        return; // unlinked, or linked to another Doc, meanwhile
    }
    if (Review::split(parts.body).body != Review::split(result).body) {
        NoteHistory::Options options;
        options.reason = QString::fromLatin1(NoteHistory::Reason::GoogleDocs);
        NoteHistory::snapshotFile(path, options);
    }
    if (NoteIO::write(path, FrontMatter::join(parts.raw, GDocs::rebaseResult(input, result, parts.body)))) {
        Q_EMIT NoteMetadata::instance()->notesRewritten({QUrl::fromLocalFile(path)}); // an editor that has it shows it
    }
}

void GoogleDocLink::writeDeferred()
{
    if (!m_deferredResult.isEmpty()) {
        writeResult(m_notePath, std::exchange(m_deferredInput, {}), std::exchange(m_deferredResult, {}));
    }
}

void GoogleDocLink::setApiOverride(GDocs::Api *api)
{
    // The last one may be going away: nothing must still use it.
    for (QFuture<Outcome> &left : s_leftRunning) {
        left.waitForFinished();
    }
    s_leftRunning.clear();
    s_override = api;
}

MDTreeModel *GoogleDocLink::model() const
{
    return m_model;
}

void GoogleDocLink::setModel(MDTreeModel *model)
{
    if (m_model == model) {
        return;
    }
    if (m_model) {
        disconnect(m_model, nullptr, this, nullptr);
    }
    m_model = model;
    if (m_model) {
        connect(m_model, &MDTreeModel::reviewChanged, this, &GoogleDocLink::refresh);
    }
    Q_EMIT modelChanged();
    refresh();
}

CommandManager *GoogleDocLink::commandManager() const
{
    return m_commands;
}

void GoogleDocLink::setCommandManager(CommandManager *manager)
{
    if (m_commands == manager) {
        return;
    }
    if (m_commands) {
        disconnect(m_commands, nullptr, this, nullptr);
    }
    m_commands = manager;
    if (m_commands) {
        connect(m_commands, &CommandManager::contentChanged, this, &GoogleDocLink::noteEdited);
    }
    Q_EMIT modelChanged();
}

QString GoogleDocLink::notePath() const
{
    return m_notePath;
}

void GoogleDocLink::setNotePath(const QString &path)
{
    if (m_notePath == path) {
        return;
    }
    const auto local = [](const QString &p) {
        return p.startsWith(u"file:"_s) ? QUrl(p).toLocalFile() : p;
    };
    const bool renamed = !m_notePath.isEmpty() && !QFileInfo::exists(local(m_notePath)) && QFileInfo::exists(local(path));
    if (!renamed) {
        writeDeferred(); // another note
    } else if (m_syncingPath == m_notePath) {
        m_syncingPath = path;
    }
    m_notePath = path;
    m_publishWhenLoaded = false;
    m_status = u"idle"_s;
    m_error.clear();
    m_syncedAt = {};
    Q_EMIT notePathChanged();
    refresh();
}

QString GoogleDocLink::title() const
{
    return m_title;
}

void GoogleDocLink::setTitle(const QString &title)
{
    if (m_title != title) {
        m_title = title;
        Q_EMIT notePathChanged();
    }
}

bool GoogleDocLink::active() const
{
    return m_active;
}

void GoogleDocLink::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;
    Q_EMIT activeChanged();
    refresh();
}

bool GoogleDocLink::linked() const
{
    return m_linked;
}

QString GoogleDocLink::url() const
{
    return m_docId.isEmpty() ? QString() : GDocs::docUrl(m_docId);
}

QString GoogleDocLink::status() const
{
    return m_status;
}

QString GoogleDocLink::error() const
{
    return m_error;
}

QDateTime GoogleDocLink::syncedAt() const
{
    return m_syncedAt;
}

bool GoogleDocLink::busy() const
{
    return m_busy;
}

QString GoogleDocLink::publishBlocked() const
{
    if (!m_notePath.isEmpty() && Vaults::instance()->isEncrypted(m_notePath)) {
        return i18nc("@info", "Notes in encrypted notebooks cannot be published: the Doc would hold their text unencrypted.");
    }
    if (s_override || fakeFromEnvironment()) {
        return {};
    }
    const Sync::GoogleAuth *google = Sync::SyncManager::instance()->google();
    if (!google->configured() || !google->signedIn()) {
        return i18nc("@info", "Sign in to Google first: Settings › Sync, or a notebook's sync settings (Google Drive).");
    }
    return {};
}

QString GoogleDocLink::noteText() const
{
    return m_model ? m_model->toMarkdown() : QString();
}

void GoogleDocLink::publishWhenLoaded()
{
    if (m_model && m_model->isLoaded()) {
        m_publishWhenLoaded = false;
        publish();
    } else {
        m_publishWhenLoaded = true;
    }
}

void GoogleDocLink::refresh()
{
    if (m_publishWhenLoaded && m_model && m_model->isLoaded()) {
        m_publishWhenLoaded = false;
        QTimer::singleShot(0, this, &GoogleDocLink::publish);
    }
    // The review data line alone: serialising the whole note on every
    // review change (each sync, each undo) took long on long notes.
    const QJsonObject link = m_model ? GDocs::linkOf(m_model->reviewData()) : QJsonObject();
    const QString docId = link.value(u"docId"_s).toString();
    const bool wasLinked = m_linked;
    m_linked = !docId.isEmpty();
    const bool changedDoc = docId != m_docId;
    m_docId = docId;
    if (m_linked && m_active && publishBlocked().isEmpty()) {
        if (!m_poll.isActive()) {
            m_poll.start();
        }
        if (!wasLinked || changedDoc) {
            m_soon.start(0);
        }
    } else {
        m_poll.stop();
        m_soon.stop();
    }
    if (wasLinked != m_linked || changedDoc) {
        Q_EMIT stateChanged();
    }
}

void GoogleDocLink::noteEdited()
{
    if (m_linked && m_active) {
        m_soon.start(2500);
    }
}

void GoogleDocLink::publish()
{
    if (m_linked || m_busy || !publishBlocked().isEmpty()) {
        return;
    }
    start(true);
}

void GoogleDocLink::syncNow()
{
    if (!m_linked || !publishBlocked().isEmpty()) {
        return;
    }
    if (m_busy) {
        m_soon.start(2500);
        return;
    }
    if (const auto left = s_leftRunning.constFind(m_docId); left != s_leftRunning.constEnd()) {
        if (!left->isFinished()) {
            m_soon.start(300);
            return;
        }
        s_leftRunning.erase(left);
    }
    if (!m_deferredResult.isEmpty()) {
        // The last result still has to go in (a sync from the note without it would read our own edits as the Doc's).
        applyDeferred();
        if (!m_deferredResult.isEmpty()) {
            return;
        }
    }
    start(false);
}

void GoogleDocLink::unlink()
{
    if (!m_linked || !m_commands) {
        return;
    }
    const QString text = noteText();
    m_deferredResult.clear();
    if (m_commands->replaceNote(text, GDocs::unlink(text), i18nc("@action undo", "Stop syncing with Google Docs")) == CommandManager::ReplaceResult::Applied) {
        m_status = u"idle"_s;
        m_error.clear();
        m_syncedAt = {};
        refresh();
        Q_EMIT stateChanged();
    }
}

void GoogleDocLink::setState(const QString &status, const QString &error)
{
    m_status = status;
    m_error = error;
    Q_EMIT stateChanged();
}

void GoogleDocLink::start(bool publishing)
{
    if (!m_model) {
        return;
    }
    m_busy = true;
    m_publishing = publishing;
    m_input = noteText();
    m_syncingPath = m_notePath;
    m_syncingDoc = publishing ? QString() : m_docId;
    setState(u"syncing"_s, {});
    GDocs::Api *shared = s_override ? s_override : fakeFromEnvironment();
    GDocs::NetworkApi::TokenProvider tokens;
    if (!shared) {
        tokens = Sync::SyncManager::instance()->google()->tokenProvider();
    }
    const QString input = m_input;
    const QString title = m_title;
    const QString notePath = m_model->rootItem() ? TreeItem::notePath(m_model->rootItem()->doc()) : QString();
    const QFileInfo note(m_notePath.startsWith(u"file:"_s) ? QUrl(m_notePath).toLocalFile() : m_notePath);
    m_watcher.setFuture(QtConcurrent::run([shared, tokens, input, title, publishing, notePath, note]() {
        // A network client lives on the thread that uses it.
        std::unique_ptr<GDocs::NetworkApi> network;
        GDocs::Api *api = shared;
        if (!api) {
            network = std::make_unique<GDocs::NetworkApi>(tokens);
            api = network.get();
        }
        Outcome out;
        GDocs::PictureFiles pictures(*api, note.absolutePath(), note.completeBaseName(), NoteHistory::notebookOf(note.absoluteFilePath()));
        GDocs::SyncOptions options;
        options.pictures = &pictures;
        out.result = publishing ? GDocs::publish(input, title, *api, options) : GDocs::syncNote(input, *api, options);
        if (out.result.ok && out.result.noteChanged && !out.result.text.isEmpty()) {
            out.parsed = TreeItem::parseMarkdown(out.result.text, notePath);
        }
        return out;
    }));
}

CommandManager::ReplaceResult GoogleDocLink::applyResult(const QString &input, const QString &result, const QSharedPointer<MD::Document> &parsed, bool &rebased)
{
    if (m_model) {
        m_model->flushEdits(); // the block being edited may get new text
    }
    const QString current = noteText();
    rebased = current != input;
    QString target = result;
    if (rebased) {
        // Typed (or edited) meanwhile: the result goes on top of that. Never for another Doc's note.
        if (GDocs::linkOf(current).value(u"docId"_s) != GDocs::linkOf(input).value(u"docId"_s)) {
            return CommandManager::ReplaceResult::Applied;
        }
        target = GDocs::rebaseResult(input, result, current);
    }
    if (target == current) {
        return CommandManager::ReplaceResult::Applied;
    }
    // Text changed in the Doc: keep the note as it was (Version History).
    // Not for review data alone (comments, the link's own bookkeeping).
    if (!m_notePath.isEmpty() && Review::split(current).body != Review::split(target).body) {
        NoteHistory::Options options;
        options.reason = QString::fromLatin1(NoteHistory::Reason::GoogleDocs);
        const QString path = m_notePath.startsWith(u"file:"_s) ? QUrl(m_notePath).toLocalFile() : m_notePath;
        NoteHistory::snapshotFile(path, options);
    }
    const QString label = m_publishing ? i18nc("@action undo", "Share as Google Doc") : i18nc("@action undo", "Sync with Google Docs");
    return m_commands->replaceNote(current, target, label, rebased ? QSharedPointer<MD::Document>() : parsed);
}

void GoogleDocLink::applyDeferred()
{
    if (m_deferredResult.isEmpty() || !m_commands) {
        return;
    }
    bool rebased = false;
    if (applyResult(m_deferredInput, m_deferredResult, {}, rebased) == CommandManager::ReplaceResult::Applied) {
        m_deferredInput.clear();
        m_deferredResult.clear();
        refresh();
        setState(u"synced"_s, {});
    } else {
        m_soon.start(1500);
    }
}

void GoogleDocLink::writeTrace(const GDocs::SyncResult &r, const QString &status, bool rebased)
{
    if (!GDocs::traceEnabled()) {
        return;
    }
    const QString current = noteText();
    QJsonObject line{{u"time"_s, QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                     {u"doc"_s, GDocs::linkOf(r.text).value(u"docId"_s).toString()},
                     {u"status"_s, status},
                     {u"noteChanged"_s, r.noteChanged},
                     {u"docChanged"_s, r.docChanged},
                     {u"rebased"_s, rebased},
                     {u"inputLength"_s, int(m_input.size())},
                     {u"resultLength"_s, int(r.text.size())},
                     {u"currentLength"_s, int(current.size())},
                     {u"noteCommittedLength"_s, r.noteLength},
                     {u"docCommittedLength"_s, r.docLength}};
    if (!r.divergence.isEmpty()) {
        line.insert(u"firstDifference"_s, r.divergence);
    }
    GDocs::trace(line);
}

void GoogleDocLink::finished()
{
    m_busy = false;
    const Outcome outcome = m_watcher.result();
    const GDocs::SyncResult &r = outcome.result;
    if (m_notePath != m_syncingPath) {
        // Another note was opened meanwhile: the result belongs to the first one, in its file.
        m_publishing = false;
        if (r.ok && r.noteChanged) {
            writeResult(m_syncingPath, m_input, r.text);
        }
        setState(u"idle"_s, {});
        refresh();
        if (m_linked) {
            m_soon.start(0);
        }
        return;
    }
    if (!r.ok && r.error.status == 429) {
        setState(u"pending"_s, {});
        m_soon.start(20000);
        return;
    }
    if (!r.ok) {
        setState(r.error.network ? u"offline"_s : u"error"_s, r.error.network ? QString() : r.error.message);
        return;
    }
    QString status = r.status;
    bool rebased = false;
    if (r.noteChanged && m_commands) {
        // A result is never dropped, however the note changed meanwhile: it is rebased onto the
        // note as it is now. Only when it would replace the block being edited does it wait.
        switch (applyResult(m_input, r.text, outcome.parsed, rebased)) {
        case CommandManager::ReplaceResult::Applied:
            break;
        case CommandManager::ReplaceResult::Stale:
        case CommandManager::ReplaceResult::Busy:
            status = u"pending"_s;
            m_deferredInput = m_input;
            m_deferredResult = r.text;
            m_soon.start(1500);
            break;
        }
    }
    // Google's limit of edits a minute: try again when it has room.
    const bool full = r.error.status == 429;
    if (r.status == u"pending"_s && (r.error.message.isEmpty() || full)) {
        m_soon.start(full ? 20000 : 1500);
    }
    writeTrace(r, status, rebased);
    m_syncedAt = QDateTime::currentDateTimeUtc();
    refresh();
    if (!r.error.message.isEmpty() && !full) {
        // What was sent is in the note; the next sync goes on from there.
        setState(r.error.network ? u"offline"_s : u"error"_s, r.error.network ? QString() : r.error.message);
    } else {
        setState(status, {});
    }
    if (m_publishing && m_linked) {
        m_publishing = false;
        Q_EMIT published(url());
    }
}
