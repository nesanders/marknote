// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "replaceblocks.h"
#include "calloutblock.h"
#include "reviewblock.h"

#include <algorithm>
#include <utility>

#include <QHash>
#include <QRegularExpression>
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

/// The markdown of each child of @p parent (from @p first, @p count of them or all), with the text being typed in
/// (TreeItem::unparsedMarkdown) applied: what toMarkdown() writes for it.
QStringList childrenMarkdown(TreeItem *parent, int first, int count = -1)
{
    QStringList out;
    const auto block = parent->itemAs<MD::Block>();
    parent->withUnparsedApplied([&]() {
        const int end = count < 0 ? parent->childCount() : std::min(first + count, parent->childCount());
        for (int i = first; i < end; ++i) {
            // The parent's own items: the ones being typed in are swapped in there.
            const bool mirrored = block && block->items().size() == parent->childCount();
            out << write(mirrored ? block->items().at(i) : parent->child(i)->item());
        }
    });
    return out;
}

/// Rows [oldAt, oldAt + oldCount) that become [newAt, newAt + newCount).
struct Hunk {
    int oldAt, oldCount, newAt, newCount;
};

/// What differs between @p a and @p b, first to last (Myers' algorithm; one
/// hunk between the common ends when there are very many differences).
QList<Hunk> hunksOf(const QStringList &a, const QStringList &b)
{
    int prefix = 0;
    while (prefix < a.size() && prefix < b.size() && a.at(prefix) == b.at(prefix)) {
        ++prefix;
    }
    int suffix = 0;
    while (suffix < a.size() - prefix && suffix < b.size() - prefix && a.at(a.size() - 1 - suffix) == b.at(b.size() - 1 - suffix)) {
        ++suffix;
    }
    const int n = int(a.size()) - prefix - suffix;
    const int m = int(b.size()) - prefix - suffix;
    if (n == 0 && m == 0) {
        return {};
    }
    if (n == 0 || m == 0) {
        return {{prefix, n, prefix, m}};
    }
    QHash<QString, int> ids;
    const auto idsOf = [&ids, prefix](const QStringList &list, int count) {
        QList<int> out;
        out.reserve(count);
        for (int i = 0; i < count; ++i) {
            const QString &s = list.at(prefix + i);
            out << *ids.tryEmplace(s, int(ids.size())).iterator;
        }
        return out;
    };
    const QList<int> x = idsOf(a, n);
    const QList<int> y = idsOf(b, m);

    const int limit = std::min(n + m, 400);
    QList<QList<int>> trace; // per step d: the furthest x on diagonals -d..d
    QList<int> v(2 * limit + 3, 0);
    const int mid = limit + 1;
    int steps = -1;
    for (int d = 0; d <= limit && steps < 0; ++d) {
        trace << v;
        for (int k = -d; k <= d; k += 2) {
            int i = (k == -d || (k != d && v.at(mid + k - 1) < v.at(mid + k + 1))) ? v.at(mid + k + 1) : v.at(mid + k - 1) + 1;
            int j = i - k;
            while (i < n && j < m && i >= 0 && j >= 0 && x.at(i) == y.at(j)) {
                ++i;
                ++j;
            }
            v[mid + k] = i;
            if (i >= n && j >= m) {
                steps = d;
                break;
            }
        }
    }
    if (steps < 0) {
        return {{prefix, n, prefix, m}};
    }
    QList<bool> keptOld(n, false);
    QList<bool> keptNew(m, false);
    int i = n;
    int j = m;
    for (int d = steps; d > 0; --d) {
        const QList<int> &w = trace.at(d);
        const int k = i - j;
        const int from = (k == -d || (k != d && w.at(mid + k - 1) < w.at(mid + k + 1))) ? k + 1 : k - 1;
        const int fromI = w.at(mid + from);
        const int fromJ = fromI - from;
        while (i > fromI && j > fromJ && i > 0 && j > 0 && x.at(i - 1) == y.at(j - 1)) {
            --i;
            --j;
            keptOld[i] = true;
            keptNew[j] = true;
        }
        i = fromI;
        j = fromJ;
    }
    while (i > 0 && j > 0) {
        --i;
        --j;
        keptOld[i] = true;
        keptNew[j] = true;
    }
    QList<Hunk> out;
    i = 0;
    j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && keptOld.at(i) && keptNew.at(j)) {
            ++i;
            ++j;
            continue;
        }
        const int i0 = i;
        const int j0 = j;
        while (i < n && !keptOld.at(i)) {
            ++i;
        }
        while (j < m && !keptNew.at(j)) {
            ++j;
        }
        out.append({prefix + i0, i - i0, prefix + j0, j - j0});
    }
    return out;
}

