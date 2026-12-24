// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

/// Counts the words of a note (words.h) beside the interface: a long one takes a while.
class WordCounter : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    /// -1 until there is a count.
    Q_PROPERTY(int words READ words NOTIFY wordsChanged)

public:
    explicit WordCounter(QObject *parent = nullptr);

    int words() const;
    /// Counts these words next; of several texts in a row, the last.
    Q_INVOKABLE void count(const QString &markdown);

Q_SIGNALS:
    void wordsChanged();

private:
    int m_words = -1;
    quint64 m_asked = 0;
};
