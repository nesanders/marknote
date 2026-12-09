// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "replaceblocks.h"
#include "reviewblock.h"

#include <algorithm>

#include <QTextStream>

namespace
{
QString write(const QSharedPointer<MD::Item> &item)
{
    auto doc = QSharedPointer<MD::Document>::create();
    if (item) {
        doc->appendItem(item);
    }
    QString markdown;
    QTextStream stream(&markdown);
    MD::SerialiseHelper helper;
    doc->write(stream, &helper);
    return markdown.trimmed();
}

QString itemMarkdown(TreeItem *item)
{
    return write(item ? item->item() : QSharedPointer<MD::Item>());
}

/// The markdown of each child of @p parent, with the text being typed in
/// (TreeItem::unparsedMarkdown) applied: what toMarkdown() writes for it.
QStringList childrenMarkdown(TreeItem *parent, int first)
{
    QStringList out;
    const auto block = parent->itemAs<MD::Block>();
    parent->withUnparsedApplied([&]() {
        for (int i = first; i < parent->childCount(); ++i) {
            // The parent's own items: the ones being typed in are swapped in there.
            const bool mirrored = block && block->items().size() == parent->childCount();
            out << write(mirrored ? block->items().at(i) : parent->child(i)->item());
        }
    });
    return out;
}

/// The unchanged items at the start and at the end of @p a and @p b.
std::pair<int, int> commonEnds(const QStringList &a, const QStringList &b)
{
    int prefix = 0;
    while (prefix < a.size() && prefix < b.size() && a.at(prefix) == b.at(prefix)) {
        ++prefix;
    }
    int suffix = 0;
    while (suffix < a.size() - prefix && suffix < b.size() - prefix && a.at(a.size() - 1 - suffix) == b.at(b.size() - 1 - suffix)) {
        ++suffix;
    }
    return {prefix, suffix};
}
}