/// @p md without its review markers' ids: what differs when Google merged suggestions.
QString withoutIds(QString md)
{
    static const QRegularExpression ids(QStringLiteral("\\{#[A-Za-z0-9_-]+\\}"));
    return md.remove(ids);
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
                    m_model->own(fresh);
                }
                return;
            }
            qDeleteAll(fresh);
        }
    }

    compare(root, first, parsed && !markdown.isEmpty() ? TreeItem::fromParsed(parsed, root->doc()) : TreeItem::fromMarkdown(markdown, root->doc()));
    for (const Part &part : std::as_const(m_parts)) {
        m_model->own(part.newBlocks);
    }
}

/// The parts that make @p parent's rows from @p first on read as @p fresh (taken over here).
void ReplaceBlocksCommand::compare(TreeItem *parent, int first, const QList<TreeItem *> &fresh)
{
    const QStringList oldMd = childrenMarkdown(parent, first);
    QStringList newMd;
    for (TreeItem *b : fresh) {
        newMd << itemMarkdown(b);
    }
    QList<bool> used(fresh.size(), false);
    // Last first: the rows of the ones still to come stay right.
    const QList<Hunk> hunks = hunksOf(oldMd, newMd);
    for (auto h = hunks.crbegin(); h != hunks.crend(); ++h) {
        QList<TreeItem *> oldBlocks;
        for (int i = 0; i < h->oldCount; ++i) {
            oldBlocks << parent->child(first + h->oldAt + i);
        }
        for (int i = 0; i < h->newCount; ++i) {
            used[h->newAt + i] = true;
        }
        addHunk(parent, first + h->oldAt, oldBlocks, fresh.mid(h->newAt, h->newCount));
    }
    for (int i = 0; i < fresh.size(); ++i) {
        if (!used.at(i)) {
            delete fresh.at(i);
        }
    }
}

void ReplaceBlocksCommand::addHunk(TreeItem *parent, int row, QList<TreeItem *> oldBlocks, QList<TreeItem *> newBlocks)
{
    if (oldBlocks.isEmpty() && newBlocks.isEmpty()) {
        return;
    }
    // The review data line changed too (as after most syncs): a part of its own,
    // so what is left may be one list.
    if (oldBlocks.size() > 1 && newBlocks.size() > 1 && !oldBlocks.last()->reviewMarkdown().isNull() && !newBlocks.last()->reviewMarkdown().isNull()) {
        m_parts.append({parent, row + int(oldBlocks.size()) - 1, {oldBlocks.takeLast()}, {newBlocks.takeLast()}});
    }
    // The block being edited: only its text, so that it stays (and the typing goes on).
    int focused = -1;
    for (TreeItem *b = m_model->focusedBlock(); b && focused < 0; b = b->parent()) {
        focused = int(oldBlocks.indexOf(b));
    }
    if (focused >= 0) {
        int same = oldBlocks.size() == newBlocks.size() ? focused : -1;
        if (same < 0) {
            const QString wanted = withoutIds(childrenMarkdown(parent, row + focused, 1).value(0));
            for (int i = 0; i < newBlocks.size() && same < 0; ++i) {
                same = withoutIds(itemMarkdown(newBlocks.at(i))) == wanted ? i : -1;
            }
        }
        if (same >= 0) {
            const QList<Part> below = std::exchange(m_parts, {});
            const bool stays = addText(oldBlocks.at(focused), newBlocks.at(same)) || addListItems(oldBlocks.at(focused), newBlocks.at(same));
            const QList<Part> own = std::exchange(m_parts, below);
            if (stays) {
                addHunk(parent, row + focused + 1, oldBlocks.mid(focused + 1), newBlocks.mid(same + 1));
                m_parts += own;
                addHunk(parent, row, oldBlocks.mid(0, focused), newBlocks.mid(0, same));
                delete newBlocks.at(same);
                return;
            }
        }
    } else if (oldBlocks.size() == 1 && newBlocks.size() == 1 && addListItems(oldBlocks.first(), newBlocks.first())) {
        delete newBlocks.first();
        return;
    }
    m_parts.append({parent, row, oldBlocks, newBlocks});
}

