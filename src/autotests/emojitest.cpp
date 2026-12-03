// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "../emoji.h"

#include <QFile>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

/// Emoji shortcodes (docs/pages.md): matching and where ":" offers them.
class EmojiTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testEmojiMatching()
    {
        // The exact shortcode first, then shorter ones.
        auto m = EmojiShortcodes::match(u"fire"_s);
        QVERIFY(!m.isEmpty());
        QCOMPARE(m.first().emoji, u"🔥"_s);
        QCOMPARE(m.first().code, u"fire"_s);
        m = EmojiShortcodes::match(u"heart"_s);
        QCOMPARE(m.first().emoji, u"❤️"_s);
        QCOMPARE(m.first().code, u"heart"_s);
        m = EmojiShortcodes::match(u"smil"_s);
        QVERIFY(m.size() >= 2);
        QCOMPARE(m.at(0).emoji, u"😄"_s);
        QCOMPARE(m.at(0).code, u"smile"_s);
        QCOMPARE(m.at(1).emoji, u"😃"_s);
        QCOMPARE(m.at(1).code, u"smiley"_s);
        QCOMPARE(m.size(), 8);
        QVERIFY(EmojiShortcodes::match(u"t"_s).isEmpty());
        QCOMPARE(EmojiShortcodes::match(u"TADA"_s).first().emoji, u"🎉"_s);

        // Tiers: shortcodes, then names, then keywords.
        EmojiShortcodes::setData(R"([["A","alpha","first one","x"],["B","beta xalph","second","y"],["C","gamma","alphabet soup","z"],["D","delta","fourth","alphanumeric"],["E","alp","short","q"]])");
        m = EmojiShortcodes::match(u"alp"_s);
        QStringList order;
        for (const auto &x : m) {
            order << x.emoji + x.code;
        }
        QCOMPARE(order, (QStringList{u"Ealp"_s, u"Aalpha"_s, u"Bxalph"_s, u"Cgamma"_s, u"Ddelta"_s}));
        QCOMPARE(EmojiShortcodes::emojiFor(u"xalph"_s), u"B"_s);
        EmojiShortcodes::setData([] {
            QFile f(u":/marknote/emoji.json"_s);
            return f.open(QFile::ReadOnly) ? f.readAll() : QByteArray();
        }());
        QCOMPARE(EmojiShortcodes::emojiFor(u"tada"_s), u"🎉"_s);
        QCOMPARE(EmojiShortcodes::emojiFor(u"+1"_s), u"👍\uFE0F"_s);
        QCOMPARE(EmojiShortcodes::emojiFor(u"nope-nothing"_s), QString());
    }


    void testEmojiTrigger_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("start");
        QTest::newRow("line start") << u":ta"_s << 0;
        QTest::newRow("after space") << u"Party :tad"_s << 6;
        QTest::newRow("second line") << u"one\n:ta"_s << 4;
        QTest::newRow("after paren") << u"(:smi"_s << 1;
        QTest::newRow("after quote") << u"“:smi"_s << 1;
        QTest::newRow("plus and minus") << u":+1"_s << 0;
        QTest::newRow("one letter") << u":t"_s << -1;
        QTest::newRow("after a word") << u"abc:ta"_s << -1;
        QTest::newRow("time") << u"at 10:30"_s << -1;
        QTest::newRow("url") << u"https://x"_s << -1;
        QTest::newRow("inline code") << u"see `a :ta"_s << -1;
        QTest::newRow("after inline code") << u"see `a` :ta"_s << 8;
        QTest::newRow("link target") << u"[x]( :ta"_s << -1;
        QTest::newRow("space ends it") << u":ta "_s << -1;
    }


    void testEmojiTrigger()
    {
        QFETCH(QString, text);
        QFETCH(int, start);
        QCOMPARE(EmojiShortcodes::triggerStart(text, text.size()), start);
    }


    void testEmojiCompleted()
    {
        QString emoji;
        QCOMPARE(EmojiShortcodes::completedStart(u"Yay :tada:"_s, 10, &emoji), 4);
        QCOMPARE(emoji, u"🎉"_s);
        QCOMPARE(EmojiShortcodes::completedStart(u"Yay :tadaa:"_s, 11), -1);
        QCOMPARE(EmojiShortcodes::completedStart(u"a:tada:"_s, 7), -1);
        QCOMPARE(EmojiShortcodes::completedStart(u"`:tada:"_s, 7), -1);
        QCOMPARE(EmojiShortcodes::completedStart(u":tada"_s, 5), -1);
    }
};

QTEST_MAIN(EmojiTest)
#include "emojitest.moc"
