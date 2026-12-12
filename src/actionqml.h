// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "actionflow.h"
#include "commands/commandmanager.h"
#include "mdtreemodel/mdtreemodel.h"
#include "mdtreemodel/treeitem.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QtQmlIntegration/qqmlintegration.h>

/// An action card in the editor (docs/todo.md, "Actions"): a live view of a
/// row in a to-do list, read from the target note (a lookup by id in a note
/// that was parsed once) and written back to it. The properties change only
/// when what the card shows changes, so a card is drawn again only then.
class ActionCard : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    /// The note being edited, and where it is.
    Q_PROPERTY(MDTreeModel *model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(CommandManager *commands READ commands WRITE setCommands NOTIFY commandsChanged)
    Q_PROPERTY(QString notePath READ notePath WRITE setNotePath NOTIFY notePathChanged)
    Q_PROPERTY(QString notebookPath READ notebookPath WRITE setNotebookPath NOTIFY notebookPathChanged)
    /// The card's block in the note, and its line.
    Q_PROPERTY(TreeItem *block READ block WRITE setBlock NOTIFY blockChanged)
    Q_PROPERTY(QString markdown READ markdown WRITE setMarkdown NOTIFY markdownChanged)

    /// "ok", "no-note", "no-row", "locked".
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString text READ text NOTIFY textChanged)
    Q_PROPERTY(bool checked READ checked NOTIFY checkedChanged)
    Q_PROPERTY(QString due READ due NOTIFY dueChanged)
    Q_PROPERTY(QString done READ done NOTIFY doneChanged)
    /// Where the row is now: "Inbox", or "Note title › heading".
    Q_PROPERTY(QString place READ place NOTIFY placeChanged)
    Q_PROPERTY(QString title READ title NOTIFY placeChanged)
    Q_PROPERTY(bool inbox READ inbox NOTIFY placeChanged)
    /// The note file the row is in, and the number of its list in the note (-1 when not found).
    Q_PROPERTY(QString targetFile READ targetFile NOTIFY placeChanged)
    Q_PROPERTY(int blockIndex READ blockIndex NOTIFY placeChanged)

public:
    explicit ActionCard(QObject *parent = nullptr);
    ~ActionCard() override;

    MDTreeModel *model() const { return m_model; }
    void setModel(MDTreeModel *model);
    CommandManager *commands() const { return m_commands; }
    void setCommands(CommandManager *commands);
    QString notePath() const { return m_notePath; }
    void setNotePath(const QString &path);
    QString notebookPath() const { return m_notebookPath; }
    void setNotebookPath(const QString &path);
    TreeItem *block() const { return m_block; }
    void setBlock(TreeItem *block);
    QString markdown() const { return m_markdown; }
    void setMarkdown(const QString &markdown);

    QString status() const { return m_status; }
    QString text() const { return m_text; }
    bool checked() const { return m_checked; }
    QString due() const { return m_due; }
    QString done() const { return m_done; }
    QString place() const { return m_place; }
    QString title() const { return m_title; }
    bool inbox() const { return m_inbox; }
    QString targetFile() const { return m_status == QStringLiteral("ok") ? m_target : QString(); }
    int blockIndex() const { return m_blockIndex; }

    /// Tick or untick the row (it moves to Done or back). Returns an error message, or nothing.
    Q_INVOKABLE QString setChecked(bool checked);
    Q_INVOKABLE QString setDue(const QString &date);
    Q_INVOKABLE QString setText(const QString &text);
    /// Moves the row to a destination of ActionHelper.destinations(). Returns {ok, error, warning}.
    Q_INVOKABLE QVariantMap moveTo(const QVariantMap &destination);
    /// The card's line goes (the row stays in its list).
    Q_INVOKABLE void removeCard();
    /// The target note's path in the notebook ("Folder/Note.md"), to open the list; empty when it is not found.
    Q_INVOKABLE QString listPath() const;

Q_SIGNALS:
    void modelChanged();
    void commandsChanged();
    void notePathChanged();
    void notebookPathChanged();
    void blockChanged();
    void markdownChanged();
    void statusChanged();
    void textChanged();
    void checkedChanged();
    void dueChanged();
    void doneChanged();
    void placeChanged();

private:
    ActionFlow::Holder holder() const;
    void scheduleRefresh();
    void refresh();
    void follow(const QString &path, bool live);

    QPointer<MDTreeModel> m_model;
    QPointer<CommandManager> m_commands;
    QString m_notePath;
    QString m_notebookPath;
    QPointer<TreeItem> m_block;
    QString m_markdown;
    QString m_id; ///< the card's row id and target note id
    QString m_to;

    QString m_status = QStringLiteral("no-note");
    QString m_text;
    bool m_checked = false;
    QString m_due;
    QString m_done;
    QString m_place;
    QString m_title;
    bool m_inbox = false;
    int m_blockIndex = -1;

    QString m_target; ///< the target file (watched)
    QMetaObject::Connection m_liveConnection;
    bool m_pending = false;
};

/// What the /action dialog and the card dropdowns need.
class ActionHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit ActionHelper(QObject *parent = nullptr);

    /// Reads the notebook's notes in the background so that the destination list is quick;
    /// true when that has been done already (ready() follows otherwise).
    Q_INVOKABLE bool prepare(const QString &notebookPath);
    /// {entries: [{label, open, inbox, file, block, key}], skipped}: every to-do block of the notebook, "Inbox" first.
    /// The note being edited counts as it is now. Built when asked, kept until a note changes.
    Q_INVOKABLE QVariantMap destinations(MDTreeModel *model, const QString &notePath, const QString &notebookPath);
    /// Captures a row into @p destination (an entry of destinations()). Returns {ok, error, markdown}:
    /// the card to put in the note, only when the row was written.
    Q_INVOKABLE QVariantMap capture(MDTreeModel *model, CommandManager *commands, const QString &notePath, const QString &notebookPath, const QString &text, const QString &due, const QVariantMap &destination);

Q_SIGNALS:
    /// prepare() finished for this notebook.
    void ready(const QString &notebookPath);

private:
    QHash<QString, int> m_warm; ///< notebook → generation its notes were read at
    QSet<QString> m_warming;
    struct Cache {
        QString notebook;
        QString notePath;
        int generation = -1;
        QString liveText;
        qint64 at = 0;
        QVariantMap result;
    } m_cache;
};
