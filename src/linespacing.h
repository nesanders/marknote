// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickTextDocument>
#include <QtQmlIntegration/qqmlintegration.h>

/// The height of the lines in a text field, in percent of what the font asks
/// for (QML's TextEdit has no property for it). The room is under each line:
/// the first one stays where it is. And how far the first line hangs left of
/// the others (the "## " of a heading being edited).
class LineSpacing : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickTextDocument *textDocument READ textDocument WRITE setTextDocument NOTIFY changed)
    Q_PROPERTY(int percent READ percent WRITE setPercent NOTIFY changed)
    Q_PROPERTY(qreal hang READ hang WRITE setHang NOTIFY changed)

public:
    using QObject::QObject;

    QQuickTextDocument *textDocument() const;
    void setTextDocument(QQuickTextDocument *document);
    int percent() const;
    void setPercent(int percent);
    qreal hang() const;
    void setHang(qreal hang);

Q_SIGNALS:
    void changed();

private:
    void apply();
    QPointer<QQuickTextDocument> m_document;
    int m_percent = 100;
    qreal m_hang = 0;
    bool m_applying = false;
};
