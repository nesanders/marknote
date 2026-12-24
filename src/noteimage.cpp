// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "noteimage.h"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

int NoteImage::takeWidth(QString &alt)
{
    static const QRegularExpression re(uR"(^([\s\S]*?)[ \t]*\\?\|[ \t]*([0-9]{1,4})(?:x[0-9]{1,4})?[ \t]*$)"_s);
    const QRegularExpressionMatch m = re.match(alt);
    const int width = m.captured(2).toInt();
    if (width < 1) {
        return 0;
    }
    alt = m.captured(1);
    return std::min(width, MaxWidth);
}

std::optional<NoteImage> NoteImage::parse(const QString &markdown)
{
    static const QRegularExpression re(
        uR"rx(^!\[((?:[^\]\\\n]|\\.)*)\]\([ \t]*(<[^>\n]*>|[^\s()]*(?:\([^\s()]*\)[^\s()]*)*)(?:[ \t]+("(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)*'))?[ \t]*\)$)rx"_s);
    const QRegularExpressionMatch m = re.match(markdown.trimmed());
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    NoteImage image{m.captured(1), 0, m.captured(2), {}};
    image.width = takeWidth(image.alt);
    static const QRegularExpression escaped(uR"(\\([!-/:-@\[-`{-~]))"_s);
    image.caption = m.captured(3).mid(1).chopped(m.capturedLength(3) > 0 ? 1 : 0).replace(escaped, u"\\1"_s);
    return image;
}

QString NoteImage::markdown() const
{
    static const QRegularExpression special(uR"((["\\]))"_s);
    const QString text = caption.simplified().replace(special, u"\\\\1"_s);
    return u"!["_s + alt + (width > 0 ? u'|' + QString::number(width) : QString()) + u"]("_s + dest + (text.isEmpty() ? QString() : u" \""_s + text + u'"') + u')';
}
