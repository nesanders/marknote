// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "colorhelper.h"
#include "colors.h"

#include <KLazyLocalizedString>
#include <KLocalizedString>
#include <marknotesettings.h>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
QVariantMap toMap(const Colors::Look &look)
{
    QVariantMap out;
    if (look.color) {
        out.insert(u"color"_s, *look.color);
    }
    if (look.back) {
        out.insert(u"back"_s, *look.back);
    }
    return out;
}

Colors::Look fromMap(const QVariantMap &map)
{
    const auto one = [&](const QString &key) {
        return map.contains(key) ? std::optional(map.value(key).toString()) : std::nullopt;
    };
    return {one(u"color"_s), one(u"back"_s)};
}
}

ColorHelper::ColorHelper(QObject *parent)
    : QObject(parent)
{
}

QStringList ColorHelper::names() const
{
    return Colors::names();
}

QString ColorHelper::label(const QString &name) const
{
    static const QHash<QString, KLazyLocalizedString> labels{
        {u"gray"_s, kli18nc("@item a color", "Gray")},
        {u"brown"_s, kli18nc("@item a color", "Brown")},
        {u"orange"_s, kli18nc("@item a color", "Orange")},
        {u"yellow"_s, kli18nc("@item a color", "Yellow")},
        {u"green"_s, kli18nc("@item a color", "Green")},
        {u"blue"_s, kli18nc("@item a color", "Blue")},
        {u"purple"_s, kli18nc("@item a color", "Purple")},
        {u"pink"_s, kli18nc("@item a color", "Pink")},
        {u"red"_s, kli18nc("@item a color", "Red")},
    };
    const auto it = labels.constFind(name);
    return it == labels.cend() ? i18nc("@item no color", "None") : it->toString();
}

QColor ColorHelper::shade(const QString &name, bool highlight, bool dark) const
{
    return QColor(Colors::shade(name, highlight, dark));
}

QString ColorHelper::renderHtml(const QString &html, bool dark) const
{
    return Colors::renderHtml(html, dark);
}

QVariantMap ColorHelper::paint(const QString &text, int from, int to, const QVariantMap &look) const
{
    const Colors::Painted made = Colors::paint(text, std::min(from, to), std::max(from, to), fromMap(look));
    return {{u"text"_s, made.text}, {u"from"_s, made.from}, {u"to"_s, made.to}};
}

QVariantMap ColorHelper::lookOf(const QString &text, int from, int to) const
{
    return toMap(Colors::colorsOf(text, std::min(from, to), std::max(from, to)));
}

QVariantList ColorHelper::parts(const QString &text, int from, int to) const
{
    QVariantList out;
    for (const auto &[a, b] : Colors::parts(text, from, to)) {
        out << QVariantMap{{u"from"_s, a}, {u"to"_s, b}};
    }
    return out;
}

QVariantMap ColorHelper::lastLook() const
{
    const QStringList kept = Config::self()->lastColor().split(u':');
    return kept.size() == 2 && (kept.at(0) == u"color"_s || kept.at(0) == u"back"_s) && Colors::names().contains(kept.at(1))
        ? QVariantMap{{kept.at(0), kept.at(1)}}
        : QVariantMap{{u"back"_s, u"yellow"_s}};
}

void ColorHelper::setLastLook(const QVariantMap &look) const
{
    for (auto it = look.begin(); it != look.end(); ++it) {
        if (!it->toString().isEmpty()) {
            Config::self()->setLastColor(it.key() + u':' + it->toString());
            Config::self()->save();
        }
    }
}

QVariantMap ColorHelper::choose(const QVariant &look, const QVariantMap &now) const
{
    QVariantMap how = look.toMap();
    if (!how.isEmpty()) {
        setLastLook(how);
        return how;
    }
    how = lastLook();
    const bool same = std::all_of(how.keyBegin(), how.keyEnd(), [&](const QString &key) {
        return now.contains(key) && now.value(key) == how.value(key);
    });
    if (same) {
        for (QVariant &v : how) {
            v = QString();
        }
    }
    return how;
}
