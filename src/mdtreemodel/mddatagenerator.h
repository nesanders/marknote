// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef MDDATAGENERATOR_H
#define MDDATAGENERATOR_H

#include "calloutblock.h"
#include <QSharedPointer>
#include <QVariantMap>
#include <md4qt/doc.h>

namespace MDDataGenerator
{
void applyIntermediateData(QSharedPointer<MD::Document> to, QSharedPointer<MD::Document> from);

/// @p typed: its Markdown as it is being edited, or null: the item's.
QVariantMap fromHeading(const QSharedPointer<MD::Item> &item, const QString &typed);
QVariantMap fromParagraph(const QSharedPointer<MD::Item> &item, const QString &typed);
QVariantMap fromList(const QSharedPointer<MD::Item> &item);
QVariantMap fromListItem(const QSharedPointer<MD::Item> &item);
QVariantMap fromCodeBlock(const QSharedPointer<MD::Item> &item);
QVariantMap fromBlockquote(const QSharedPointer<MD::Item> &item);
/// A quote with what makes it a callout or toggle: callout (its kind), name, word, fold, foldable, titled.
QVariantMap fromCallout(const Callouts::Item &item);
QVariantMap fromPageBreak(const QSharedPointer<MD::Item> &item);
QVariantMap fromAnchor(const QSharedPointer<MD::Item> &item);
QVariantMap fromHorizontalLine(const QSharedPointer<MD::Item> &item);
QVariantMap fromFootnote(const QSharedPointer<MD::Item> &item);
QVariantMap fromTable(const QSharedPointer<MD::Item> &item, QSharedPointer<MD::Document> fullDoc);

QString toHtml(const QSharedPointer<MD::Item> &item, QSharedPointer<MD::Document> fullDoc = {});
/// Turn image sources relative to @p noteDir into absolute file URLs.
QString resolveImageLinks(const QString &html, const QString &noteDir);
QString toMd(const QSharedPointer<MD::Item> &item);
}

#endif // MDDATAGENERATOR_H
