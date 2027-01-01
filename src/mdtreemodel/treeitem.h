// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef TREEITEM_H
#define TREEITEM_H

#include "mdoptions/mdoptions.h"
#include <QObject>
#include <functional>
#include <QVariant>
#include <md4qt/doc.h>

class TreeItem : public QObject
{
    Q_OBJECT

    /// What the block holds, as its kind of block needs it; without html.
    Q_PROPERTY(QVariantMap data READ outline NOTIFY dataChanged)
    /// The text of a paragraph or heading as it is shown: made when it is read, so not while it is being edited.
    Q_PROPERTY(QString html READ html NOTIFY dataChanged)
    /// What kind of block it is, without rendering it (data does, each time it is read).
    Q_PROPERTY(MDOptions::ElementType type READ type NOTIFY dataChanged)
    /// A toggle, or a callout that can be folded: only its title is shown (docs/callouts.md).
    Q_PROPERTY(bool folded READ folded NOTIFY foldedChanged)
    Q_PROPERTY(TreeItem *parent READ parent CONSTANT)
    Q_PROPERTY(QList<TreeItem *> children READ children CONSTANT)

public:
    explicit TreeItem(QSharedPointer<MD::Document> doc, TreeItem *parent = nullptr, QObject *parentObject = nullptr);
    ~TreeItem();

    void appendChild(TreeItem *child);
    void insertChild(int childRow, TreeItem *child);
    TreeItem *removeChild(int childRow);

    QList<TreeItem *> takeChildren(int startIndex, int count = -1);
    void insertChildren(int startIndex, const QList<TreeItem *> &children);
    void removeChildren(int startIndex, int count = -1);
    void moveChildren(int sourceRow, int count, TreeItem *destination, int destRow);

    TreeItem *child(int childRow);
    int childCount() const;

    int columnCount() const;
    TreeItem *parent();
    /// The note's root, unless this block was taken out of it (then the topmost of what was taken out).
    const TreeItem *topmost() const;
    int row() const;

    /// outline(), and "html".
    QVariantMap data() const;
    QVariantMap outline() const;
    QString html() const;
    MDOptions::ElementType type() const;

    QSharedPointer<MD::Item> item() const;
    void setItem(const QSharedPointer<MD::Item> &item);

    template<typename T>
    QSharedPointer<T> itemAs() const
    {
        return m_item ? m_item.dynamicCast<T>() : QSharedPointer<T>();
    }

    QList<TreeItem *> children() const;
    bool isDescendantOf(TreeItem *other) const;

    static TreeItem *buildTree(const QSharedPointer<MD::Item> &item, QSharedPointer<MD::Document> doc);
    static QSharedPointer<MD::Item> createMDItem(MDOptions::ElementType type, const QString &text = QString());
    static TreeItem *createTreeItem(MDOptions::ElementType type, QSharedPointer<MD::Document> doc, const QString &text = QString());
    static QList<TreeItem *> fromMarkdown(const QString &markdown, QSharedPointer<MD::Document> doc);
    /// The blocks @p markdown is where @p place is: as fromMarkdown, but one text or heading for the title of a callout or toggle.
    static QList<TreeItem *> fromMarkdownFor(const TreeItem *place, const QString &markdown);
    /// Text as typed in a paragraph: four spaces or a tab before it do not make it code.
    static QString withoutIndent(const QString &text);
    /// fromMarkdown in two steps, the first one safe on any thread: parses
    /// @p markdown (blocks grouped as on opening a note) for the note at @p notePath
    /// (notePath(), for relative links and images)…
    static QSharedPointer<MD::Document> parseMarkdown(const QString &markdown, const QString &notePath);
    /// …then the blocks of the parsed document, for the note @p doc.
    static QList<TreeItem *> fromParsed(const QSharedPointer<MD::Document> &parsed, QSharedPointer<MD::Document> doc);
    /// The path of the note @p doc was read from (its anchor), or empty.
    static QString notePath(const QSharedPointer<MD::Document> &doc);
    /// Replace the items that make up each to-do block (marker, lists, Done
    /// section) at the top of @p doc, parsed from @p markdown, with one raw
    /// item holding the block's text, so it is written back verbatim.
    static void groupTodoBlocks(const QSharedPointer<MD::Document> &doc, const QString &markdown);

    /// Replace the items that make up each database block (marker comment and
    /// table, docs/database.md) with one raw item holding the block's text.
    static void groupDatabases(const QSharedPointer<MD::Document> &doc, const QString &markdown);

