// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "csv.h"

#include "databaseblock.h"

#include <KLocalizedString>

#include <QDate>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>

#include <algorithm>
#include <array>
#include <climits>

using namespace Qt::StringLiterals;

namespace Csv
{
namespace
{
constexpr QChar None; // no delimiter: one column

/// The records of a text, at most @p most. A field in quotes can hold the delimiter, line ends
/// and quotes (""). A quote that is not closed is text.
QList<QStringList> records(const QString &text, QChar delimiter, qsizetype most = LLONG_MAX)
{
    QList<QStringList> out;
    const qsizetype lastQuote = text.lastIndexOf(u'"');
    const qsizetype size = text.size();
    QStringList row;
    qsizetype at = 0;
    const auto isDelimiter = [&](qsizetype i) {
        return !delimiter.isNull() && text.at(i) == delimiter;
    };
    while (at < size && out.size() < most) {
        QString value;
        if (text.at(at) == u'"' && at < lastQuote) {
            qsizetype from = at + 1;
            qsizetype close = text.indexOf(u'"', from);
            QString quoted;
            while (close >= 0 && close + 1 < size && text.at(close + 1) == u'"') {
                quoted += QStringView(text).mid(from, close + 1 - from);
                from = close + 2;
                close = text.indexOf(u'"', from);
            }
            if (close >= 0) {
                value = quoted + QStringView(text).mid(from, close - from);
                at = close + 1;
            }
        }
        const qsizetype from = at;
        while (at < size && text.at(at) != u'\n' && text.at(at) != u'\r' && !isDelimiter(at)) {
            ++at;
        }
        row << value + QStringView(text).mid(from, at - from);
        if (at < size && isDelimiter(at)) {
            ++at;
            if (at < size) {
                continue;
            }
            row << QString();
        }
        if (at + 1 < size && text.at(at) == u'\r' && text.at(at + 1) == u'\n') {
            ++at;
        }
        ++at;
        out << row;
        row.clear();
    }
    return out;
}

/// What is between the values: the one that makes most of the first lines as wide as the first one.
QChar delimiterOf(const QString &text, bool tabs)
{
    QChar best;
    double bestSame = 0;
    qsizetype bestWidth = 1;
    for (const QChar delimiter : tabs ? QStringView(u"\t,;|") : QStringView(u",;\t|")) {
        QList<QStringList> rows = records(text, delimiter, 30);
        rows.removeIf([](const QStringList &r) {
            return r.size() < 2 && r.first().trimmed().isEmpty();
        });
        const qsizetype width = rows.isEmpty() ? 0 : rows.first().size();
        if (width < 2) {
            continue;
        }
        const double same = double(std::count_if(rows.cbegin(), rows.cend(), [width](const QStringList &r) {
                                return r.size() == width;
                            }))
            / double(rows.size());
        if (same > bestSame || (same == bestSame && width > bestWidth)) {
            best = delimiter;
            bestSame = same;
            bestWidth = width;
        }
    }
    return best;
}

/// One line, as a cell of a table is.
QString clean(QString v)
{
    static const QRegularExpression ends(u"[\\t\\n\\x{b}\\f\\r\\x{85}\\x{2028}\\x{2029}]+"_s);
    v.remove(QChar(0));
    QStringList parts = v.split(ends);
    for (QString &part : parts) {
        part = part.trimmed();
    }
    parts.removeAll(QString());
    return parts.join(u' ');
}

bool matches(const QRegularExpression &re, const QString &v)
{
    return re.match(v).hasMatch();
}

int monthOf(const QString &word)
{
    static const QStringList months{u"january"_s, u"february"_s, u"march"_s, u"april"_s, u"may"_s, u"june"_s, u"july"_s, u"august"_s, u"september"_s, u"october"_s, u"november"_s, u"december"_s};
    const QString w = word.toLower();
    for (int k = 0; k < months.size(); ++k) {
        if (months.at(k) == w || months.at(k).left(3) == w || (w == u"sept" && k == 8)) {
            return k + 1;
        }
    }
    return 0;
}

/// The values as dates (YYYY-MM-DD), or nothing. "3/4/2026" is one only if another value tells whether
/// the day or the month is first.
std::optional<QStringList> dates(const QStringList &values)
{
    static const QRegularExpression slashed(u"^(\\d{1,2})([/-])(\\d{1,2})\\2(\\d{4})$"_s);
    static const QRegularExpression iso(u"^(\\d{4})([-/.])(\\d{1,2})\\2(\\d{1,2})(?:[T ]00:00(?::00(?:\\.0+)?)?Z?)?$"_s);
    static const QRegularExpression dotted(u"^(\\d{1,2})\\.(\\d{1,2})\\.(\\d{4})$"_s);
    static const QRegularExpression dayWord(u"^(\\d{1,2})[ -]([A-Za-z]{3,9})\\.?,?[ -](\\d{4})$"_s);
    static const QRegularExpression wordDay(u"^([A-Za-z]{3,9})\\.? (\\d{1,2}),? (\\d{4})$"_s);
    bool any = false;
    bool dayFirst = false;
    bool monthFirst = false;
    for (const QString &v : values) {
        if (const auto m = slashed.match(v); m.hasMatch()) {
            any = true;
            dayFirst = dayFirst || m.captured(1).toInt() > 12;
            monthFirst = monthFirst || m.captured(3).toInt() > 12;
        }
    }
    if (any && dayFirst == monthFirst) {
        return std::nullopt;
    }
    QStringList out;
    for (const QString &v : values) {
        QDate date;
        if (const auto m = iso.match(v); m.hasMatch()) {
            date = QDate(m.captured(1).toInt(), m.captured(3).toInt(), m.captured(4).toInt());
        } else if (const auto m = dotted.match(v); m.hasMatch()) {
            date = QDate(m.captured(3).toInt(), m.captured(2).toInt(), m.captured(1).toInt());
        } else if (const auto m = slashed.match(v); m.hasMatch()) {
            date = QDate(m.captured(4).toInt(), m.captured(dayFirst ? 3 : 1).toInt(), m.captured(dayFirst ? 1 : 3).toInt());
        } else if (const auto m = dayWord.match(v); m.hasMatch()) {
            date = QDate(m.captured(3).toInt(), monthOf(m.captured(2)), m.captured(1).toInt());
        } else if (const auto m = wordDay.match(v); m.hasMatch()) {
            date = QDate(m.captured(3).toInt(), monthOf(m.captured(1)), m.captured(2).toInt());
        }
        if (!date.isValid()) {
            return std::nullopt;
        }
        out << date.toString(Qt::ISODate);
    }
    return out;
}

/// The values as numbers ("1234.5"), or nothing. Not those that only look like numbers: with zeros in
/// front (007), more digits than a number keeps, or a plus. @p comma: the file has ";" between values,
/// as where 1,5 is a number.
std::optional<QStringList> numbers(const QStringList &values, bool comma)
{
    static const QRegularExpression plain(u"^-?(?:0|[1-9]\\d{0,14})(?:\\.\\d+)?(?:[eE][+-]?\\d{1,3})?$"_s);
    static const QRegularExpression grouped(u"^-?[1-9]\\d{0,2}(?:,\\d{3})+(?:\\.\\d+)?$"_s);
    static const QRegularExpression withComma(u"^-?\\d[\\d.]*,\\d+$"_s);
    static const QRegularExpression european(u"^-?(?:0|[1-9]\\d{0,14}|[1-9]\\d{0,2}(?:\\.\\d{3})+)(?:,\\d+)?$"_s);
    static const QRegularExpression dotThree(u"\\.\\d{3}$"_s);
    static const QRegularExpression dotGrouped(u"^-?[1-9]\\d{0,2}(?:\\.\\d{3})*$"_s);
    const auto every = [&values](const auto &is) {
        return std::all_of(values.cbegin(), values.cend(), is);
    };
    const auto some = [&values](const QRegularExpression &re) {
        return std::any_of(values.cbegin(), values.cend(), [&re](const QString &v) {
            return matches(re, v);
        });
    };
    QStringList out = values;
    if (comma && some(withComma)) {
        if (!every([](const QString &v) {
                return matches(european, v);
            })) {
            return std::nullopt;
        }
        for (QString &v : out) {
            v.remove(u'.').replace(u',', u'.');
        }
        return out;
    }
    // (1.234 is a thousand and more there, or not.)
    if (comma && some(dotThree) && every([](const QString &v) {
            return matches(dotGrouped, v);
        })) {
        return std::nullopt;
    }
    if (!every([](const QString &v) {
            return matches(plain, v) || matches(grouped, v);
        })) {
        return std::nullopt;
    }
    for (QString &v : out) {
        v.remove(u',');
    }
    return out;
}

/// The values of a column (empty ones too) as ticks, or nothing: yes and no, or a mark in some and nothing in the others.
std::optional<QStringList> ticks(const QStringList &values)
{
    static const QSet<QString> checked{u"true"_s, u"yes"_s, u"[x]"_s, u"x"_s, u"✓"_s, u"✔"_s, u"☑"_s};
    static const QSet<QString> unchecked{u"false"_s, u"no"_s, u"[ ]"_s, u"[]"_s, u"☐"_s};
    static const QSet<QString> marks{u"x"_s, u"✓"_s, u"✔"_s, u"[x]"_s, u"☑"_s};
    bool empty = false;
    bool known = true;
    bool said = false;
    bool marked = true;
    QStringList out;
    for (const QString &value : values) {
        const QString v = value.toLower();
        empty = empty || v.isEmpty();
        known = known && (checked.contains(v) || unchecked.contains(v));
        said = said || unchecked.contains(v) || v == u"true" || v == u"yes";
        marked = marked && (v.isEmpty() || marks.contains(v));
        out << (checked.contains(v) ? u"[x]"_s : u"[ ]"_s);
    }
    return (!empty && known && said) || (empty && marked) ? std::optional(out) : std::nullopt;
}

struct Column {
    QString type = u"text"_s;
    QStringList values;
    QStringList options;
};

Column columnOf(const QStringList &values, bool comma)
{
    QStringList filled = values;
    filled.removeAll(QString());
    const auto put = [&values](const QStringList &made) {
        QStringList out;
        qsizetype k = 0;
        for (const QString &v : values) {
            out << (v.isEmpty() ? QString() : made.at(k++));
        }
        return out;
    };
    if (filled.isEmpty()) {
        return {u"text"_s, values, {}};
    }
    if (const auto ticked = ticks(values)) {
        return {u"checkbox"_s, *ticked, {}};
    }
    if (const auto numeric = numbers(filled, comma)) {
        return {u"number"_s, put(*numeric), {}};
    }
    if (const auto dated = dates(filled)) {
        return {u"date"_s, put(*dated), {}};
    }
    // The same few words again and again.
    QStringList options;
    for (const QString &v : std::as_const(filled)) {
        if (!options.contains(v)) {
            options << v;
            if (options.size() > 12 || v.size() > 40) {
                return {u"text"_s, values, {}};
            }
        }
    }
    if (filled.size() >= 4 && options.size() * 2 <= filled.size()) {
        return {u"select"_s, values, options};
    }
    return {u"text"_s, values, {}};
}

/// Text that a table shows as it is: what Markdown would take for markup is escaped.
QString literal(const QString &v)
{
    static const QRegularExpression markup(u"\\\\(?=[!-/:-@\\[-`{-~])|[*`\\[\\]|~$]|<(?=[A-Za-z/!?])|(?<![\\p{L}\\p{N}])_|_(?![\\p{L}\\p{N}])"_s, QRegularExpression::UseUnicodePropertiesOption);
    const auto pair = [&v](QChar c) { // (one of them alone is no markup)
        return v.indexOf(c) != v.lastIndexOf(c);
    };
    const bool strikes = pair(u'~');
    const bool formulas = pair(u'$');
    QString out;
    qsizetype at = 0;
    auto it = markup.globalMatch(v);
    while (it.hasNext()) {
        const auto m = it.next();
        const QChar c = v.at(m.capturedStart());
        out += QStringView(v).mid(at, m.capturedStart() - at);
        if ((c != u'~' || strikes) && (c != u'$' || formulas)) {
            out += u'\\';
        }
        out += c;
        at = m.capturedEnd();
    }
    return out + QStringView(v).mid(at);
}
}

bool isCsvName(const QString &fileName)
{
    static const QRegularExpression re(u"\\.(csv|tsv|tab)$"_s, QRegularExpression::CaseInsensitiveOption);
    return matches(re, fileName);
}

QString decode(const QByteArray &data)
{
    const auto as = [&data](QStringConverter::Encoding encoding, bool *ok = nullptr) {
        QStringDecoder decoder(encoding);
        const QString text = decoder.decode(data);
        if (ok) {
            *ok = !decoder.hasError();
        }
        return text;
    };
    if (data.startsWith("\xff\xfe")) {
        return as(QStringConverter::Utf16LE);
    }
    if (data.startsWith("\xfe\xff")) {
        return as(QStringConverter::Utf16BE);
    }
    bool ok = false;
    const QString text = as(QStringConverter::Utf8, &ok);
    if (ok) {
        return text;
    }
    // Windows-1252: Latin-1, with other characters for 0x80 to 0x9f.
    static constexpr std::array<char16_t, 32> special{0x20ac, 0x81,   0x201a, 0x192,  0x201e, 0x2026, 0x2020, 0x2021, 0x2c6,  0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
                                                      0x90,   0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc,  0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178};
    QString out = QString::fromLatin1(data);
    for (QChar &c : out) {
        if (c.unicode() >= 0x80 && c.unicode() < 0xa0) {
            c = QChar(special.at(c.unicode() - 0x80));
        }
    }
    return out;
}

std::optional<Converted> convert(const QByteArray &data, const QString &fileName, Kind kind, QString *error)
{
    const auto fail = [error](const QString &why) {
        if (error) {
            *error = why;
        }
        return std::nullopt;
    };
    if (data.size() > MaxBytes) {
        return fail(i18n("“%1” is too large to be put in a note.", fileName));
    }
    QString text = decode(data);
    if (text.startsWith(QChar(0xfeff))) {
        text.remove(0, 1);
    }
    static const QRegularExpression sepRe(u"^sep=([^\\r\\n])\\r?\\n"_s, QRegularExpression::CaseInsensitiveOption); // (Excel's)
    QChar delimiter;
    if (const auto sep = sepRe.match(text.left(8)); sep.hasMatch()) {
        delimiter = sep.captured(1).at(0);
        text.remove(0, sep.capturedLength());
    } else {
        delimiter = delimiterOf(text, !fileName.endsWith(u".csv"_s, Qt::CaseInsensitive) && isCsvName(fileName));
    }
    const bool comma = delimiter == u';';

    // As many cells in each row, without empty rows and columns.
    QList<QStringList> rows = records(text, delimiter);
    qsizetype width = 0;
    for (QStringList &r : rows) {
        for (QString &v : r) {
            v = clean(v);
        }
        width = std::max(width, r.size());
    }
    const auto isEmptyRow = [](const QStringList &r) {
        return std::all_of(r.cbegin(), r.cend(), [](const QString &v) {
            return v.isEmpty();
        });
    };
    rows.removeIf(isEmptyRow);
    QList<qsizetype> used;
    for (qsizetype k = 0; k < width; ++k) {
        if (std::any_of(rows.cbegin(), rows.cend(), [k](const QStringList &r) {
                return !r.value(k).isEmpty();
            })) {
            used << k;
        }
    }
    if (used.isEmpty()) {
        return fail(i18n("“%1” is empty.", fileName));
    }
    for (QStringList &r : rows) {
        QStringList cells;
        for (const qsizetype k : std::as_const(used)) {
            cells << r.value(k);
        }
        r = cells;
    }

    // The first line is the header, unless it has only numbers, dates and ticks.
    const bool headless = rows.size() > 1 && std::all_of(rows.first().cbegin(), rows.first().cend(), [comma](const QString &v) {
                              return v.isEmpty() || numbers({v}, comma) || dates({v}) || v.compare(u"true", Qt::CaseInsensitive) == 0 || v.compare(u"false", Qt::CaseInsensitive) == 0;
                          });
    const QStringList header = headless ? QStringList() : rows.takeFirst();
    const int columns = int(used.size());
    const int count = int(rows.size());
    if (columns > MaxColumns) {
        return fail(i18n("“%1” has %2 columns, which is more than a note can hold (%3).", fileName, columns, MaxColumns));
    }
    if (count > MaxRows || qint64(count) * columns > MaxCells) {
        return fail(i18n("“%1” has %2 rows, which is more than a note can hold (%3 with %4 columns).", fileName, count, std::min(MaxRows, MaxCells / columns), columns));
    }

    QList<Column> made;
    for (int k = 0; k < columns; ++k) {
        QStringList values;
        values.reserve(count);
        for (const QStringList &r : std::as_const(rows)) {
            values << r.at(k);
        }
        made << columnOf(values, comma);
    }
    const auto nth = [](int k) {
        return u"Column "_s + QString::number(k + 1); // (part of the note, as the web app writes it)
    };
    if (kind == Kind::Database) {
        DatabaseBlock::Database db;
        QSet<QString> taken;
        for (int k = 0; k < columns; ++k) {
            const QString base = header.value(k).isEmpty() ? nth(k) : header.at(k);
            QString unique = base;
            for (int n = 2; taken.contains(unique); ++n) {
                unique = base + u' ' + QString::number(n);
            }
            taken.insert(unique);
            db.columns << DatabaseBlock::Column{unique, made.at(k).type, made.at(k).options};
        }
        for (int n = 0; n < count; ++n) {
            QStringList row;
            for (const Column &c : std::as_const(made)) {
                row << c.values.at(n);
            }
            db.rows << row;
        }
        return Converted{DatabaseBlock::serialize(db).join(u'\n'), count, columns};
    }
    const auto line = [](const QStringList &cells) {
        QStringList out;
        for (const QString &v : cells) {
            out << literal(v);
        }
        return u"| "_s + out.join(u" | "_s) + u" |"_s;
    };
    QStringList names = header;
    QStringList rule;
    for (int k = 0; k < columns; ++k) {
        if (headless) {
            names << nth(k);
        }
        rule << (made.at(k).type == u"number" ? u"---:"_s : u"---"_s);
    }
    QStringList out{line(names), u"| "_s + rule.join(u" | "_s) + u" |"_s};
    for (const QStringList &r : std::as_const(rows)) {
        out << line(r);
    }
    return Converted{out.join(u'\n'), count, columns};
}
}
