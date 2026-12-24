// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "joinlines.h"

using namespace Qt::StringLiterals;

static qsizetype withoutBlanks(const QString &text, qsizetype end)
{
    while (end > 0 && text.at(end - 1).isSpace()) {
        --end;
    }
    return end;
}

JoinedLines joinLines(const QString &text, int from, int to)
{
    const qsizetype first = from == to ? 0 : from;
    const qsizetype behind = from == to ? text.size() : to;
    JoinedLines out{{}, from, to};
    qsizetype copied = 0; // up to where the text is in out already
    bool formula = false; // between the "$$" of a formula over several lines
    qsizetype at = 0;
    for (qsizetype end = text.indexOf(u'\n'); end >= 0; end = text.indexOf(u'\n', at)) {
        if (QStringView(text).mid(at, end - at).count("$$"_L1) % 2) {
            formula = !formula;
        }
        at = end + 1;
        if (formula || end < first || end >= behind) {
            continue;
        }
        qsizetype next = at;
        while (next < text.size() && text.at(next).isSpace()) {
            ++next;
        }
        qsizetype last = withoutBlanks(text, end);
        if (QStringView(text).left(last).endsWith("$$"_L1) || QStringView(text).mid(next).startsWith("$$"_L1)) {
            continue;
        }
        // A backslash at the end is a line break (two are one backslash).
        qsizetype slashes = 0;
        while (slashes < last && text.at(last - 1 - slashes) == u'\\') {
            ++slashes;
        }
        if (slashes % 2) {
            last = withoutBlanks(text, last - 1);
        }
        QString insert = last > 0 && next < text.size() ? u" "_s : QString();
        if (last > 0 && text.at(last - 1) == QChar::SoftHyphen) {
            --last; // a word split at the end of the line
            insert.clear();
        } else if (last > 1 && next < text.size() && text.at(last - 1) == u'-' && text.at(last - 2).isLetter() && text.at(next).isLower()) {
            insert.clear(); // "well-" and "known"
        }
        for (int *position : {&out.from, &out.to}) {
            const qsizetype old = position == &out.from ? from : to;
            if (old > last) {
                *position = int(out.text.size() + (last - copied) + insert.size() + std::max<qsizetype>(0, old - next));
            }
        }
        out.text += QStringView(text).mid(copied, last - copied);
        out.text += insert;
        copied = next;
        at = std::max(at, next);
    }
    out.text += QStringView(text).mid(copied);
    return out;
}
