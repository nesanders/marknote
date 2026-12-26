// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../csv.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

/// CSV files as tables and databases (docs/attachments.md): the cases shared with the web app.
class CsvTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void shared_data()
    {
        QTest::addColumn<QJsonObject>("c");
        QFile f(QStringLiteral(CSV_FIXTURES));
        QVERIFY(f.open(QFile::ReadOnly));
        const QJsonArray cases = QJsonDocument::fromJson(f.readAll()).object().value(u"cases"_s).toArray();
        QVERIFY(cases.size() > 20);
        for (const QJsonValue &c : cases) {
            QTest::newRow(c[u"name"_s].toString().toUtf8().constData()) << c.toObject();
        }
    }
    void shared()
    {
        QFETCH(QJsonObject, c);
        QByteArray data = c.contains(u"base64"_s) ? QByteArray::fromBase64(c.value(u"base64"_s).toString().toLatin1()) : c.value(u"text"_s).toString().toUtf8();
        const QJsonArray repeat = c.value(u"repeat"_s).toArray();
        data += repeat.at(0).toString().toUtf8().repeated(repeat.at(1).toInt());
        for (const auto &[key, kind] : {std::pair(u"table"_s, Csv::Kind::Table), std::pair(u"database"_s, Csv::Kind::Database)}) {
            QString error;
            const auto made = Csv::convert(data, c.value(u"file"_s).toString(), kind, &error);
            const QJsonValue expected = c.value(key);
            if (expected.isString()) {
                QVERIFY2(made, qPrintable(error));
                QCOMPARE(made->markdown, expected.toString());
            } else {
                QVERIFY(!made);
                QVERIFY(error.contains(c.value(u"file"_s).toString()));
            }
        }
    }

    void names()
    {
        QVERIFY(Csv::isCsvName(u"a.CSV"_s) && Csv::isCsvName(u"b.tsv"_s) && Csv::isCsvName(u"b.tab"_s));
        QVERIFY(!Csv::isCsvName(u"csv"_s) && !Csv::isCsvName(u"a.csv.txt"_s));
    }

    /// Text made to take long.
    void large()
    {
        QElapsedTimer t;
        for (const QByteArray &piece : {QByteArray("\""), QByteArray("\"\""), QByteArray(","), QByteArray("\"a,"), QByteArray(" "), QByteArray("\n"), QByteArray("\"a\"\"\n"), QByteArray("1,")}) {
            t.start();
            Csv::convert(piece.repeated(400000 / piece.size()), u"a.csv"_s, Csv::Kind::Database);
            QVERIFY2(t.elapsed() < 5000, piece.constData());
        }
    }
};

QTEST_GUILESS_MAIN(CsvTest)
#include "csvtest.moc"
