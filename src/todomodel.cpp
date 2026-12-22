// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "todomodel.h"

#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
/// Whether two items look the same (their place in the markdown is another matter).
bool same(const TodoBlock::Item &a, const TodoBlock::Item &b)
{
    return a.text == b.text && a.due == b.due && a.done == b.done && a.extra == b.extra;
}

/// Where in @p shorter the @p extra items are missing that @p longer has: where
/// the most of the others, between @p from and @p end, are the same then. Of
/// several places the last: an item split in two keeps its row for the first half.
int gap(const QList<TodoBlock::Item> &shorter, const QList<TodoBlock::Item> &longer, int from, int end, int extra)
{
    int others = 0; // for a gap at `from`: all of them after it
    for (int i = from; i < end; ++i) {
        others += !same(shorter.at(i), longer.at(i + extra));
    }
    int best = from;
    int least = others;
    for (int i = from; i < end; ++i) {
        // The gap one further on: item i before it now.
        others += int(!same(shorter.at(i), longer.at(i))) - int(!same(shorter.at(i), longer.at(i + extra)));
        if (others <= least) {
            least = others;
            best = i + 1;
        }
    }
    return best;
}
}

int TodoItems::count() const
{
    return int(m_items.size());
}

int TodoItems::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant TodoItems::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size()) {
        return {};
    }
    const TodoBlock::Item &item = m_items.at(index.row());
    switch (role) {
    case Line:
        return item.line;
    case Qt::DisplayRole:
    case Text:
        return item.text;
    case Due:
        return item.due;
    case Done:
        return item.done;
    case Notes:
        return item.extra.join(u'\n');
    }
    return {};
}

QHash<int, QByteArray> TodoItems::roleNames() const
{
    return {
        {Line, "line"},
        {Text, "itemText"},
        {Due, "due"},
        {Done, "done"},
        {Notes, "notes"},
    };
}

void TodoItems::show(const QList<TodoBlock::Item> &items)
{
    // What is between the rows at the start and at the end that are the same.
    const int before = count();
    const int now = int(items.size());
    int from = 0;
    while (from < std::min(before, now) && same(m_items.at(from), items.at(from))) {
        ++from;
    }
    int tail = 0;
    while (tail < std::min(before, now) - from && same(m_items.at(before - 1 - tail), items.at(now - 1 - tail))) {
        ++tail;
    }
    const int end = before - tail; // of the rows that differ
    const int endNow = now - tail;

    // First as many rows as there are items…
    if (before == now && end - from > 1) {
        // One item somewhere else (dragged there)?
        if (same(m_items.at(from), items.at(end - 1)) && std::equal(m_items.cbegin() + from + 1, m_items.cbegin() + end, items.cbegin() + from, same)) {
            beginMoveRows({}, from, from, {}, end);
            m_items.move(from, end - 1);
            endMoveRows();
        } else if (same(m_items.at(end - 1), items.at(from))
                   && std::equal(m_items.cbegin() + from, m_items.cbegin() + end - 1, items.cbegin() + from + 1, same)) {
            beginMoveRows({}, end - 1, end - 1, {}, from);
            m_items.move(end - 1, from);
            endMoveRows();
        }
    } else if (now > before) {
        const int at = gap(m_items, items, from, end, now - before);
        beginInsertRows({}, at, at + now - before - 1);
        for (int row = at; row < at + now - before; ++row) {
            m_items.insert(row, items.at(row));
        }
        endInsertRows();
    } else if (now < before) {
        const int at = gap(items, m_items, from, endNow, before - now);
        beginRemoveRows({}, at, at + before - now - 1);
        m_items.remove(at, before - now);
        endRemoveRows();
    }

    // …then what they say.
    const QList<TodoBlock::Item> was = std::exchange(m_items, items);
    int moved = -1; // the first row on another line now
    for (int row = 0; row < now; ++row) {
        const TodoBlock::Item &a = was.at(row);
        const TodoBlock::Item &b = items.at(row);
        if (!same(a, b)) {
            Q_EMIT dataChanged(index(row), index(row), {Qt::DisplayRole, Text, Due, Done, Notes});
        }
        if (moved < 0 && a.line != b.line) {
            moved = row;
        }
    }
    if (moved >= 0) {
        Q_EMIT dataChanged(index(moved), index(now - 1), {Line});
    }
    if (before != now) {
        Q_EMIT countChanged();
    }
}

TodoModel::TodoModel(QObject *parent)
    : QObject(parent)
    , m_open(new TodoItems(this))
    , m_done(new TodoItems(this))
{
}

QString TodoModel::markdown() const
{
    return m_markdown;
}

void TodoModel::setMarkdown(const QString &markdown)
{
    if (m_markdown == markdown) {
        return;
    }
    m_markdown = markdown;
    const auto blocks = TodoBlock::findBlocks(markdown);
    const TodoBlock::Block block = !blocks.isEmpty() && blocks.first().start == 0 ? blocks.first() : TodoBlock::Block();
    const QString sort = std::exchange(m_sort, block.options.sort);
    m_open->show(block.open);
    m_done->show(block.done);
    if (sort != m_sort) {
        Q_EMIT sortChanged();
    }
    Q_EMIT markdownChanged();
}

QString TodoModel::sort() const
{
    return m_sort;
}

TodoItems *TodoModel::open() const
{
    return m_open;
}

TodoItems *TodoModel::done() const
{
    return m_done;
}

#include "moc_todomodel.cpp"
