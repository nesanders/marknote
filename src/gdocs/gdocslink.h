// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "../commands/commandmanager.h"
#include "gdocssync.h"

#include <QDateTime>
#include <QFutureWatcher>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QtQmlIntegration/qqmlintegration.h>
#include <md4qt/doc.h>

class CommandManager;
class MDTreeModel;

/// The Google Docs link of the open note (docs/gdocs.md), for the comments
/// panel: publish, live sync while the note is open (on open, every 10 s, and
/// 2.5 s after edits), stop. Syncs run on a worker thread; their results are
/// applied as one undo step, unless the note changed meanwhile (then the next
/// sync merges) or they would replace the block being edited (then they wait).
class GoogleDocLink : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(MDTreeModel *model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(CommandManager *commandManager READ commandManager WRITE setCommandManager NOTIFY modelChanged)
    Q_PROPERTY(QString notePath READ notePath WRITE setNotePath NOTIFY notePathChanged)
    Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY notePathChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)

    Q_PROPERTY(bool linked READ linked NOTIFY stateChanged)
    Q_PROPERTY(QString url READ url NOTIFY stateChanged)
    /// idle, syncing, synced, pending, error, offline
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QDateTime syncedAt READ syncedAt NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    /// Why publishing is not possible now (empty: it is).
    Q_PROPERTY(QString publishBlocked READ publishBlocked NOTIFY stateChanged)

public:
    explicit GoogleDocLink(QObject *parent = nullptr);
    ~GoogleDocLink() override;

    MDTreeModel *model() const;
    void setModel(MDTreeModel *model);
    CommandManager *commandManager() const;
    void setCommandManager(CommandManager *manager);
    QString notePath() const;
    void setNotePath(const QString &path);
    QString title() const;
    void setTitle(const QString &title);
    bool active() const;
    void setActive(bool active);

    bool linked() const;
    QString url() const;
    QString status() const;
    QString error() const;
    QDateTime syncedAt() const;
    bool busy() const;
    QString publishBlocked() const;

    Q_INVOKABLE void publish();
    /// Publishes once the note's text has loaded (a note opened from a menu).
    Q_INVOKABLE void publishWhenLoaded();
    Q_INVOKABLE void syncNow();
    Q_INVOKABLE void unlink();
    /// The note changed: sync soon.
    Q_INVOKABLE void noteEdited();
    /// Re-reads the link from the note (after undo, a reload…).
    Q_INVOKABLE void refresh();

private Q_SLOTS:
    void authChanged();

public:

    /// Tests and MARKNOTE_FAKE_GDOCS: use this API instead of Google (not owned).
    static void setApiOverride(GDocs::Api *api);

Q_SIGNALS:
    void modelChanged();
    void notePathChanged();
    void activeChanged();
    void stateChanged();
    /// "Share as Google Doc" published the note: the Doc's link (to show it and how to share it).
    void published(const QString &url);

private:
    void start(bool publishing);
    void finished();
    /// Puts a sync's result on top of the note as it is now (rebased if it changed since @p input).
    CommandManager::ReplaceResult applyResult(const QString &input, const QString &result, const QSharedPointer<MD::Document> &parsed, bool &rebased);
    void applyDeferred();
    /// Puts a result into a note's file, when the note is not open here any more.
    static void writeResult(const QString &notePath, const QString &input, const QString &result);
    void writeDeferred();
    void writeTrace(const GDocs::SyncResult &r, const QString &status, bool rebased);
    void setState(const QString &status, const QString &error);
    QString noteText() const;

    QPointer<MDTreeModel> m_model;
    QPointer<CommandManager> m_commands;
    QString m_notePath;
    QString m_title;
    bool m_active = false;
    bool m_linked = false;
    QString m_docId;
    QString m_status = QStringLiteral("idle");
    QString m_error;
    QDateTime m_syncedAt;
    bool m_busy = false;
    bool m_publishing = false;
    bool m_publishWhenLoaded = false;
    QString m_input;
    /// A result that could not be applied yet (it would replace the block being edited):
    /// kept, not dropped, as its link state matches what was sent to the Doc.
    QString m_deferredInput;
    QString m_deferredResult;
    bool m_deferredPublishing = false;
    QTimer m_poll;
    QTimer m_soon;
    /// A sync's result, with its text already parsed when the note changes
    /// (parsing a long note on the main thread held the editor up).
    struct Outcome {
        GDocs::SyncResult result;
        QSharedPointer<MD::Document> parsed;
    };
    QFutureWatcher<Outcome> m_watcher;
    QString m_syncingPath; ///< the note the running sync is for
    QString m_syncingDoc; ///< the Doc the running sync is for
    /// Syncs still running when their link (its editor) was closed, by Doc: closing does
    /// not wait for Google, but no other sync of that Doc starts until it is through.
    static QHash<QString, QFuture<Outcome>> s_leftRunning;
};
