// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <optional>

/// Comments and suggested edits (docs/review.md): CriticMarkup markers in the
/// text ({++ins++}, {--del--}, {==anchor==}, each optionally followed by
/// {#id}) and one "<!-- marknote-review {json} -->" line at the end of the
/// note holding the threads. A port of web/src/review.js, checked against the
/// same fixtures (src/autotests/data/review.json).
namespace Review
{
struct Line {
    int start = 0;
    int end = 0; ///< excludes "\r\n"
    QString text;
    bool code = false; ///< inside a fenced code block
};

struct Mark {
    QString type; ///< insert, delete or comment
    QString id; ///< null when the marker has no {#id}
    QString ref; ///< the id, or "@" and the start
    int start = 0; ///< the whole marker, with its {#id}
    int end = 0;
    int from = 0; ///< its text
    int to = 0;
    QString text;
    QList<Mark> children; ///< comment anchors: the suggestion markers inside
    QString parent; ///< suggestion markers inside an anchor: the anchor's ref
    int parentStart = -1; ///< ... and its start
};

QList<Line> lines(const QString &text);
/// All markers, in order; anchors are followed by their children.
QList<Mark> parseMarks(const QString &text);
/// The text with markers taken out (insertions, deletions and anchors keep their text).
QString plain(const QString &s);

struct Data {
    QJsonObject data;
    int line = -1;
};
/// The review data of a text and its line index ({} and -1 without one).
Data readData(const QString &text);

struct Split {
    QString body;
    QJsonObject data;
};
/// The text without its review data line (trailing blank lines before it dropped too).
Split split(const QString &text);
/// The text with its review data set (or removed when there is none left).
/// With @p prune, suggestion entries without markers are dropped.
QString join(const QString &body, const QJsonObject &data, bool prune = true);

/// Applies one operation ({type, ...}, docs/review.md) to a whole note.
std::optional<QString> apply(const QString &text, const QJsonObject &op);

struct Wrap {
    QString body;
    QString inner; ///< the anchored text
};
/// Wraps a range in a comment anchor with this id (which may have other
/// anchors already); the comment operation's range rules apply.
std::optional<Wrap> wrapAnchor(const QString &body, int from, int to, const QString &id);
/// Marks [from, to) as a suggested deletion and/or @p insert as a suggested
/// insertion there, with this id; the suggest operation's range rules apply.
std::optional<QString> wrapSuggestion(const QString &body, int from, int to, const QString &insert, const QString &id);

/// {comments: [{ref, id, status, posts, quote, anchored, start}],
///  suggestions: [{ref, id, author, time, deleted, inserted, start, parent}]}
QJsonObject overview(const QString &text);

struct Styles {
    QString insert; ///< inline CSS for insertions
    QString remove; ///< ... deletions
    QString anchor; ///< ... open comment anchors
    QString resolved; ///< ... resolved ones (may be empty: plain)
};
/// Turns markers left in rendered HTML into styled spans (code and stray markers left alone).
QString renderHtml(const QString &html, const QStringList &resolvedIds, const Styles &styles);

/// The review data line, when the line is one (for hiding it as a block).
bool isDataLine(const QString &line);

QString newId(const QString &prefix);
/// The current time as written in posts: YYYY-MM-DDTHH:MM:SSZ.
QString now();
}

/// What the review panel and text blocks need from the core, for QML.
class ReviewHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit ReviewHelper(QObject *parent = nullptr);

    /// Review::overview of a whole note, as QML values.
    Q_INVOKABLE QVariantMap overview(const QString &markdown) const;
    /// Ids of the resolved threads of a note.
    Q_INVOKABLE QStringList resolvedIds(const QString &markdown) const;
    /// Block HTML with its markers styled.
    Q_INVOKABLE QString renderHtml(const QString &html, const QStringList &resolvedIds, const QString &suggestColor, const QString &anchorColor) const;
    /// Whether @p html has markers worth rendering.
    Q_INVOKABLE bool hasMarkers(const QString &text) const;
    Q_INVOKABLE QString newId(const QString &prefix) const;
    Q_INVOKABLE QString now() const;
    /// The URL of the Google Doc a note file is linked to (docs/gdocs.md), or empty.
    Q_INVOKABLE QString googleDocUrl(const QString &notePath) const;
    /// The name posts are signed with: the setting, else the system user's full name, else the login name.
    Q_INVOKABLE QString authorName() const;
    /// "5 minutes ago", "Yesterday at 14:02"… for a post time.
    Q_INVOKABLE QString relativeTime(const QString &time) const;
};
