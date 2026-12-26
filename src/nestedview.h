// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QPointer>
#include <QQuickItem>
#include <QtQmlIntegration/qqmlintegration.h>

/// Tells a Flickable that it is itself in one that scrolls (long code, which
/// scrolls sideways in the note). A text field draws only the lines that are
/// seen, but looks no further than the next Flickable around it; that one is
/// as high as all of the code, so each key drew thousands of lines again.
/// (QML has no property for this flag.)
class NestedView : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickItem *view READ view WRITE setView NOTIFY viewChanged)

public:
    using QObject::QObject;

    QQuickItem *view() const
    {
        return m_view;
    }
    void setView(QQuickItem *view)
    {
        if (m_view == view) {
            return;
        }
        m_view = view;
        if (view) {
            view->setFlag(QQuickItem::ItemObservesViewport);
        }
        Q_EMIT viewChanged();
    }

Q_SIGNALS:
    void viewChanged();

private:
    QPointer<QQuickItem> m_view;
};