/// One list (a long list, an item edited in the Doc), callout or toggle changed: only its items
/// that changed, so the others (and the one being typed in) stay.
bool ReplaceBlocksCommand::addListItems(TreeItem *list, TreeItem *freshList)
{
    const auto callout = list->itemAs<Callouts::Item>();
    if (callout) {
        const auto fresh = freshList->itemAs<Callouts::Item>();
        if (!fresh || fresh->word != callout->word || fresh->fold != callout->fold || fresh->titled != callout->titled) {
            return false;
        }
    } else if (list->type() != MDOptions::ElementType::List || freshList->type() != MDOptions::ElementType::List) {
        return false;
    }
    const QStringList oldItems = childrenMarkdown(list, 0);
    QStringList newItems;
    for (TreeItem *item : freshList->children()) {
        newItems << itemMarkdown(item);
    }
    const QList<Hunk> hunks = hunksOf(oldItems, newItems);
    if (hunks.isEmpty() || (hunks.size() == 1 && hunks.first().oldCount == oldItems.size() && hunks.first().newCount == newItems.size() && oldItems.size() != newItems.size())) {
        return false; // no item stays
    }
    // Only when the kept items and the new ones make exactly the new list
    // (not when, say, it went from tight to loose).
    bool same = false;
    list->withUnparsedApplied([&]() {
        QSharedPointer<MD::Block> merged;
        if (const auto kept = list->itemAs<MD::List>()) {
            auto same = QSharedPointer<MD::List>::create();
            same->setLooseness(kept->looseness()); // the list stays
            merged = same;
        } else {
            merged = QSharedPointer<Callouts::Item>::create(callout->word, callout->fold, callout->titled);
        }
        const auto block = list->itemAs<MD::Block>();
        const bool mirrored = block && block->items().size() == list->childCount();
        int old = 0;
        const auto keep = [&](int until) {
            for (; old < until; ++old) {
                merged->appendItem(mirrored ? block->items().at(old) : list->child(old)->item());
            }
        };
        for (const Hunk &h : hunks) {
            keep(h.oldAt);
            for (int i = 0; i < h.newCount; ++i) {
                merged->appendItem(freshList->child(h.newAt + i)->item());
            }
            old += h.oldCount;
        }
        keep(int(oldItems.size()));
        same = write(merged) == write(freshList->item());
    });
    if (!same) {
        return false;
    }
    const QList<TreeItem *> items = freshList->takeChildren(0, freshList->childCount());
    for (TreeItem *item : items) {
        item->setParent(nullptr); // not freshList's any more
    }
    compare(list, 0, items);
    return true;
}

/// In the block being edited (@p oldBlock, or inside it) the text alone differs from @p newBlock.
bool ReplaceBlocksCommand::addText(TreeItem *oldBlock, TreeItem *newBlock)
{
    TreeItem *focused = m_model->focusedBlock();
    QList<int> path;
    for (TreeItem *b = focused; b && b != oldBlock; b = b->parent()) {
        path.prepend(b->row());
    }
    TreeItem *counterpart = newBlock;
    TreeItem *b = oldBlock;
    for (const int at : std::as_const(path)) {
        if (counterpart->type() != b->type() || at >= counterpart->childCount()) {
            return false;
        }
        counterpart = counterpart->child(at);
        b = b->child(at);
    }
    if (counterpart->type() != focused->type() || !focused->parent()
        || (focused->type() != MDOptions::ElementType::Paragraph && focused->type() != MDOptions::ElementType::Heading)) {
        return false;
    }
    const QVariant text = counterpart->data().value(QStringLiteral("md"));
    if (!text.isValid()) {
        return false;
    }
    // With that text, the block has to read exactly as the new one.
    const QString before = focused->swapUnparsedMarkdown(text.toString());
    const bool same = childrenMarkdown(oldBlock->parent(), oldBlock->row(), 1).value(0) == itemMarkdown(newBlock);
    focused->swapUnparsedMarkdown(before);
    if (!same) {
        return false;
    }
    Part part;
    part.text = focused;
    part.oldText = before;
    part.newText = text.toString();
    m_parts.append(part);
    return true;
}

void ReplaceBlocksCommand::setBlockText(TreeItem *block, const QString &text)
{
    m_model->setItemMD(block, text);
    if (m_model->focusedBlock() != block) {
        m_model->requestFocus(block); // undone later: leaving it parses the text again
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
        if (part.text) {
            setBlockText(part.text, part.newText);
            continue;
        }
        if (!part.oldBlocks.isEmpty()) {
            m_model->takeItems(part.parent, part.row, part.oldBlocks.size());
        }
        if (!part.newBlocks.isEmpty()) {
            m_model->setFoldsFromElsewhere(true);
            m_model->insertItems(part.parent, part.row, part.newBlocks);
            m_model->setFoldsFromElsewhere(false);
        }
    }
    m_model->refreshReview();
}

void ReplaceBlocksCommand::undo()
{
    for (auto it = m_parts.crbegin(); it != m_parts.crend(); ++it) {
        if (it->text) {
            setBlockText(it->text, it->oldText);
            continue;
        }
        if (!it->newBlocks.isEmpty()) {
            m_model->takeItems(it->parent, it->row, it->newBlocks.size());
        }
        if (!it->oldBlocks.isEmpty()) {
            m_model->insertItems(it->parent, it->row, it->oldBlocks);
        }
    }
    m_model->refreshReview();
}
