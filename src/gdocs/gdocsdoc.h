// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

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
};

/// documents.get query parameters.
QList<QPair<QString, QString>> getParams();
Doc readDoc(const QJsonObject &json);

struct DocSuggestion {
    QString id;
    QList<QPair<int, QString>> inserts; ///< {committed pos, text}
    QList<QPair<int, int>> deletes; ///< committed [from, to)
};
/// The suggestions in a document, in order of appearance.
QList<DocSuggestion> suggestionsOf(const Doc &doc);
/// The document index where committed character k starts (k = length: the end).
int docIndexOf(const Doc &doc, int k);
}
