// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "hangrecorder.h"

#include <QTemporaryDir>
#include <QTest>
#include <QThread>

using namespace Qt::StringLiterals;

class HangRecorderTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void recordsHangsOnly()
    {
#if !defined(Q_OS_LINUX) || !defined(__GLIBC__)
        QSKIP("No stacks here");
#endif
        QTemporaryDir dir;
        HangRecorder recorder;
        recorder.start(dir.filePath(u"data/hangs.txt"_s), 300);
        QTest::qWait(700); // responding
        QVERIFY2(recorder.report().isEmpty(), qPrintable(recorder.report()));
        QThread::msleep(800);
        QTRY_VERIFY(recorder.report().startsWith(u"HANG "_s));
        const QString report = recorder.report();
        QVERIFY2(report.contains(u"last input: none"_s), qPrintable(report));
        QVERIFY2(report.contains(u"sleep"_s), qPrintable(report)); // where it was
        QCOMPARE(report.count(u"HANG "_s), 1);
        recorder.stop();
    }
};

QTEST_MAIN(HangRecorderTest)
#include "hangrecordertest.moc"
