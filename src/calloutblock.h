// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <md4qt/doc.h>
#include <optional>

/**
 * Callouts ("> [!NOTE]") and toggles ("> [!toggle]- Title"): quotes whose first
 * line says what they are (docs/callouts.md). The web app reads them the same
 * way (web/src/callouts.js; cases in src/autotests/data/callouts.json).
 */
namespace Callouts
{
struct Marker {
    QString word; ///< as written: "NOTE", "toggle"
    QString kind; ///< note, tip, important, warning, caution or toggle
    QString fold; ///< "-" (starts folded), "+" (can be folded) or empty
    QString title;
    int titleAt = 0; ///< where the title is in the text

    bool isToggle() const;
    bool foldable() const;
    /// Has a title, empty or not (one that can be folded needs something to see).
    bool titled() const;
    bool startsFolded() const;
};

/// What a word stands for ("hint": tip; one that is not known: note).
QString kindOf(const QString &word);
/// "Note" for "note": what a callout is called, and its title when it can be folded and has none.
QString nameOf(const QString &kind);

/// Reads the text of a quote's first line, without its quote mark.
std::optional<Marker> parseMarker(const QString &text);

struct Found : Marker {
    int line = 0;
    int end = 0; ///< after its last line
    int depth = 0; ///< of quotes
    int at = 0; ///< where the marker is in the line
};
/// The callouts and toggles in some Markdown, by line, code left out; outer ones first.
QList<Found> find(const QString &body);

/// What those that can be folded are remembered by (empty for others): the type, the title and the number among the same ones.
class Keys
{
public:
    QString next(const QString &kind, const QString &title);

private:
    QHash<QString, int> m_seen;
};
/// FNV-1a over UTF-16 code units, as 8 hex digits.
QString hash(const QString &text);

/// A callout or toggle in the document: a quote that writes its marker line.
/// When it is titled(), its first item is the title.
class Item : public MD::Block
{
public:
    Item(const QString &word, const QString &fold, bool titled);

    static constexpr MD::ItemType Type = static_cast<MD::ItemType>(static_cast<int>(MD::ItemType::UserDefined) + 1);

    MD::ItemType type() const override;
    MD::Item::SharedPointer clone(MD::Document *doc = nullptr) const override;
    void write(QTextStream &stream, MD::SerialiseHelper *helper) const override;
    void writeStartOfLine(QTextStream &stream) const override;

    const QString word;
    const QString kind;
    const QString fold;
    /// Its first item is its title.
    const bool titled;
    bool foldable() const;
};

/// Makes the quotes of @p doc (parsed from @p markdown) that are callouts or toggles into Items.
void group(const QSharedPointer<MD::Document> &doc, const QString &markdown);

/// A title as an item: a paragraph or a heading, whatever it looks like ("1. First" is no list here).
QSharedPointer<MD::Item> titleItem(const QString &title);
}
