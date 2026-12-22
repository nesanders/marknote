// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QCache>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QThread>
#include <QTimer>

#include <optional>

/// A formula, drawn. Sizes in em (the size of the formula's own letters).
struct MathFormula {
    QByteArray svg; ///< in the colour "currentColor"; empty when the TeX is not valid
    qreal width = 0;
    qreal height = 0;
    qreal depth = 0; ///< how much of the height is below the line
};

class MathWorker;

/// Turns TeX into pictures with MathJax, on a thread of its own (README.md).
class MathRenderer : public QObject
{
    Q_OBJECT

public:
    static MathRenderer *instance();
    ~MathRenderer() override;

    /// The formula if it was drawn already; else it is drawn, and ready() says so. Any thread.
    std::optional<MathFormula> formula(const QString &tex, bool display);
    /// One drawn before, by its key.
    std::optional<MathFormula> drawn(const QString &key) const;
    static QString keyOf(const QString &tex, bool display);

Q_SIGNALS:
    /// Formulas asked for are drawn (several at once when they come quickly).
    void ready();

private:
    explicit MathRenderer(QObject *parent = nullptr);

    mutable QMutex m_mutex;
    mutable QCache<QString, MathFormula> m_formulas; ///< by key; cost in bytes
    QSet<QString> m_asked;
    QThread m_thread;
    MathWorker *m_worker;
    QTimer m_tell;
};
