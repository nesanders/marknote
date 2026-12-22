// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

/// Reads a Google Docs document (documents.get with includeTabsContent,
/// SUGGESTIONS_INLINE and COMMENTS_VIEW_MODE_INCLUDED). A port of
/// web/src/gdocs/docmodel.js.
namespace GDocs
{
struct DocPara {
    int start = 0;
    int end = 0;
    QJsonObject style;
    QJsonObject bullet; ///< empty: not in a list
    int startIndex = 0;
    int endIndex = 0;
};

struct DocPost {
    QString id;
    QString author;
    bool me = false;
    QString time;
    QString text;
    QString action;
    bool deleted = false;
};

struct DocComment {
    QString id;
    QString status; ///< open or resolved
    QString quote;
    QList<QPair<int, int>> ranges; ///< character ranges [start, end)
    QList<DocPost> posts;
};

struct DocThread {
    QString status = QStringLiteral("OPEN");
    QString author;
    QString time;
};

struct Doc {
    QString text;
    QList<int> idx; ///< document index of each character
    QList<QStringList> ins;
    QList<QStringList> del;
    QList<DocPara> paras;
    QString committed;
    QList<int> cAt;
    QList<DocComment> comments;
    QHash<QString, DocThread> threads;
    QString revisionId;
    QString title;
    int endIndex = 1;
    QSet<int> hidden; ///< characters left out of `committed`: what a note cannot hold, and blank lines only the Doc has (withoutBlankLines)
};

/// documents.get query parameters.
QList<QPair<QString, QString>> getParams();
/// The character of a picture that the note has too, by its object id (null: not one of them).
using CharOf = std::function<QChar(const QString &)>;
/// Everything else that is not text (other people's pictures, people, dates, …) is left out of
/// `committed`: a note cannot hold it, so it stays in the Doc.
Doc readDoc(const QJsonObject &json, const CharOf &charOf = {});

/// The Doc without the blank lines only it has: a note has no blank paragraphs, so they are
/// left out of `committed` (and of what the sync compares) and stay in the Doc. A blank
/// paragraph that was in @p base (an empty list item, say) is not left out: the note removed it.
Doc withoutBlankLines(const Doc &doc, const QString &noteText, const QString &base);

struct DocInsertion {
    int pos = 0; ///< committed position
    QString text;
    QStringList after; ///< the suggestions with text before it at that place (or just above a break)
};

struct DocSuggestion {
    QString id;
    QList<DocInsertion> inserts;
    QList<QPair<int, int>> deletes; ///< committed [from, to)
};
/// The suggestions in a document, in order of appearance.
QList<DocSuggestion> suggestionsOf(const Doc &doc);
/// The document index where committed character k starts (k = length: the end).
int docIndexOf(const Doc &doc, int k);
}
