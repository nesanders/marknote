// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QList>
#include <QString>

#include <optional>
#include <utility>

/// Coloured and highlighted text (docs/colors.md): <span style="color:red">…</span> and
/// <span style="background-color:yellow">…</span>, with the colours of a small palette
/// only. A span is on one line, as the review markers are. A port of web/src/colors.js,
/// checked against the same cases (src/autotests/data/colors.json).
namespace Colors
{
/// The palette's names, in its order: "gray", "brown" …
QStringList names();
/// The colour of the palette a CSS colour is shown as; empty: none.
QString nameOf(const QString &css);
/// What is written in the note for a colour of the palette, as text or as highlight.
QString cssOf(const QString &name, bool highlight = false);
/// The shade ("#rrggbb") a colour of the palette is shown in.
QString shade(const QString &name, bool highlight, bool dark);

struct Tag {
    int length = 0; ///< 0: there is none
    QString color; ///< as written; empty: none
    QString back;
};
/// The opening tag of a span with colours of the palette at @p i.
Tag tagAt(const QString &s, int i);

struct Span {
    int start = 0; ///< with its tags
    int from = 0; ///< its text
    int to = 0;
    int end = 0;
    QString color; ///< as written; empty: none
    QString back;
};
/// All coloured spans of a text, as they begin.
QList<Span> spans(const QString &text);
/// Forgets the texts looked at last (an encrypted notebook was locked).
void forget();
/// The text without the tags of its colours.
QString withoutColors(const QString &text);
/// The text without the coloured spans that have nothing in them (anymore).
QString withoutEmpty(QString text);
/// [from, to) in parts that have no half of a coloured span in them, nor blanks at their
/// ends: for marks that go around a text ("**").
QList<std::pair<int, int>> parts(const QString &text, int from, int to);

struct Place {
    int from = 0;
    int to = 0;
    int start = 0; ///< of its paragraph
    int end = 0;
};
/// Where text is (code, dividers … are none): a line or a cell of a table each.
QList<Place> places(const QString &text);

struct Node {
    enum Kind { Bold, Italic, Strike, Link, Review, Code, Whole } kind = Whole; ///< Whole: one thing (a formula, an address, a tag …)
    int from = 0;
    int a = 0; ///< the text in the marks
    int b = 0;
    int to = 0;
};
/// The marks in a paragraph (from @p from to @p to), outer ones first.
QList<Node> inlineNodes(const QString &text, int from, int to);

/// A name of the palette, or empty for no colour; without a value: not all the same
/// (colorsOf), or left as it is (paint).
struct Look {
    std::optional<QString> color;
    std::optional<QString> back;
};
/// The colours of the text from @p from to @p to, or of the word at the caret.
Look colorsOf(const QString &text, int from, int to);

struct Painted {
    QString text;
    int from = 0; ///< where the same text (or the caret) is now
    int to = 0;
};
/// Colours the text from @p from to @p to, or the word at the caret. Each line has spans of
/// its own, as many as it takes to be in and around what else is in it as Markdown needs.
Painted paint(const QString &text, int from, int to, const Look &how);

/// The HTML of a block with its coloured spans in the shades of a light or dark theme.
QString renderHtml(const QString &html, bool dark);
}
