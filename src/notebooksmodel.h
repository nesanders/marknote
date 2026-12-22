// SPDX-FileCopyrightText: 2023 Mathis Brüchert <mbb@kaidan.im>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#ifndef NoteBooksModel_H
#define NoteBooksModel_H

#include <QAbstractListModel>
#include <QDir>
#include <QFileSystemWatcher>
#include <QSet>
#include <QTimer>
#include <QQmlEngine>

class NoteBooksModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString storagePath READ storagePath WRITE setStoragePath NOTIFY storagePathChanged)

public:
    enum Role {
        Path = Qt::UserRole + 1,
        Name,
        Icon,
        Color,
        NoteCount,
    };
    Q_ENUM(Role)

    explicit NoteBooksModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &index) const override;

    QVariant data(const QModelIndex &index, int role) const override;

    QHash<int, QByteArray> roleNames() const override;

    QString storagePath() const;
    void setStoragePath(const QString &storagePath);

    Q_INVOKABLE QString addNoteBook(const QString &name, const QString &icon, const QString &color);
    Q_INVOKABLE void editNoteBook(const QString &path, const QString &name, const QString &icon, const QString &color);
    Q_INVOKABLE void deleteNoteBook(const QString &path);
    Q_INVOKABLE void moveNote(const QString &noteUri, const QString &notebookPath);

    Q_INVOKABLE QString iconNameForPath(const QString &path) const;
    Q_INVOKABLE QString colorForPath(const QString &path) const;

Q_SIGNALS:
    void noteBookRenamed(const QString &oldName, const QString &newName, const QString &path);
    void storagePathChanged();

private:
    QModelIndex indexForPath(const QString &path) const;
    QStringList namesOnDisk() const;
    QString pathOf(int row) const;
    /// Notebooks added or removed by something else (another program, a sync): show them as they are.
    void checkNames();
    QStringList m_names; ///< the rows
    std::optional<QDir> m_directory;
    /// The notes in a notebook and its folders (-1: not counted yet). A folder is read again only
    /// after it changed (an autosave does not count the whole notebook again).
    int notesIn(const QString &notebook) const;
    struct Folder {
        int notes = 0; ///< directly in it
        QStringList folders;
        QDateTime modified; ///< when it was read
    };
    static QHash<QString, Folder> readFolders(const QString &notebook, const QHash<QString, Folder> &known);
    void count(const QString &notebook) const;
    /// What is known of a folder (empty: of all) is not true any more.
    void forget(const QString &folder = {});
    mutable QHash<QString, Folder> m_folders;
    mutable QHash<QString, int> m_counts; ///< as last counted
    mutable QSet<QString> m_counting; ///< notebooks
    QSet<QString> m_forgotten; ///< while something was being counted
    mutable QFileSystemWatcher m_watcher;
    QTimer m_countTimer;
    QSet<QString> m_changed;
    QString m_storagePath;
    void updateWatches();
};

#endif // NoteBooksModel_H
