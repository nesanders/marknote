// SPDX-FileCopyrightText: 2017 The Qt Company Ltd.
// SPDX-FileCopyrightText: 2015-2024 Laurent Montel <montel@kde.org>
// SPDX-FileCopyrightText: 2024 Carl Schwan <carl@carlschwan.eu>
// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>
// SPDX-License-Identifier: BSD-3-Clause AND LGPL-2.0-or-later

#include "rich_documenthandler.h"
#include "asyncdocbuilder/asyncdocbuilder.h"
#include "mdtreemodel/treeitem.h"
#include "reviewblock.h"
#include "commands/commandmanager.h"
#include "crypto/vaults.h"
#include "notemetadata/frontmatter.h"
#include "sync/textmerge.h"

#include <KLocalizedString>

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

RichDocumentHandler::RichDocumentHandler(QObject *parent)
    : DocumentHandler(parent)
    , m_mdTreeModel(nullptr)
    , m_popupVisible(false)
{
    m_document = nullptr;
    m_textArea = nullptr;
    m_cursorPosition = -1;
    m_selectionStart = 0;
    m_selectionEnd = 0;
}

QString RichDocumentHandler::currentEmojicode() const
{
    return m_currentEmojicode;
}

void RichDocumentHandler::setCurrentEmojicode(const QString &text)
{
    if (m_currentEmojicode != text) {
        m_currentEmojicode = text;
        Q_EMIT currentEmojicodeChanged();
    }
}

bool RichDocumentHandler::popupVisible() const
{
    return m_popupVisible;
}

void RichDocumentHandler::setPopupVisible(bool status)
{
    if (m_popupVisible != status) {
        m_popupVisible = status;
        Q_EMIT popupVisibleChanged();
    }
}

void RichDocumentHandler::checkForShortcode(const QString &text, int cursorPosition)
{
    const QString left_text = text.left(cursorPosition);
    if (left_text.isEmpty()) {
        setPopupVisible(false);
        return;
    }
    int colon_posn = -1;

    for (int i = left_text.length() - 1; i >= 0; i--) {
        static const QRegularExpression regex(QStringLiteral("^[\\w:-]$"), QRegularExpression::UseUnicodePropertiesOption);
        QRegularExpressionMatch match = regex.match(left_text[i]);

        if (!match.hasMatch()) {
            break;
        }
        if (left_text[i] == u':') {
            colon_posn = i;
            break;
        }
    }

    if (colon_posn == -1) {
        setPopupVisible(false);
        return;
    }

    QString shortcode = left_text.right(left_text.length() - colon_posn - 1);
    if (shortcode.isEmpty()) {
        setPopupVisible(false);
        return;
    }
    setCurrentEmojicode(shortcode);
    setPopupVisible(true);
}

void RichDocumentHandler::load(const QUrl &fileUrl)
{
    clearSearch();

    if (fileUrl == m_fileUrl)
        return;

    if (!QFile::exists(fileUrl.toLocalFile()))
        return;

    m_fileUrl = fileUrl;
    Q_EMIT fileUrlChanged();

    if (m_models.contains(fileUrl)) {
        m_mdTreeModel = m_models.value(fileUrl);
        Q_EMIT treeModelChanged();
    } else {
        m_mdTreeModel = new MDTreeModel(this);
        m_models.insert(fileUrl, m_mdTreeModel);
        m_pendingLoads.insert(fileUrl);
        Q_EMIT treeModelChanged();

        AsyncDocBuilder *builder = new AsyncDocBuilder(this);
        builder->loadDocument(fileUrl.toLocalFile());

        connect(
            builder,
            &AsyncDocBuilder::documentReady,
            this,
            [this, fileUrl](const AsyncDocBuilder::DocPointer &doc) {
                if (MDTreeModel *model = m_models.value(fileUrl)) {
                    model->setDocument(doc);
                    m_savedMarkdown.insert(fileUrl, model->toMarkdown());
                }
                m_pendingLoads.remove(fileUrl);
            },
            Qt::SingleShotConnection);
    }
}

