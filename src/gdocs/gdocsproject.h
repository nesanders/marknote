// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>

/// The Google Doc a note becomes (docs/gdocs.md): its text, one Doc paragraph
/// per Markdown block, with where each character came from in the note. A port
/// of web/src/gdocs/project.js.
namespace GDocs
{
inline constexpr QChar LineBreak = QChar(0x000B);

struct Style {
    bool bold = false;
    bool italic = false;
    bool strike = false;
    bool code = false;
    QString link;
    bool any() const
    {
        return bold || italic || strike || code || !link.isEmpty();
    }
};

struct Span {
    int start = 0;
    int end = 0;
    Style style;
};

struct Para {
    int start = 0; ///< in the projected text
    int end = 0; ///< after its "\n"
    QString kind; ///< normal, heading, list, quote, code, raw
    int level = 0; ///< heading level, or list nesting
    QString list; ///< bullet, number, check (lists)
    QString prefix; ///< Markdown that starts a new paragraph after this one
    bool code = false;
    bool suggested = false; ///< suggested insertions as a whole: the break before it belongs to the first of them
    QString cont; ///< Markdown that starts a further line of it, when not as its kind says (in a callout)
    bool inCallout = false; ///< in a callout or toggle (docs/callouts.md)
};

struct Anchor {
    QString id;
    int start = 0;
    int end = 0;
};

/// Syntax to delete when all of its text [start, end) is deleted.
struct Wrapper {
    int start = 0;
    int end = 0;
    QList<QPair<int, int>> md;
};

struct Sugg {
    QString type; ///< empty, insert or delete
    QString id;
};

struct Image {
    QString src; ///< as written
    QString alt;
    QString title; ///< as written, a caption (docs/images.md)
    bool row = false; ///< in a row of a table
};

struct Projection {
    QString text; ///< suggested insertions included; ends with "\n"
    QList<int> md0; ///< an insertion before character i goes at md0[i]
    QList<int> md1; ///< deleting i deletes [md0[i], md1[i])
    QList<Sugg> sugg;
    QList<Para> paras;
    QList<Span> spans;
    QList<Anchor> anchors;
    QList<Wrapper> wrappers;
    QList<Image> images;
};

struct Committed {
    QString text;
    QList<int> at; ///< projection index of committed character k
};

/// The destination of an image in the note → the character it is in the text (empty: nothing).
using PictureChars = QHash<QString, QString>;

/// @p pictures: images not in it are their alt text.
Projection project(const QString &body, const PictureChars &pictures = {});
Committed committed(const Projection &p);
}
