// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "wordcounter.h"

#include "words.h"

#include <QCoreApplication>
#include <QPointer>
#include <QThreadPool>

WordCounter::WordCounter(QObject *parent)
    : QObject(parent)
{
}

int WordCounter::words() const
{
    return m_words;
}

void WordCounter::count(const QString &markdown)
{
    const quint64 asked = ++m_asked;
    QThreadPool::globalInstance()->start([self = QPointer<WordCounter>(this), markdown, asked]() {
        const int words = Words::count(Words::textMask(markdown));
        QMetaObject::invokeMethod(
            qApp,
            [self, words, asked]() {
                if (self && self->m_asked == asked && self->m_words != words) {
                    self->m_words = words;
                    Q_EMIT self->wordsChanged();
                }
            },
            Qt::QueuedConnection);
    });
}
