// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>

class QQmlEngine;
class QJSEngine;
namespace Sonnet
{
class Speller;
}

/// Spell checking for the editor's Markdown text (Sonnet, the system
/// language): one shared speller and a per-word cache. Markdown syntax,
/// URLs, inline code, review marker syntax and words with digits are skipped.
/// The editors draw the underlines themselves (SpellUnderlines.qml): Qt Quick
/// text draws neither wavy nor coloured underlines from a QTextCharFormat.
class SpellChecker : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    struct Word {
        int start = 0;
        int end = 0;
        QString text;
    };

    static SpellChecker *instance();
    static SpellChecker *create(QQmlEngine *, QJSEngine *);

    /// The words of a line of Markdown worth checking, with their ranges.
    static QList<Word> words(const QString &text);
    /// Whether the speller works (a dictionary was found).
    bool isValid() const;
    bool isMisspelled(const QString &word);
    /// The misspelled words of a line of Markdown.
    QList<Word> misspelled(const QString &text);

    /// The misspelled words of a text, as [start, end, start, end, …] offsets.
    /// With @p source (a whole note's Markdown), code blocks, indented code
    /// and front matter are skipped too.
    Q_INVOKABLE QList<int> misspelledIn(const QString &text, bool source = false);
    /// The checked word at or touching @p pos: {word, start, end, misspelled}, or {} when none.
    Q_INVOKABLE QVariantMap wordAt(const QString &text, int pos);
    Q_INVOKABLE QStringList suggestions(const QString &word, int max = 6) const;
    Q_INVOKABLE void addToDictionary(const QString &word);
    Q_INVOKABLE void ignoreWord(const QString &word);

Q_SIGNALS:
    /// Words were added or ignored: underlines may change.
    void dictionaryChanged();

private:
    explicit SpellChecker(QObject *parent = nullptr);
    ~SpellChecker() override;

    std::unique_ptr<Sonnet::Speller> m_speller;
    QHash<QString, bool> m_cache;
};
