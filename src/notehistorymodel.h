// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "notehistory.h"
#include "sync/remotebackend.h"

#include <QAbstractListModel>
#include <QDateTime>
#include <QHash>
#include <QPointer>
#include <QQmlEngine>
#include <QVariantList>

#include <functional>
#include <memory>

/**
 * The versions of one note for the Version History dialog: the ones kept on
 * this computer (NoteHistory) and, for a notebook synced with Google Drive,
 * the revisions Drive keeps of the note's file. Newest first. Versions of an
 * encrypted note are decrypted with the notebook key (it must be unlocked).
 */
class NoteHistoryModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString notePath READ notePath WRITE setNotePath NOTIFY notePathChanged)
    Q_PROPERTY(bool loadingRemote READ loadingRemote NOTIFY loadingChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString remoteError READ remoteError NOTIFY errorChanged)
    Q_PROPERTY(int count READ rowCountProperty NOTIFY countChanged)

public:
    enum Roles {
        TimeRole = Qt::UserRole + 1,
        TimeTextRole,
        SourceRole, ///< "local" or "drive"
        SourceTextRole, ///< "This computer", "Google Drive · Robin"
        ReasonRole,
        ReasonTextRole,
        LoadedRole, ///< its text is here
    };

    explicit NoteHistoryModel(QObject *parent = nullptr);
    ~NoteHistoryModel() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString notePath() const;
    void setNotePath(const QString &path);
    bool loadingRemote() const;
    QString error() const;
    QString remoteError() const;
    int rowCountProperty() const
    {
        return rowCount();
    }

    /// Read the versions again.
    Q_INVOKABLE void reload();
    /// The note's text now (decrypted).
    Q_INVOKABLE QString currentText() const;
    /// A version's text; "" until loaded (textLoaded is emitted then).
    Q_INVOKABLE QString text(int row);
    /// The version's body: its text without front matter (what Restore puts in the editor).
    Q_INVOKABLE QString body(int row);
    /// [{kind: " " | "-" | "+", text}] from the current text to the version:
    /// "-" lines go and "+" lines come back on Restore.
    Q_INVOKABLE QVariantList diff(int row);
    /// {added, removed} line counts of diff(row).
    Q_INVOKABLE QVariantMap diffStats(int row);
    /// Keep the current text as a version (before restoring another).
    Q_INVOKABLE bool snapshotCurrent();
    /// Replace the note file with the version's body (front matter stays).
    /// The current text is kept as a version first.
    Q_INVOKABLE bool restore(int row);
    /// A new note next to this one with the version's text; its path, or "".
    Q_INVOKABLE QString saveAsCopy(int row);

    /// Where Drive revisions come from (tests): a backend and the note's file id.
    using RemoteSource = std::function<std::unique_ptr<Sync::RemoteBackend>(const QString &notePath, QString *fileId)>;
    static void setRemoteSourceForTesting(const RemoteSource &source);

Q_SIGNALS:
    void notePathChanged();
    void loadingChanged();
    void errorChanged();
    void countChanged();
    void textLoaded(int row);
    /// The note file was rewritten (restore): open editors reload it.
    void noteRewritten(const QString &notePath);

private:
    struct Item {
        QDateTime time;
        QString source;
        QString author;
        QString reason;
        QString localFile; ///< local versions
        QString revisionId; ///< Drive versions
        bool loaded = false;
        bool loading = false;
        QString text;
    };
    std::optional<VaultCrypto::Key> key() const;
    QString notebook() const;
    void fetchRemoteList();
    void fetchRemoteText(int row);
    void setError(const QString &error);
    void sortItems();

    QString m_notePath;
    QList<Item> m_items;
    bool m_loadingRemote = false;
    QString m_error;
    QString m_remoteError;
    int m_generation = 0;
    QString m_remoteFileId;
};
