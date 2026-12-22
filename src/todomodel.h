// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "todoblock.h"

#include <QAbstractListModel>
#include <QtQmlIntegration/qqmlintegration.h>

/// The open or the done items of a to-do block, one row each.
class TodoItems : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Part of a TodoModel")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        Line = Qt::UserRole + 1, ///< its line in the block's markdown
        Text,
        Due,
        Done,
        Notes, ///< the indented lines under it
    };
    Q_ENUM(Role)

    using QAbstractListModel::QAbstractListModel;

    int count() const;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// Shows @p items. Only the rows that are others now come, go, move or
    /// change: the view keeps the rest (and the field being typed in).
    void show(const QList<TodoBlock::Item> &items);

Q_SIGNALS:
    void countChanged();

private:
    QList<TodoBlock::Item> m_items;
};

/// A to-do block's markdown (docs/todo.md) as its view shows it. Changing the
/// markdown changes the rows it concerns (see TodoItems::show): ticking one of
/// many items must not make all of them again.
class TodoModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    /// The marker line first, as TodoHelper's edits take and return it.
    Q_PROPERTY(QString markdown READ markdown WRITE setMarkdown NOTIFY markdownChanged)
    /// "manual" or "due".
    Q_PROPERTY(QString sort READ sort NOTIFY sortChanged)
    Q_PROPERTY(TodoItems *open READ open CONSTANT)
    Q_PROPERTY(TodoItems *done READ done CONSTANT)

public:
    explicit TodoModel(QObject *parent = nullptr);

    QString markdown() const;
    void setMarkdown(const QString &markdown);
    QString sort() const;
    TodoItems *open() const;
    TodoItems *done() const;

Q_SIGNALS:
    void markdownChanged();
    void sortChanged();

private:
    QString m_markdown;
    QString m_sort = QStringLiteral("manual");
    TodoItems *const m_open;
    TodoItems *const m_done;
};
