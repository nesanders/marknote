// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QJSValue>
#include <QVariant>
#include <QtQmlIntegration/qqmlintegration.h>

/**
 * Emoji shortcodes (docs/pages.md): ":" and two or more letters offer
 * matching emoji, ":tada:" typed in full becomes 🎉. The list is
 * shared/emoji.json (built into the app). Mirrors web/src/emoji.js and
 * web/src/ui/emojicomplete.js.
 */
namespace EmojiShortcodes
{
struct Match {
    QString emoji;
    QString code; ///< the shortcode shown (without colons)
    QString name;
    bool operator==(const Match &) const = default;
};

/// Up to @p max matches for what was typed after ":" (at least two characters):
/// shortcodes that start with it (an exact one first, then shorter ones),
/// then shortcodes containing it, then names, then keywords.
QList<Match> match(const QString &query, int max = 8);

/// The emoji for a whole shortcode (without colons), or an empty string.
QString emojiFor(const QString &code);

/// Where the ":" of a shortcode being typed starts, when the text before
/// @p cursor ends with one (":" + 2 or more of a-z 0-9 _ + -, after the start
/// of the line, a space or opening punctuation, not in inline code or a link
/// target); else -1.
int triggerStart(const QString &text, int cursor);

/// When the text before @p cursor ends with a whole ":shortcode:" (a known
/// one, placed as triggerStart wants), where it starts; else -1.
int completedStart(const QString &text, int cursor, QString *emoji = nullptr);

/// Replaces the list (tests); [[emoji, shortcodes, name, keywords]] as JSON.
void setData(const QByteArray &json);
}

/// What the editor's ":" pop-up uses, for QML.
class EmojiHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit EmojiHelper(QObject *parent = nullptr);

    /// [{emoji, code, name}]
    Q_INVOKABLE QVariantList match(const QString &query) const;
    /// {start, query} for the shortcode being typed before @p cursor, or {} (start -1).
    Q_INVOKABLE QVariantMap trigger(const QString &text, int cursor) const;
    /// {start, emoji} for a whole ":shortcode:" just typed before @p cursor, or {} (start -1).
    Q_INVOKABLE QVariantMap completed(const QString &text, int cursor) const;
    /// Calls @p callback from the event loop, right after the current event
    /// (a text edit's own signal) is done; QML timers can wait for a frame.
    Q_INVOKABLE void soon(const QJSValue &callback);
};
