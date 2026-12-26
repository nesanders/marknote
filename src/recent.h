// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QList>
#include <QString>
#include <QThread>

#include <utility>

/// What was worked out for the last few texts: for one key in a paragraph,
/// what is hidden in it is asked for by its highlighter, its caret, its keys
/// and its menus, each time for the same text. Short texts are worked out
/// again, and so are all of them outside the main thread.
template<typename Result>
class Recent
{
public:
    template<typename Make>
    Result get(const QString &text, Make make)
    {
        if (text.size() < 256 || !QThread::isMainThread()) {
            return make();
        }
        for (qsizetype i = 0; i < m_known.size(); ++i) {
            if (m_known.at(i).first == text) {
                m_known.move(i, 0);
                return m_known.first().second;
            }
        }
        Result made = make();
        m_known.prepend({text, made});
        if (m_known.size() > 3) {
            m_known.removeLast();
        }
        return made;
    }
    /// Of an encrypted notebook that is locked, nothing stays.
    void clear()
    {
        m_known.clear();
    }

private:
    QList<std::pair<QString, Result>> m_known;
};