void RichDocumentHandler::saveAs(const QUrl &fileUrl)
{
    const QUrl targetUrl = fileUrl.isEmpty() ? m_fileUrl : fileUrl;

    // The placeholder model is empty until the parse finishes. Saving it would wipe the file.
    if (m_pendingLoads.contains(targetUrl))
        return;

    MDTreeModel *treeModelToSave = m_models.value(targetUrl);

    if (treeModelToSave && !targetUrl.isEmpty()) {
        // The serializer may reformat a note. Leave a note alone until it changes.
        const QString markdown = treeModelToSave->toMarkdown();
            if (m_savedMarkdown.contains(targetUrl) && m_savedMarkdown.value(targetUrl) == markdown)
            return;

        if (treeModelToSave->saveToFile(targetUrl)) {
            m_savedMarkdown.insert(targetUrl, markdown);
            if (targetUrl != m_fileUrl) {
                m_fileUrl = targetUrl;
                Q_EMIT fileUrlChanged();
            }
            return;
        }
    }
}

void RichDocumentHandler::updateFileUrl(const QUrl &newUrl)
{
    if (m_fileUrl == newUrl || newUrl.isEmpty()) {
        return;
    }

    if (m_models.contains(m_fileUrl)) {
        MDTreeModel *model = m_models.take(m_fileUrl);
        m_models.insert(newUrl, model);
    } else if (m_mdTreeModel) {
        m_models.insert(newUrl, m_mdTreeModel);
    }

    m_fileUrl = newUrl;
    Q_EMIT fileUrlChanged();
}

MDTreeModel *RichDocumentHandler::treeModel() const
{
    return m_mdTreeModel;
}

int RichDocumentHandler::searchMatchCount() const
{
    return m_richSearchMatches.size();
}

int RichDocumentHandler::searchCurrentMatch() const
{
    return m_richSearchCurrentMatch;
}

TreeItem *RichDocumentHandler::searchMatchedBlock() const
{
    if (m_richSearchCurrentMatch >= 0 && m_richSearchCurrentMatch < m_richSearchMatches.size()) {
        return m_richSearchMatches.at(m_richSearchCurrentMatch).block;
    }
    return nullptr;
}

void RichDocumentHandler::collectMatches(TreeItem *item, int topLevelIndex, const QString &searchTerm, QList<RichSearchMatch> &matches)
{
    if (!item) {
        return;
    }

    const MDOptions::ElementType type = item->type();
    // Matches in the text people see (marker and Markdown syntax left out), as Markdown ranges.
    const auto find = [&](const QString &md, bool visible, int row, int col) {
        if (md.isEmpty()) {
            return;
        }
        const Review::Visible v = visible ? Review::visibleText(md) : Review::Visible{md, {}};
        qsizetype pos = 0;
        int n = 0;
        while ((pos = v.text.indexOf(searchTerm, pos, Qt::CaseInsensitive)) != -1) {
            const qsizetype last = pos + searchTerm.length() - 1;
            const int from = visible ? v.map.at(pos) : int(pos);
            const int to = visible ? v.map.at(last) + 1 : int(last + 1);
            matches.append(RichSearchMatch{item, topLevelIndex, from, to - from, row, col, n++});
            pos += searchTerm.length();
        }
    };

    if (type == MDOptions::ElementType::Paragraph || type == MDOptions::ElementType::Heading) {
        find(item->data().value(u"md"_s).toString(), true, -1, -1);
    } else if (type == MDOptions::ElementType::Code) {
        find(item->data().value(u"text"_s).toString(), false, -1, -1);
    } else if (type == MDOptions::ElementType::Table) {
        const QVariantMap map = item->data();
        if (map.contains(u"mdData"_s)) {
            const QList<QVariantList> mdData = map[u"mdData"_s].value<QList<QVariantList>>();
            for (int r = 0; r < mdData.size(); ++r) {
                for (int c = 0; c < mdData[r].size(); ++c) {
                    find(mdData[r][c].toString(), true, r, c);
                }
            }
        }
    }

    const int count = item->childCount();
    for (int i = 0; i < count; ++i) {
        collectMatches(item->child(i), topLevelIndex, searchTerm, matches);
    }
}

