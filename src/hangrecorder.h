// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <atomic>
#include <memory>
#include <qqmlregistration.h>

class QQmlEngine;
class QJSEngine;
class QThread;

/// Notes down when the window stops responding, and where in the program it
/// was (docs/hangs.md): a thread that looks at the main one, and when that
/// has not come round for a while, takes its call stack a few times. The
/// report holds times and function names only, nothing of the notes.
class HangRecorder : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit HangRecorder(QObject *parent = nullptr);
    ~HangRecorder() override;
    static HangRecorder *instance();
    static HangRecorder *create(QQmlEngine *, QJSEngine *);

    /// Call on the main thread. Does nothing where stacks cannot be taken.
    void start(const QString &file, int thresholdMs = 300);
    void stop();

    Q_INVOKABLE QString report() const;
    /// Puts the report on the clipboard; false when nothing was recorded.
    Q_INVOKABLE bool copyReport() const;

    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void watch();
    void write(const QString &text) const;

    QString m_file;
    int m_threshold = 300;
    QTimer m_beat;
    std::unique_ptr<QThread> m_thread;
    std::atomic<qint64> m_lastBeat = 0;
    std::atomic<qint64> m_lastInput = 0;
    std::atomic<int> m_lastInputType = 0;
    std::atomic<bool> m_stop = false;
};
