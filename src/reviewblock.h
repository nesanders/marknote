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
/// What is hidden in a text being edited: its markers, and the tags of its colours
/// (of type "color", docs/colors.md), which edits keep whole as well.
QList<Mark> editMarks(const QString &text);
/// Forgets the texts looked at last (an encrypted notebook was locked).
void forget();
/// The text with markers and colours taken out (insertions, deletions and anchors keep their text).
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
/// The text without its review data line and the blank lines before it. With @p typing, for edits of the
/// text, only the one blank line that is always there: others are new paragraphs, still empty.
Split split(const QString &text, bool typing = false);
/// The text with its review data set (or removed when there is none left).
/// With @p prune, suggestion entries without markers are dropped. @p typing: see split.
QString join(const QString &body, const QJsonObject &data, bool prune = true, bool typing = false);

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

struct SuggestOptions {
    QString author;
    QString time; ///< empty: now
    QString id; ///< for a new marker
    bool forward = false; ///< a forward Delete (else Backspace / typing)
};
struct SuggestResult {
    QString text;
    int cursor = 0; ///< where the caret goes
};
/// Suggesting mode (docs/review.md): the edit "replace [from, to) with insert"
/// made as suggestions by opts.author. No value when nothing changes.
std::optional<SuggestResult> suggestEdit(const QString &text, int from, int to, const QString &insert, const SuggestOptions &opts);
struct SuggestBodyResult {
    QString body; ///< the text, without a review data line
    QJsonObject data; ///< the review data (not pruned)
    int cursor = 0;
};
/// suggestEdit on a text and its review data apart (a block of the editor).
std::optional<SuggestBodyResult> suggestEditIn(const QString &body, QJsonObject data, int from, int to, const QString &insert, const SuggestOptions &opts);
struct LineBreak {
    QString text; ///< the text, with any marker around the break split in two
    int at = 0; ///< where the line break goes
    int opened = 0; ///< how much is reopened right after it
};
/// Where a line break typed at @p pos goes so that no marker spans it
/// (markers are one line): a marker it falls inside is closed before it and
/// reopened after it with the same id; at the edge of a marker's text or in
/// its syntax, the break moves outside the marker.
LineBreak lineBreakAt(const QString &body, int pos);
struct DirectResult {
    QString text;
    int cursor = 0;
};
/// Editing mode with marker syntax hidden (docs/review.md, "Editing around
/// markers"): the edit "replace [from, to) with insert" made to the text people
/// see. Marker syntax is never cut in part; a marker whose text is all deleted
/// goes as a whole; a deletion touching only syntax deletes the next visible
/// character (after when @p forward, else before). No value when the edit is
/// outside the note's body.
std::optional<DirectResult> directEdit(const QString &text, int from, int to, const QString &insert, bool forward = false);
/// directEdit on a text without a review data line (a block of the editor).
DirectResult directEditIn(const QString &body, int from, int to, const QString &insert, bool forward = false);
struct Visible {
    QString text; ///< what people see of a block's Markdown (soft line breaks as spaces)
    QList<int> map; ///< for each character of text, its index in the Markdown
};
/// The text people see in a block's Markdown: marker syntax and the usual
/// inline Markdown syntax (emphasis, code ticks, link targets, images, HTML
/// tags, heading marks, escapes) left out. For finding text in the editor.
Visible visibleText(const QString &md);
/// Replaces [from, to) of a block's Markdown, a range of the text people see
/// (Find › Replace): like directEditIn, and Markdown emphasis/code delimiters
/// in the range stay balanced (a pair inside it goes, a lone one stays; ones
/// right at its edges are taken in).
DirectResult replaceVisible(const QString &md, int from, int to, const QString &insert);
/// Where the caret goes from @p pos moving one step: past marker syntax ({++, ++}{#id}, …) in one go.
int skipMarkerSyntax(const QString &text, int pos, bool forward);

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
    /// deleteColor: deletions' colour (default: suggestColor), like the web app's red.
    Q_INVOKABLE QString renderHtml(const QString &html, const QStringList &resolvedIds, const QString &suggestColor, const QString &anchorColor, const QString &deleteColor = QString()) const;
    /// Whether a text being edited has anything in it that is hidden: markers, or colours (docs/colors.md).
    Q_INVOKABLE bool hasHidden(const QString &text) const;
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
    /// A short age for tight spaces: "now", "5m", "2h", "3d" (empty if not a time).
    Q_INVOKABLE QString shortAge(const QString &time) const;
    /// Suggesting mode in a block being edited: the edit "replace [from, to) of
    /// the block's text with insert" as suggestions by authorName(), given the
    /// note's review data line. {ok, text, cursor, newId (a suggestion to
    /// record in the note's data, or empty), author, time}.
    Q_INVOKABLE QVariantMap suggestInBlock(const QString &blockText, const QString &reviewLine, int from, int to, const QString &insert, bool forward) const;
    /// The caret position after one step, past hidden marker syntax.
    /// lineBreakAt for a block's text: {text, at}.
    Q_INVOKABLE QVariantMap lineBreakAt(const QString &blockText, int pos) const;
    /// Editing mode in a block whose marker syntax is hidden: Review::directEditIn, {text, cursor}.
    /// Review::replaceVisible, {text, cursor}.
    Q_INVOKABLE QVariantMap replaceVisible(const QString &md, int from, int to, const QString &insert) const;
    Q_INVOKABLE QVariantMap directInBlock(const QString &blockText, int from, int to, const QString &insert, bool forward) const;
    /// Whether @p pos lies strictly inside marker syntax (not at its edges).
    Q_INVOKABLE bool inSyntax(const QString &text, int pos) const;
    /// Whether [from, to) touches marker syntax.
    Q_INVOKABLE bool touchesSyntax(const QString &text, int from, int to) const;
    /// The caret after one step over a character people see (hidden marker
    /// syntax skipped first); it stays next to the character it passed.
    Q_INVOKABLE int stepCaret(const QString &text, int pos, bool forward) const;
    /// Whether [from, to) holds any character outside marker syntax.
    Q_INVOKABLE bool hasVisible(const QString &text, int from, int to) const;
    /// [from, to) for the clipboard: the syntax of markers only partly in it left out.
    Q_INVOKABLE QString copyText(const QString &text, int from, int to) const;
    /// Copies copyText to the clipboard.
    Q_INVOKABLE void copyToClipboard(const QString &text, int from, int to) const;
    Q_INVOKABLE int skipSyntax(const QString &text, int pos, bool forward) const;
    Q_INVOKABLE QString clipboardText() const;
    /// Puts @p text on the clipboard, as plain text (a Google Doc's link).
    Q_INVOKABLE void setClipboardText(const QString &text) const;
};
