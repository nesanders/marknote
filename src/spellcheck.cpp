// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "spellcheck.h"
#include "reviewblock.h"

#include <Sonnet/Speller>

#include <QLocale>
#include <QQmlEngine>
#include <QRegularExpression>

using namespace Qt::Literals::StringLiterals;

SpellChecker::SpellChecker(QObject *parent)
    : QObject(parent)
    , m_speller(std::make_unique<Sonnet::Speller>())
{
    // The system language (Sonnet's default); without a dictionary for it
    // (a "C" locale, say), one for a UI language, else English, else any.
    if (!m_speller->isValid()) {
        const QStringList available = m_speller->availableLanguages();
        QStringList wanted;
        for (const QString &l : QLocale::system().uiLanguages()) {
            wanted << QString(l).replace(u'-', u'_') << l.section(u'-', 0, 0);
        }
        wanted << u"en_US"_s << u"en"_s;
        for (const QString &w : std::as_const(wanted)) {
            if (available.contains(w)) {
                m_speller->setLanguage(w);
                break;
            }
        }
        if (!m_speller->isValid() && !available.isEmpty()) {
            m_speller->setLanguage(available.first());
        }
    }
}

SpellChecker::~SpellChecker() = default;

SpellChecker *SpellChecker::instance()
{
    static SpellChecker *s = new SpellChecker();
    return s;
}

SpellChecker *SpellChecker::create(QQmlEngine *, QJSEngine *)
{
    SpellChecker *s = instance();
    QQmlEngine::setObjectOwnership(s, QQmlEngine::CppOwnership);
    return s;
}

QList<SpellChecker::Word> SpellChecker::words(const QString &text)
{
    QList<Word> out;
    if (Review::isDataLine(text)) {
        return out;
    }
    QList<bool> skip(text.size(), false);
    const auto mark = [&](qsizetype a, qsizetype b) {
        for (qsizetype i = std::max<qsizetype>(0, a); i < std::min<qsizetype>(b, text.size()); ++i) {
            skip[i] = true;
        }
    };
    // Things that are not prose: inline code, URLs, e-mail addresses, link
    // targets, autolinks and HTML tags, wiki links, #tags.
    static const QList<QRegularExpression> skipped{
        QRegularExpression(u"(`+).*?\\1"_s),
        QRegularExpression(u"(?:\\b[a-z][a-z0-9+.-]*://|\\bwww\\.|\\bmailto:)\\S+"_s, QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(u"[^\\s@<>()\\[\\]]+@[^\\s@<>()\\[\\]]+\\.[^\\s@<>()\\[\\]]+"_s),
        QRegularExpression(u"\\]\\([^)]*\\)"_s),
        QRegularExpression(u"^\\s*\\[[^\\]]+\\]:.*$"_s),
        QRegularExpression(u"</?[A-Za-z!][^>]*>"_s),
        QRegularExpression(u"\\[\\[[^\\]]*\\]\\]"_s),
        QRegularExpression(u"(?<![\\w&])#[\\w-]+"_s, QRegularExpression::UseUnicodePropertiesOption),
    };
    for (const QRegularExpression &re : skipped) {
        auto it = re.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            mark(m.capturedStart(), m.capturedEnd());
        }
    }
    // Review marker syntax ({++, ++}{#id}, …), hidden in the editor.
    if (text.contains(u'{')) {
        for (const Review::Mark &m : Review::parseMarks(text)) {
            mark(m.start, m.from);
            mark(m.to, m.end);
        }
    }
    static const QRegularExpression wordRe(u"[\\p{L}\\p{M}\\p{N}_]+(?:['’][\\p{L}\\p{M}]+)*"_s, QRegularExpression::UseUnicodePropertiesOption);
    auto it = wordRe.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        int a = int(m.capturedStart());
        int b = int(m.capturedEnd());
        while (a < b && text.at(a) == u'_') {
            ++a; // _emphasis_
        }
        while (b > a && text.at(b - 1) == u'_') {
            --b;
        }
        if (b - a < 2) {
            continue;
        }
        bool ok = true;
        for (int i = a; i < b && ok; ++i) {
            const QChar c = text.at(i);
            ok = !skip.at(i) && !c.isDigit() && c != u'_';
        }
        if (ok) {
            out << Word{a, b, text.mid(a, b - a)};
        }
    }
    return out;
}

bool SpellChecker::isValid() const
{
    return m_speller && m_speller->isValid();
}

bool SpellChecker::isMisspelled(const QString &word)
{
    if (!isValid()) {
        return false;
    }
    const auto it = m_cache.constFind(word);
    if (it != m_cache.cend()) {
        return it.value();
    }
    const bool bad = m_speller->isMisspelled(word);
    if (m_cache.size() > 20000) {
        m_cache.clear();
    }
    m_cache.insert(word, bad);
    return bad;
}

QList<SpellChecker::Word> SpellChecker::misspelled(const QString &text)
{
    QList<Word> out;
    if (!isValid()) {
        return out;
    }
    for (const Word &w : words(text)) {
        if (isMisspelled(w.text)) {
            out << w;
        }
    }
    return out;
}

QList<int> SpellChecker::misspelledIn(const QString &text, bool source)
{
    QList<int> out;
    if (!isValid()) {
        return out;
    }
    QString fence;
    bool front = false;
    int lineNo = 0;
    qsizetype start = 0;
    while (start <= text.size()) {
        qsizetype end = text.indexOf(u'\n', start);
        if (end < 0) {
            end = text.size();
        }
        const QString line = text.mid(start, end - start);
        bool skip = false;
        if (source) {
            const QString t = line.trimmed();
            if (lineNo == 0 && t == u"---"_s) {
                front = true;
                skip = true;
            } else if (front) {
                front = t != u"---"_s && t != u"..."_s;
                skip = true;
            } else if (!fence.isEmpty()) {
                skip = true;
                if (t.startsWith(fence)) {
                    fence.clear();
                }
            } else if (t.startsWith(u"```"_s) || t.startsWith(u"~~~"_s)) {
                fence = t.left(3);
                skip = true;
            } else if (line.startsWith(u"    "_s) || line.startsWith(u'\t')) {
                // Indented code; nested list items are checked.
                static const QRegularExpression item(u"^([-*+]|\\d+[.)])(\\s|$)"_s);
                skip = !item.match(t).hasMatch();
            }
        }
        if (!skip) {
            for (const Word &w : words(line)) {
                if (isMisspelled(w.text)) {
                    out << int(start + w.start) << int(start + w.end);
                }
            }
        }
        start = end + 1;
        ++lineNo;
    }
    return out;
}

QVariantMap SpellChecker::wordAt(const QString &text, int pos)
{
    for (const Word &w : words(text)) {
        if (pos >= w.start && pos <= w.end) {
            return {{u"word"_s, w.text}, {u"start"_s, w.start}, {u"end"_s, w.end}, {u"misspelled"_s, isMisspelled(w.text)}};
        }
    }
    return {};
}

QStringList SpellChecker::suggestions(const QString &word, int max) const
{
    if (!isValid()) {
        return {};
    }
    return m_speller->suggest(word).mid(0, max);
}

void SpellChecker::addToDictionary(const QString &word)
{
    if (isValid() && !word.isEmpty()) {
        m_speller->addToPersonal(word);
        m_cache.remove(word);
        Q_EMIT dictionaryChanged();
    }
}

void SpellChecker::ignoreWord(const QString &word)
{
    if (isValid() && !word.isEmpty()) {
        m_speller->addToSession(word);
        m_cache.remove(word);
        Q_EMIT dictionaryChanged();
    }
}
