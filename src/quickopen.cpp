// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "quickopen.h"

#include <QHash>

#include <limits>

using namespace Qt::StringLiterals;

namespace
{
QString plain(const QString &text)
{
    const QString apart = text.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(apart.size());
    for (const QChar ch : apart) {
        if (!ch.isMark()) {
            out += ch;
        }
    }
    return out.toLower().simplified();
}

bool startsWord(const QString &text, qsizetype at)
{
    return at == 0 || !text.at(at - 1).isLetterOrNumber();
}

/// How well a text has @p q in it: it is it (6), begins with it (5), a word of it does (4), it is in it somewhere (3), or not (0).
int rank(const QString &text, const QString &q)
{
    qsizetype at = text.indexOf(q);
    if (at < 0) {
        return 0;
    }
    if (at == 0) {
        return text.size() == q.size() ? 6 : 5;
    }
    for (; at >= 0; at = text.indexOf(q, at + 1)) {
        if (startsWord(text, at)) {
            return 4;
        }
    }
    return 3;
}

/// Whether the letters of @p q are in a text in this order (2: each at the start of a word), or not (0).
int letters(const QString &text, const QString &q)
{
    const auto inOrder = [&](bool starts) {
        qsizetype i = 0;
        for (qsizetype k = 0; k < text.size() && i < q.size(); ++k) {
            if (text.at(k) == q.at(i) && (!starts || startsWord(text, k))) {
                ++i;
            }
        }
        return i == q.size();
    };
    return inOrder(true) ? 2 : inOrder(false) ? 1 : 0;
}

int scorePlain(const QString &q, const QString &name, const QString &where)
{
    if (q.isEmpty()) {
        return 1;
    }
    if (const int whole = rank(name, q)) {
        return whole * 10;
    }
    // Several words, in any order, in its name or its folder.
    int least = std::numeric_limits<int>::max();
    const QStringList words = q.split(u' ');
    for (const QString &word : words) {
        const int one = rank(name, word);
        least = std::min(least, one ? one : where.contains(word) ? 2 : 0);
    }
    if (least > 0) {
        return 10 + least;
    }
    return q.size() > 1 ? letters(name, QString(q).remove(u' ')) * 3 : 0;
}
}

int QuickOpen::score(const QString &query, const QString &title, const QString &folder)
{
    return scorePlain(plain(query), plain(title), plain(folder));
}

QList<QuickOpen::Note> QuickOpen::find(const QList<Note> &notes, const QString &query, const QStringList &recent)
{
    const QString q = plain(query);
    QHash<QString, qsizetype> ages;
    for (qsizetype i = recent.size() - 1; i >= 0; --i) {
        ages.insert(recent.at(i), i);
    }
    if (q.isEmpty() && !recent.isEmpty()) {
        ages.insert(recent.first(), std::numeric_limits<qsizetype>::max());
    }
    struct Found {
        const Note *note;
        int score;
        qsizetype age;
    };
    QList<Found> found;
    for (const Note &note : notes) {
        if (const int s = scorePlain(q, plain(note.title), plain(note.folder)); s > 0) {
            found.append({&note, s, ages.value(note.key, recent.size())});
        }
    }
    std::ranges::stable_sort(found, [](const Found &a, const Found &b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        if (a.age != b.age) {
            return a.age < b.age;
        }
        if (a.note->elsewhere != b.note->elsewhere) {
            return !a.note->elsewhere;
        }
        if (const int names = QString::localeAwareCompare(a.note->title, b.note->title)) {
            return names < 0;
        }
        return a.note->folder < b.note->folder;
    });
    QList<Note> out;
    for (const Found &one : std::as_const(found)) {
        out.append(*one.note);
    }
    return out;
}