    /// Replace each action card line (docs/todo.md, "Actions") with a raw item holding it.
    static void groupActions(const QSharedPointer<MD::Document> &doc, const QString &markdown);

    /// Replace each top-level paragraph of @p doc that is a file attachment
    /// (docs/attachments.md) with one raw item holding its exact text.
    static void groupAttachments(const QSharedPointer<MD::Document> &doc, const QString &markdown);
    /// Keeps the line breaks right inside the dollars of formulas written over several lines.
    /// And the ids of comments and suggestions in headings where they are.
    static void keepAsWritten(const QSharedPointer<MD::Document> &doc, const QString &markdown);
    /// Replace the review data line (docs/review.md) with a raw item holding its text.
    static void groupReview(const QSharedPointer<MD::Document> &doc, const QString &markdown);
    /// A callout or toggle (docs/callouts.md), which has the type of a quote.
    bool isCallout() const;
    /// The title of a callout or toggle: its first block.
    bool isCalloutTitle() const;
    bool folded() const;
    /// (See MDTreeModel::setFolded; -1: not known yet, which counts as open.)
    int foldState() const { return m_fold; }
    void setFoldState(int state);
    /// All groupings, as done when a note is opened or markdown is pasted.
    static void groupSpecialBlocks(const QSharedPointer<MD::Document> &doc, const QString &markdown);

    /// The markdown of an attachment block, or a null string for other blocks.
    QString attachmentMarkdown() const;

    /// The markdown of a to-do block, or a null string for other blocks.
    QString todoMarkdown() const;
    /// The markdown of a database block, or a null string for other blocks.
    QString databaseMarkdown() const;
    /// The card line of an action block, or a null string for other blocks.
    QString actionMarkdown() const;
    /// The review data line, or a null string for other blocks.
    QString reviewMarkdown() const;
    /// The markdown of a to-do, database or review block (kept as raw text), else a null string.
    QString blockMarkdown() const;
    /// Replace a to-do or database block's markdown.
    void setTodoMarkdown(const QString &markdown);

    bool isParsed() const;
    void setUnparsedMarkdown(const QString &text);
    QString unparsedMarkdown() const;
    /// Whether text was typed in it that is not parsed yet (so its type may not be what the text says).
    Q_INVOKABLE bool hasUnparsedMarkdown() const;
    void clearUnparsedMarkdown();
    /// Sets the unparsed markdown without telling anyone; returns the previous one.
    QString swapUnparsedMarkdown(const QString &text);
    void commitUnparsedMarkdown();
    /// Exchanges what the two are (their Markdown item and its pieces), not where they are.
    void swapContent(TreeItem *other);
    /// Run fn with text still being edited (not yet parsed) temporarily put
    /// into the document, so it can be serialized; then put everything back.
    void withUnparsedApplied(const std::function<void()> &fn);

    void setUnparsedMarkdownForTable(const QString &text, int row, int col);
    void clearUnparsedTableMarkdown();

    void setCode(const QString &text, const QString &lang);
    void setTableCellMarkdown(int row, int col, const QString &markdown);

    void insertRowInTable(int row, QSharedPointer<MD::TableRow> rowToInsert = nullptr, const QList<QString> &unparsedMdRow = {});
    void insertColInTable(int col, const QList<QSharedPointer<MD::TableCell>> &colToInsert = {}, const QList<QString> &unparsedMdCol = {});
    void removeRowFromTable(int row);
    void removeColFromTable(int col);

    QSharedPointer<MD::Document> doc() const;

    Q_SIGNAL
    void dataChanged();
    Q_SIGNAL
    void foldedChanged();

private:
    QSharedPointer<MD::Document> m_doc;
    QSharedPointer<MD::Item> m_item;
    QString unparsedHtml() const;

    QString m_unparsedMd;
    mutable QString m_unparsedHtml; ///< of m_unparsedMd, made when it is asked for
    /// m_unparsedMd parsed (as the title of a callout, or not): each look at the note's text needs it.
    QList<QSharedPointer<MD::Item>> unparsedItems() const;
    mutable QList<QSharedPointer<MD::Item>> m_unparsedItems;
    mutable bool m_unparsedAsTitle = false;
    std::unique_ptr<QList<QList<QString>>> m_unparsedTableMd;
    qsizetype m_codeFence = 0; // the length of a code block's fence before the first change of its code
    int m_fold = -1;

    TreeItem *m_parent;
    QList<TreeItem *> m_children;
};

#endif // TREEITEM_H
