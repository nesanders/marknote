// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include "quickopen.h"

#include <QObject>
#include <QVariant>
#include <QtQmlIntegration/qqmlintegration.h>

/// Quick open (quickopen.h) for its dialog: the notes of all notebooks, and those opened last.
class QuickOpenHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit QuickOpenHelper(QObject *parent = nullptr);

    /// Lists the notes in the notebooks of @p storage; @p notebook is the open one. (Paths or file URLs.)
    Q_INVOKABLE void look(const QString &storage, const QString &notebook);
    /// The notes for what was typed, the best first: [{title, location, path, icon, isEmoji}].
    Q_INVOKABLE QVariantList find(const QString &query, int max = 50) const;
    /// A note was opened.
    Q_INVOKABLE void opened(const QString &path);

private:
    QList<QuickOpen::Note> m_notes;
    QStringList m_recent; ///< paths, the latest first
};
