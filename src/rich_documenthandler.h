// SPDX-FileCopyrightText: 2017 The Qt Company Ltd.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef RICHDOCUMENTHANDLER_H
#define RICHDOCUMENTHANDLER_H

#include "documenthandler.h"
#include "mdtreemodel/mdtreemodel.h"

class CommandManager;
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>

class RichDocumentHandler : public DocumentHandler
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(MDTreeModel *treeModel READ treeModel NOTIFY treeModelChanged)
    Q_PROPERTY(TreeItem *searchMatchedBlock READ searchMatchedBlock NOTIFY searchCurrentMatchChanged)
    Q_PROPERTY(QString currentEmojicode READ currentEmojicode WRITE setCurrentEmojicode NOTIFY currentEmojicodeChanged)
    Q_PROPERTY(bool popupVisible READ popupVisible WRITE setPopupVisible NOTIFY popupVisibleChanged)
    /// Changes merged in from disk go through its undo stack.
    Q_PROPERTY(CommandManager *commandManager READ commandManager WRITE setCommandManager NOTIFY commandManagerChanged)

public:
    explicit RichDocumentHandler(QObject *parent = nullptr);

    MDTreeModel *treeModel() const;
    CommandManager *commandManager() const;
    void setCommandManager(CommandManager *manager);

    QString currentEmojicode() const;
    void setCurrentEmojicode(const QString &text);

    bool popupVisible() const;
    void setPopupVisible(bool status);

    /// The note is left although it could not be saved: its text goes into Version History.
    Q_INVOKABLE void keepUnsaved();
    Q_INVOKABLE void checkForShortcode(const QString &text, int cursorPosition);

    int searchMatchCount() const override;
    int searchCurrentMatch() const override;
    TreeItem *searchMatchedBlock() const;

    Q_INVOKABLE int findText(const QString &searchTerm) override;
    Q_INVOKABLE void findNext() override;
    Q_INVOKABLE void findPrevious() override;
    Q_INVOKABLE void clearSearch() override;
    /// Replace in text blocks: asks the page to make the edit (replaceRequested),
    /// as the editor's mode wants; marker syntax is never cut.
    Q_INVOKABLE void replaceCurrent(const QString &replaceText) override;
    Q_INVOKABLE int replaceAll(const QString &replaceText) override;

public Q_SLOTS:
    void load(const QUrl &fileUrl) override;
    bool saveAs(const QUrl &fileUrl) override;
    void updateFileUrl(const QUrl &newUrl) override;
    void reloadFiles(const QList<QUrl> &fileUrls) override;

protected:
    QList<QUrl> heldFiles() const override;

public:

Q_SIGNALS:
    void treeModelChanged();
    void commandManagerChanged();
    void requestScrollToBlock(int topLevelBlockIndex);
    /// Replace the ranges [from, to, from, to…] (in order) of a text block's Markdown @p md with @p text.
    void replaceRequested(TreeItem *block, const QString &md, const QList<int> &ranges, const QString &text);
    void currentEmojicodeChanged();
    void popupVisibleChanged();

private:
    void reset() override
    {
    }
    /// The open note has unsaved edits and changed on disk: merge (true), or
    /// false to reload it.
    bool mergeUnsaved();
    QPointer<CommandManager> m_commands;

    struct RichSearchMatch {
        QPointer<TreeItem> block; ///< (gone when the note was read again meanwhile)
        int topLevelBlockIndex = -1;
        int startPos = 0;
        int length = 0;
        int tableRow = -1;
        int tableCol = -1;
        int occurrence = 0; ///< the how-manieth match in its block (or cell)
    };

    void collectMatches(TreeItem *item, int topLevelIndex, const QString &searchTerm, QList<RichSearchMatch> &matches);
    void updateCurrentMatchNavigation();
    /// The matches again when the note may have changed since they were looked for. False when the
    /// current one is gone (another one, near it, is current then).
    bool refreshMatches();
    /// Forgets what is kept of one note (not of the open one).
    void drop(const QUrl &fileUrl);
    /// Notes opened long ago go from memory, once saved: a session can go through a whole notebook.
    Q_INVOKABLE void dropOldNotes();

    QHash<QUrl, MDTreeModel *> m_models;
    QList<QUrl> m_recent; ///< the notes opened, the last one first
    QTimer m_dropTimer;
    QSet<QUrl> m_pendingLoads;
    QHash<QUrl, QString> m_savedMarkdown;
    QHash<QUrl, QString> m_diskBody; ///< the note's text as its file has it, when last read or written
    MDTreeModel *m_mdTreeModel;
    QList<RichSearchMatch> m_richSearchMatches;
    int m_richSearchCurrentMatch = -1;
    QString m_richSearchTerm;

    QString m_currentEmojicode;
    bool m_popupVisible = false;
};

#endif // RICHDOCUMENTHANDLER_H