void RichDocumentHandler::updateCurrentMatchNavigation()
{
    TreeItem *matchedBlock = searchMatchedBlock();
    if (m_mdTreeModel) {
        QVariantMap match;
        if (matchedBlock) {
            const RichSearchMatch &m = m_richSearchMatches.at(m_richSearchCurrentMatch);
            match = {{u"term"_s, m_richSearchTerm},
                     {u"occurrence"_s, m.occurrence},
                     {u"mdStart"_s, m.startPos},
                     {u"mdEnd"_s, m.startPos + m.length},
                     {u"row"_s, m.tableRow},
                     {u"column"_s, m.tableCol}};
        }
        m_mdTreeModel->setSearchMatch(matchedBlock, match);
    }
    if (m_richSearchCurrentMatch >= 0 && m_richSearchCurrentMatch < m_richSearchMatches.size()) {
        const int topLevel = m_richSearchMatches.at(m_richSearchCurrentMatch).topLevelBlockIndex;
        Q_EMIT requestScrollToBlock(topLevel);
    }
}

int RichDocumentHandler::findText(const QString &searchTerm)
{
    m_richSearchMatches.clear();
    m_richSearchCurrentMatch = -1;

    const QString cleanTerm = searchTerm.trimmed();
    m_richSearchTerm = cleanTerm;
    if (cleanTerm.isEmpty() || !m_mdTreeModel || !m_mdTreeModel->rootItem()) {
        if (m_mdTreeModel) {
            m_mdTreeModel->setSearchMatchedBlock(nullptr);
        }
        Q_EMIT searchMatchCountChanged();
        Q_EMIT searchCurrentMatchChanged();
        return 0;
    }

    TreeItem *root = m_mdTreeModel->rootItem();
    const int topLevelCount = root->childCount();
    for (int i = 0; i < topLevelCount; ++i) {
        collectMatches(root->child(i), i, cleanTerm, m_richSearchMatches);
    }

    if (!m_richSearchMatches.isEmpty()) {
        m_richSearchCurrentMatch = 0;
    }

    updateCurrentMatchNavigation();

    Q_EMIT searchMatchCountChanged();
    Q_EMIT searchCurrentMatchChanged();

    return m_richSearchMatches.size();
}

void RichDocumentHandler::findNext()
{
    if (m_richSearchMatches.isEmpty()) {
        return;
    }

    m_richSearchCurrentMatch = (m_richSearchCurrentMatch + 1) % m_richSearchMatches.size();
    updateCurrentMatchNavigation();
    Q_EMIT searchCurrentMatchChanged();
}

void RichDocumentHandler::findPrevious()
{
    if (m_richSearchMatches.isEmpty()) {
        return;
    }

    m_richSearchCurrentMatch = (m_richSearchCurrentMatch - 1 + m_richSearchMatches.size()) % m_richSearchMatches.size();
    updateCurrentMatchNavigation();
    Q_EMIT searchCurrentMatchChanged();
}

void RichDocumentHandler::replaceCurrent(const QString &replaceText)
{
    if (m_richSearchCurrentMatch < 0 || m_richSearchCurrentMatch >= m_richSearchMatches.size()) {
        return;
    }
    const int current = m_richSearchCurrentMatch;
    const RichSearchMatch m = m_richSearchMatches.at(current);
    const MDOptions::ElementType type = m.block->type();
    if (type == MDOptions::ElementType::Paragraph || type == MDOptions::ElementType::Heading) {
        Q_EMIT replaceRequested(m.block, m.block->data().value(u"md"_s).toString(), {m.startPos, m.startPos + m.length}, replaceText);
    }
    findText(m_richSearchTerm);
    if (!m_richSearchMatches.isEmpty()) {
        // On to the match after the one replaced (or the same index, the next one now).
        m_richSearchCurrentMatch = std::min<int>(current + (type == MDOptions::ElementType::Paragraph || type == MDOptions::ElementType::Heading ? 0 : 1),
                                                 m_richSearchMatches.size() - 1);
        updateCurrentMatchNavigation();
        Q_EMIT searchCurrentMatchChanged();
    }
}

int RichDocumentHandler::replaceAll(const QString &replaceText)
{
    int replaced = 0;
    // One edit per block, with all its matches.
    QList<TreeItem *> blocks;
    QHash<TreeItem *, QList<int>> ranges;
    for (const RichSearchMatch &m : std::as_const(m_richSearchMatches)) {
        const MDOptions::ElementType type = m.block->type();
        if (type != MDOptions::ElementType::Paragraph && type != MDOptions::ElementType::Heading) {
            continue;
        }
        if (!ranges.contains(m.block)) {
            blocks << m.block;
        }
        ranges[m.block] << m.startPos << m.startPos + m.length;
        ++replaced;
    }
    for (TreeItem *b : std::as_const(blocks)) {
        Q_EMIT replaceRequested(b, b->data().value(u"md"_s).toString(), ranges.value(b), replaceText);
    }
    findText(m_richSearchTerm);
    return replaced;
}