ReplaceBlocksCommand::ReplaceBlocksCommand(MDTreeModel *model, const QString &markdown, QUndoCommand *parent, const QSharedPointer<MD::Document> &parsed)
    : QUndoCommand(parent)
    , m_model(model)
{
    TreeItem *root = model->rootItem();
    // The anchor item (the note's path, for images) is not content: skip it.
    int first = 0;
    while (first < root->childCount() && root->child(first)->item() && root->child(first)->item()->type() == MD::ItemType::Anchor) {
        ++first;
    }

    // Only the review data line changed (a sync that moved the Doc's
    // revision, a comment resolved…): that block alone, without parsing and
    // comparing the whole note.
    if (markdown.contains(QStringLiteral("marknote-review"))) {
        const Review::Split next = Review::split(markdown);
        const Review::Split now = Review::split(model->toMarkdown());
        if (!next.data.isEmpty() && next.body == now.body && markdown.startsWith(next.body)) {
            int row = -1;
            for (int i = first; i < root->childCount(); ++i) {
                if (!root->child(i)->reviewMarkdown().isNull()) {
                    row = i;
                }
            }
            const QList<TreeItem *> fresh = row >= 0 ? TreeItem::fromMarkdown(markdown.mid(next.body.size()), root->doc()) : QList<TreeItem *>();
            if (fresh.size() == 1 && !fresh.first()->reviewMarkdown().isNull()) {
                if (fresh.first()->reviewMarkdown() == root->child(row)->reviewMarkdown()) {
                    delete fresh.first();
                } else {
                    m_parts.append({root, row, {root->child(row)}, fresh});
                }
                return;
            }
            qDeleteAll(fresh);
        }
    }

    const QStringList oldMd = childrenMarkdown(root, first);
    const QList<TreeItem *> fresh = parsed && !markdown.isEmpty() ? TreeItem::fromParsed(parsed, root->doc()) : TreeItem::fromMarkdown(markdown, root->doc());
    QStringList newMd;
    for (TreeItem *b : fresh) {
        newMd << itemMarkdown(b);
    }
    const auto [prefix, suffix] = commonEnds(oldMd, newMd);
    Part changed{root, first + prefix, {}, fresh.mid(prefix, fresh.size() - prefix - suffix)};
    for (int i = prefix; i < oldMd.size() - suffix; ++i) {
        changed.oldBlocks << root->child(first + i);
    }
    for (int i = 0; i < fresh.size(); ++i) {
        if (i < prefix || i >= fresh.size() - suffix) {
            delete fresh.at(i);
        }
    }

    // The review data line changed too (as after most syncs): a part of its own,
    // so what is left may be one list.
    if (changed.oldBlocks.size() > 1 && changed.newBlocks.size() > 1 && !changed.oldBlocks.last()->reviewMarkdown().isNull()
        && !changed.newBlocks.last()->reviewMarkdown().isNull()) {
        m_parts.append({root, changed.row + int(changed.oldBlocks.size()) - 1, {changed.oldBlocks.takeLast()}, {changed.newBlocks.takeLast()}});
    }

    // One list changed (a long list, an item edited in the Doc): only its items
    // that changed, so the others (and the one being typed in) stay.
    if (changed.oldBlocks.size() == 1 && changed.newBlocks.size() == 1 && changed.oldBlocks.first()->type() == MDOptions::ElementType::List
        && changed.newBlocks.first()->type() == MDOptions::ElementType::List) {
        TreeItem *list = changed.oldBlocks.first();
        TreeItem *freshList = changed.newBlocks.first();
        const QStringList oldItems = childrenMarkdown(list, 0);
        QStringList newItems;
        for (TreeItem *item : freshList->children()) {
            newItems << itemMarkdown(item);
        }
        const auto [itemPrefix, itemSuffix] = commonEnds(oldItems, newItems);
        // Only when the kept items and the new ones make exactly the new list
        // (not when, say, it went from tight to loose).
        auto merged = QSharedPointer<MD::List>::create();
        if (const auto kept = list->itemAs<MD::List>()) {
            merged->setLooseness(kept->looseness()); // the list stays
        }
        for (int i = 0; i < itemPrefix; ++i) {
            merged->appendItem(list->child(i)->item());
        }
        for (int i = itemPrefix; i < newItems.size() - itemSuffix; ++i) {
            merged->appendItem(freshList->child(i)->item());
        }
        for (int i = oldItems.size() - itemSuffix; i < oldItems.size(); ++i) {
            merged->appendItem(list->child(i)->item());
        }
        bool same = false;
        list->withUnparsedApplied([&]() {
            same = write(merged) == write(freshList->item());
        });
        if (same && (itemPrefix > 0 || itemSuffix > 0)) {
            changed.parent = list;
            changed.row = itemPrefix;
            changed.oldBlocks = list->children().mid(itemPrefix, oldItems.size() - itemPrefix - itemSuffix);
            changed.newBlocks = freshList->takeChildren(itemPrefix, newItems.size() - itemPrefix - itemSuffix);
            for (TreeItem *item : std::as_const(changed.newBlocks)) {
                item->setParent(nullptr); // not freshList's any more
            }
            delete freshList;
        }
    }
    if (!changed.oldBlocks.isEmpty() || !changed.newBlocks.isEmpty()) {
        m_parts.append(changed); // after the review line's part: applied before it, rows stay right
    }
}

bool ReplaceBlocksCommand::isNoOp() const
{
    return m_parts.isEmpty();
}

bool ReplaceBlocksCommand::replaces(const TreeItem *block) const
{
    // The block itself, or the block (list item, list…) holding it.
    for (TreeItem *b = const_cast<TreeItem *>(block); b; b = b->parent()) {
        for (const Part &part : m_parts) {
            if (part.oldBlocks.contains(b)) {
                return true;
            }
        }
    }
    return false;
}

void ReplaceBlocksCommand::redo()
{
    // The parts in order: each one's rows are below (or inside) the ones done before.
    for (const Part &part : std::as_const(m_parts)) {
        if (!part.oldBlocks.isEmpty()) {
            m_model->takeItems(part.parent, part.row, part.oldBlocks.size());
        }
        if (!part.newBlocks.isEmpty()) {
            m_model->insertItems(part.parent, part.row, part.newBlocks);
        }
    }
    m_model->refreshReview();
}

void ReplaceBlocksCommand::undo()
{
    for (auto it = m_parts.crbegin(); it != m_parts.crend(); ++it) {
        if (!it->newBlocks.isEmpty()) {
            m_model->takeItems(it->parent, it->row, it->newBlocks.size());
        }
        if (!it->oldBlocks.isEmpty()) {
            m_model->insertItems(it->parent, it->row, it->oldBlocks);
        }
    }
    m_model->refreshReview();
}