void RichDocumentHandler::clearSearch()
{
    m_richSearchTerm.clear();
    m_richSearchMatches.clear();
    m_richSearchCurrentMatch = -1;
    if (m_mdTreeModel) {
        m_mdTreeModel->setSearchMatchedBlock(nullptr);
    }
    Q_EMIT searchMatchCountChanged();
    Q_EMIT searchCurrentMatchChanged();
}

#include "moc_rich_documenthandler.cpp"

QList<QUrl> RichDocumentHandler::heldFiles() const
{
    QList<QUrl> urls = m_models.keys();
    for (auto it = m_savedMarkdown.cbegin(); it != m_savedMarkdown.cend(); ++it) {
        if (!urls.contains(it.key())) {
            urls << it.key();
        }
    }
    if (!m_fileUrl.isEmpty() && !urls.contains(m_fileUrl)) {
        urls << m_fileUrl;
    }
    return urls;
}

CommandManager *RichDocumentHandler::commandManager() const
{
    return m_commands;
}

void RichDocumentHandler::setCommandManager(CommandManager *manager)
{
    if (m_commands != manager) {
        m_commands = manager;
        Q_EMIT commandManagerChanged();
    }
}

bool RichDocumentHandler::mergeUnsaved()
{
    if (m_fileUrl.isEmpty() || !m_mdTreeModel || m_pendingLoads.contains(m_fileUrl) || !m_savedMarkdown.contains(m_fileUrl)
        || m_models.value(m_fileUrl) != m_mdTreeModel) {
        return false;
    }
    const QString base = m_savedMarkdown.value(m_fileUrl);
    const QString ours = m_mdTreeModel->toMarkdown();
    if (ours == base) {
        return false; // nothing unsaved: show the file as it is now
    }
    const QString path = m_fileUrl.toLocalFile();
    QString disk;
    if (NoteIO::read(path, &disk) != NoteIO::Status::Ok) {
        return false; // locked or gone
    }
    const QString theirs = FrontMatter::split(disk).body;
    if (theirs == base) {
        return true; // the text on disk did not change: keep editing
    }
    const TextMerge::Result merged = TextMerge::mergeNote(base, ours, theirs);
    if (merged.clean && m_commands && m_commands->model() == m_mdTreeModel) {
        const auto applied = m_commands->replaceNote(ours, merged.text, i18nc("@action undo", "Changes from Another Device"));
        if (applied == CommandManager::ReplaceResult::Applied) {
            m_savedMarkdown.insert(m_fileUrl, theirs); // what the file holds; the next save writes the merge
            Q_EMIT externalChangesMerged({});
            return true;
        }
    }
    // Overlapping edits: ours stay here, the version on disk becomes a separate note.
    const QString copy = keepDiskVersionAsCopy(path, disk);
    m_savedMarkdown.remove(m_fileUrl);
    saveAs(m_fileUrl);
    Q_EMIT externalChangesMerged(copy);
    return true;
}

void RichDocumentHandler::reloadFiles(const QList<QUrl> &fileUrls)
{
    // Drop cached parses of changed files so the next open reads the new text.
    bool current = false;
    for (const QUrl &url : fileUrls) {
        if (url == m_fileUrl && fileUrls.contains(m_fileUrl) && mergeUnsaved()) {
            continue; // edits not saved yet: merged with the file, not dropped
        }
        if (url == m_fileUrl) {
            current = true;
        }
        if (MDTreeModel *model = m_models.take(url)) {
            if (model != m_mdTreeModel) {
                model->deleteLater();
            }
        }
        m_savedMarkdown.remove(url);
        m_pendingLoads.remove(url);
    }
    if (current) {
        MDTreeModel *old = m_mdTreeModel;
        const QUrl url = m_fileUrl;
        m_fileUrl.clear();
        load(url);
        if (old && old != m_mdTreeModel) {
            old->deleteLater();
        }
    }
}
