// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "databaseblock.h"

#include <KLocalizedString>
#include <QClipboard>
#include <QDate>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

using namespace Qt::StringLiterals;

namespace DatabaseBlock
{
namespace
{
const QRegularExpression &markerRe()
{
    static const QRegularExpression re(u"^<!--\\s*marknote-db\\s+(\\{.*\\})\\s*-->\\s*$"_s);
    return re;
}
const QRegularExpression &rowRe()
{
    static const QRegularExpression re(u"^ {0,3}\\|"_s);
    return re;
}
const QRegularExpression &delimCellRe()
{
    static const QRegularExpression re(u"^:?-+:?$"_s);
    return re;
}
const QRegularExpression &dateRe()
{
    static const QRegularExpression re(u"^\\d{4}-\\d{2}-\\d{2}$"_s);
    return re;
}
const QRegularExpression &numberRe()
{
    static const QRegularExpression re(u"^[+-]?(\\d+\\.?\\d*|\\.\\d+)([eE][+-]?\\d+)?$"_s);
    return re;
}
const QRegularExpression &newlineRe()
{
    static const QRegularExpression re(u"\\s*\\n\\s*"_s);
    return re;
}

bool matchesRe(const QRegularExpression &re, const QString &s)
{
    return re.match(s).hasMatch();
}

bool isNumber(const QString &s)
{
    return matchesRe(numberRe(), s);
}
bool isDate(const QString &s)
{
    return matchesRe(dateRe(), s);
}

QString numberString(double d)
{
    if (!std::isfinite(d)) {
        return u"null"_s;
    }
    if (d == std::floor(d) && std::abs(d) < 1e21) {
        return QString::number(static_cast<qint64>(d));
    }
    return QString::number(d, 'g', QLocale::FloatingPointShortest);
}

/// String(v) in JavaScript.
QString jsString(const QJsonValue &v)
{
    switch (v.type()) {
    case QJsonValue::String:
        return v.toString();
    case QJsonValue::Bool:
        return v.toBool() ? u"true"_s : u"false"_s;
    case QJsonValue::Double:
        return numberString(v.toDouble());
    case QJsonValue::Null:
        return u"null"_s;
    case QJsonValue::Undefined:
        return u"undefined"_s;
    case QJsonValue::Array: {
        QStringList parts;
        for (const auto &x : v.toArray()) {
            parts << (x.isNull() || x.isUndefined() ? QString() : jsString(x));
        }
        return parts.join(u',');
    }
    case QJsonValue::Object:
        return u"[object Object]"_s;
    }
    return QString();
}

/// String(v ?? '') in JavaScript.
QString jsStringOrEmpty(const QJsonValue &v)
{
    return v.isNull() || v.isUndefined() ? QString() : jsString(v);
}

QString jsonString(const QString &s)
{
    QString out = u"\""_s;
    for (const QChar ch : s) {
        const ushort c = ch.unicode();
        if (ch == u'"') {
            out += u"\\\""_s;
        } else if (ch == u'\\') {
            out += u"\\\\"_s;
        } else if (ch == u'\n') {
            out += u"\\n"_s;
        } else if (ch == u'\r') {
            out += u"\\r"_s;
        } else if (ch == u'\t') {
            out += u"\\t"_s;
        } else if (ch == u'\b') {
            out += u"\\b"_s;
        } else if (ch == u'\f') {
            out += u"\\f"_s;
        } else if (c < 0x20 || ch == u'<' || ch == u'>') {
            out += u"\\u"_s + QString::number(c, 16).rightJustified(4, u'0');
        } else {
            out += ch;
        }
    }
    return out + u'"';
}

QString escapeCell(const QString &v)
{
    QString s = v;
    s.replace(newlineRe(), u" "_s);
    return s.trimmed().replace(u'|', u"\\|"_s);
}

bool isEmptyValue(const QString &type, const QString &v)
{
    if (type == u"checkbox"_s) {
        return false;
    }
    if (type == u"number"_s) {
        return !isNumber(v);
    }
    if (type == u"date"_s) {
        return !isDate(v);
    }
    return v.isEmpty();
}

bool isGroup(const QJsonValue &c)
{
    const QJsonObject o = c.toObject();
    return c.isObject() && (o.value(u"and"_s).isArray() || o.value(u"or"_s).isArray());
}

QJsonValue cleanFilter(const QJsonValue &f)
{
    if (!f.isObject()) {
        return QJsonValue::Null;
    }
    const QJsonObject o = f.toObject();
    const QString key = o.value(u"and"_s).isArray() ? u"and"_s : o.value(u"or"_s).isArray() ? u"or"_s : QString();
    if (key.isEmpty()) {
        return QJsonValue::Null;
    }
    QJsonArray items;
    for (const auto &c : o.value(key).toArray()) {
        if (isGroup(c)) {
            items << cleanFilter(c);
            continue;
        }
        const QJsonObject co = c.toObject();
        if (c.isObject() && co.value(u"col"_s).isString() && co.value(u"op"_s).isString()) {
            items << QJsonObject{{u"col"_s, co.value(u"col"_s)}, {u"op"_s, co.value(u"op"_s)}, {u"value"_s, jsStringOrEmpty(co.value(u"value"_s))}};
        }
    }
    return QJsonObject{{key, items}};
}

QString filterKey(const QJsonObject &f)
{
    return f.contains(u"and"_s) ? u"and"_s : u"or"_s;
}

QJsonValue renameInFilter(const QJsonValue &f, const QString &from, const std::optional<QString> &to)
{
    if (!f.isObject()) {
        return QJsonValue::Null;
    }
    const QJsonObject o = f.toObject();
    const QString key = filterKey(o);
    QJsonArray items;
    for (const auto &c : o.value(key).toArray()) {
        if (isGroup(c)) {
            items << renameInFilter(c, from, to);
            continue;
        }
        QJsonObject co = c.toObject();
        if (co.value(u"col"_s).toString() != from) {
            items << co;
        } else if (to) {
            co[u"col"_s] = *to;
            items << co;
        }
    }
    return QJsonObject{{key, items}};
}

void renameInView(View &view, const QString &from, const std::optional<QString> &to)
{
    view.filter = renameInFilter(view.filter, from, to);
    QJsonArray sort;
    for (const auto &s : std::as_const(view.sort)) {
        QJsonObject so = s.toObject();
        if (so.value(u"col"_s).toString() != from) {
            sort << so;
        } else if (to) {
            so[u"col"_s] = *to;
            sort << so;
        }
    }
    view.sort = sort;
    QStringList group;
    for (const QString &g : std::as_const(view.group)) {
        if (g != from) {
            group << g;
        } else if (to) {
            group << *to;
        }
    }
    view.group = group;
}

QJsonValue dropBadConditions(const QJsonValue &f, const QString &col, const QString &type)
{
    if (!f.isObject()) {
        return QJsonValue::Null;
    }
    const QJsonObject o = f.toObject();
    const QString key = filterKey(o);
    QJsonArray items;
    const QStringList ops = operators(type);
    for (const auto &c : o.value(key).toArray()) {
        if (isGroup(c)) {
            items << dropBadConditions(c, col, type);
            continue;
        }
        const QJsonObject co = c.toObject();
        if (co.value(u"col"_s).toString() == col && !ops.contains(co.value(u"op"_s).toString())) {
            continue;
        }
        items << co;
    }
    return QJsonObject{{key, items}};
}

QSet<QString> viewColumns(const View &view)
{
    QSet<QString> out;
    for (const auto &s : view.sort) {
        out.insert(s.toObject().value(u"col"_s).toString());
    }
    for (const QString &g : view.group) {
        out.insert(g);
    }
    std::function<void(const QJsonValue &)> walk = [&](const QJsonValue &f) {
        if (!f.isObject()) {
            return;
        }
        const QJsonObject o = f.toObject();
        for (const auto &c : o.value(filterKey(o)).toArray()) {
            if (isGroup(c)) {
                walk(c);
            } else {
                out.insert(c.toObject().value(u"col"_s).toString());
            }
        }
    };
    walk(view.filter);
    return out;
}

int colIndex(const Database &db, const QString &name)
{
    for (int k = 0; k < db.columns.size(); ++k) {
        if (db.columns[k].name == name) {
            return k;
        }
    }
    return -1;
}

QString freeName(const Database &db, const QString &name)
{
    const QString trimmed = name.trimmed();
    const QString base = trimmed.isEmpty() ? u"Column"_s : trimmed;
    QString out = base;
    for (int n = 2; colIndex(db, out) >= 0; ++n) {
        out = base + u' ' + QString::number(n);
    }
    return out;
}

QString convert(const QString &value, const QString &from, const QString &to)
{
    if (from == to) {
        return value;
    }
    if (to == u"checkbox"_s) {
        static const QRegularExpression yes(u"^(x|yes|y|true|1|done)$"_s, QRegularExpression::CaseInsensitiveOption);
        return isChecked(value) || (from != u"checkbox"_s && yes.match(value).hasMatch()) ? u"[x]"_s : u"[ ]"_s;
    }
    if (from == u"checkbox"_s) {
        return to == u"text"_s || to == u"select"_s ? (isChecked(value) ? u"Yes"_s : QString()) : QString();
    }
    if (to == u"number"_s) {
        return isNumber(value) ? value : QString();
    }
    if (to == u"date"_s) {
        return isDate(value) ? value : QString();
    }
    return value;
}

/// A column's width as stored: whole pixels, 0 for none.
int cleanWidth(const QJsonValue &v)
{
    const double w = v.toDouble();
    return std::isfinite(w) && w > 0 ? int(std::lround(std::clamp(w, double(MinColumnWidth), double(MaxColumnWidth)))) : 0;
}

std::optional<Database> parseBlockAt(const QStringList &lines, int i)
{
    const auto m = markerRe().match(lines[i]);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(m.captured(1).toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return std::nullopt;
    }
    const QJsonObject meta = doc.object();
    if (i + 2 >= lines.size() || !matchesRe(rowRe(), lines[i + 1])) {
        return std::nullopt;
    }
    const QStringList header = splitRow(lines[i + 1]);
    const QStringList delim = splitRow(lines[i + 2]);
    if (!matchesRe(rowRe(), lines[i + 2]) || delim.size() != header.size()) {
        return std::nullopt;
    }
    for (const QString &c : delim) {
        if (!matchesRe(delimCellRe(), c)) {
            return std::nullopt;
        }
    }
    const QJsonObject metaCols = meta.value(u"columns"_s).toObject();
    Database db;
    db.start = i;
    QSet<QString> seen;
    const QStringList allTypes = types();
    for (const QString &raw : header) {
        const QString base = raw.isEmpty() ? u"Column"_s : raw;
        QString name = base;
        for (int n = 2; seen.contains(name); ++n) {
            name = base + u' ' + QString::number(n);
        }
        seen.insert(name);
        const QJsonObject c = metaCols.value(raw).toObject();
        const QString type = c.value(u"type"_s).isString() && allTypes.contains(c.value(u"type"_s).toString()) ? c.value(u"type"_s).toString() : u"text"_s;
        Column col{name, type, {}};
        if (type == u"select"_s && c.value(u"options"_s).isArray()) {
            for (const auto &o : c.value(u"options"_s).toArray()) {
                col.options << jsString(o);
            }
        }
        col.width = cleanWidth(c.value(u"width"_s));
        db.columns << col;
    }
    int end = i + 3;
    while (end < lines.size() && matchesRe(rowRe(), lines[end])) {
        const QStringList cells = splitRow(lines[end]);
        QStringList row;
        for (int k = 0; k < db.columns.size(); ++k) {
            row << normalizeCell(db.columns[k].type, cells.value(k));
        }
        // More cells than columns (a "|" typed by hand, not written "\\|"): they stay, in the last text column.
        QStringList more = cells.mid(db.columns.size());
        more.removeAll(QString());
        for (int k = int(db.columns.size()) - 1; k >= 0 && !more.isEmpty(); --k) {
            if (db.columns[k].type == u"text"_s) {
                if (!row.at(k).isEmpty()) {
                    more.prepend(row.at(k));
                }
                row[k] = more.join(u" | "_s);
                break;
            }
        }
        db.rows << row;
        ++end;
    }
    db.end = end;
    for (auto it = meta.begin(); it != meta.end(); ++it) {
        if (it.key() != u"columns"_s && it.key() != u"view"_s) {
            db.extra.insert(it.key(), it.value());
        }
    }
    db.view = viewFromJson(meta.value(u"view"_s));
    return db;
}

QString replaceBlock(const QString &body, const Database &db)
{
    QStringList lines = body.split(u'\n');
    QStringList out = serialize(db);
    if (db.end < lines.size() && !lines[db.end].trimmed().isEmpty()) {
        out << QString();
    }
    lines.remove(db.start, db.end - db.start);
    for (int k = 0; k < out.size(); ++k) {
        lines.insert(db.start + k, out[k]);
    }
    return lines.join(u'\n');
}

std::optional<QString> applyLf(const QString &body, const QJsonObject &op)
{
    auto found = locate(body, op.value(u"line"_s).toInt(-1));
    if (!found) {
        return std::nullopt;
    }
    Database &db = *found;
    auto intOf = [&](const QString &key, bool *ok) {
        const QJsonValue v = op.value(key);
        const double d = v.toDouble(std::numeric_limits<double>::quiet_NaN());
        *ok = v.isDouble() && d == std::floor(d);
        return *ok ? static_cast<int>(d) : -1;
    };
    auto rowOk = [&](const QString &key) {
        bool ok = false;
        const int r = intOf(key, &ok);
        return ok && r >= 0 && r < db.rows.size();
    };
    const bool hasCol = op.contains(u"col"_s);
    const QString colName = jsString(op.value(u"col"_s));
    const int ci = hasCol ? colIndex(db, colName) : -1;
    const QString type = op.value(u"type"_s).toString();
    bool ok = false;

    if (type == u"cell"_s) {
        if (!rowOk(u"row"_s) || ci < 0) {
            return std::nullopt;
        }
        db.rows[intOf(u"row"_s, &ok)][ci] = normalizeCell(db.columns[ci].type, jsStringOrEmpty(op.value(u"value"_s)));
    } else if (type == u"addRow"_s) {
        const QJsonObject values = op.value(u"values"_s).toObject();
        QStringList row;
        for (const Column &c : std::as_const(db.columns)) {
            row << normalizeCell(c.type, jsStringOrEmpty(values.value(c.name)));
        }
        db.rows << row;
    } else if (type == u"insertRow"_s) {
        if (!rowOk(u"row"_s)) {
            return std::nullopt;
        }
        QStringList row;
        for (const Column &c : std::as_const(db.columns)) {
            row << normalizeCell(c.type, QString());
        }
        db.rows.insert(intOf(u"row"_s, &ok) + (op.value(u"below"_s).toBool() ? 1 : 0), row);
    } else if (type == u"duplicateRow"_s) {
        if (!rowOk(u"row"_s)) {
            return std::nullopt;
        }
        const int r = intOf(u"row"_s, &ok);
        db.rows.insert(r + 1, db.rows.at(r));
    } else if (type == u"deleteRow"_s) {
        if (!rowOk(u"row"_s)) {
            return std::nullopt;
        }
        db.rows.removeAt(intOf(u"row"_s, &ok));
    } else if (type == u"moveRow"_s) {
        if (!rowOk(u"row"_s) || !rowOk(u"to"_s)) {
            return std::nullopt;
        }
        db.rows.move(intOf(u"row"_s, &ok), intOf(u"to"_s, &ok));
    } else if (type == u"addColumn"_s) {
        const QString t = op.value(u"colType"_s).toString();
        Column col{freeName(db, jsStringOrEmpty(op.value(u"name"_s))), types().contains(t) ? t : u"text"_s, {}};
        if (col.type == u"select"_s) {
            for (const auto &o : op.value(u"options"_s).toArray()) {
                col.options << jsString(o);
            }
        }
        db.columns << col;
        for (QStringList &r : db.rows) {
            r << normalizeCell(col.type, QString());
        }
    } else if (type == u"deleteColumn"_s) {
        if (ci < 0 || db.columns.size() == 1) {
            return std::nullopt;
        }
        db.columns.removeAt(ci);
        for (QStringList &r : db.rows) {
            r.removeAt(ci);
        }
        renameInView(db.view, colName, std::nullopt);
    } else if (type == u"renameColumn"_s) {
        static const QRegularExpression spaces(u"\\s+"_s);
        const QString name = jsStringOrEmpty(op.value(u"name"_s)).replace(spaces, u" "_s).trimmed();
        if (ci < 0 || name.isEmpty() || (name != colName && colIndex(db, name) >= 0)) {
            return std::nullopt;
        }
        db.columns[ci].name = name;
        renameInView(db.view, colName, name);
    } else if (type == u"moveColumn"_s) {
        const int to = intOf(u"to"_s, &ok);
        if (ci < 0 || !ok || to < 0 || to >= db.columns.size()) {
            return std::nullopt;
        }
        db.columns.move(ci, to);
        for (QStringList &r : db.rows) {
            r.move(ci, to);
        }
    } else if (type == u"columnType"_s) {
        const QString to = op.value(u"colType"_s).toString();
        if (ci < 0 || !types().contains(to)) {
            return std::nullopt;
        }
        Column &col = db.columns[ci];
        for (QStringList &r : db.rows) {
            r[ci] = convert(r[ci], col.type, to);
        }
        col.type = to;
        col.options.clear();
        if (to == u"select"_s) {
            if (op.value(u"options"_s).isArray()) {
                for (const auto &o : op.value(u"options"_s).toArray()) {
                    col.options << jsString(o);
                }
            } else {
                for (const QStringList &r : std::as_const(db.rows)) {
                    if (!r[ci].isEmpty() && !col.options.contains(r[ci])) {
                        col.options << r[ci];
                    }
                }
            }
        }
        db.view.filter = dropBadConditions(db.view.filter, col.name, to);
    } else if (type == u"options"_s) {
        if (ci < 0 || db.columns[ci].type != u"select"_s || !op.value(u"options"_s).isArray()) {
            return std::nullopt;
        }
        QStringList opts;
        for (const auto &o : op.value(u"options"_s).toArray()) {
            const QString s = jsString(o).trimmed();
            if (!s.isEmpty() && !opts.contains(s)) {
                opts << s;
            }
        }
        db.columns[ci].options = opts;
    } else if (type == u"columnWidths"_s) {
        const QJsonObject widths = op.value(u"widths"_s).toObject();
        bool known = false;
        for (Column &c : db.columns) {
            if (widths.contains(c.name)) {
                c.width = cleanWidth(widths.value(c.name));
                known = true;
            }
        }
        if (!known) {
            return std::nullopt;
        }
    } else if (type == u"view"_s) {
        db.view = viewFromJson(op.value(u"view"_s));
        for (const QString &name : viewColumns(db.view)) {
            if (colIndex(db, name) < 0) {
                renameInView(db.view, name, std::nullopt);
            }
        }
    } else {
        return std::nullopt;
    }
    return replaceBlock(body, db);
}

bool testCondition(const Database &db, const QStringList &row, const QJsonObject &cond)
{
    const int k = colIndex(db, cond.value(u"col"_s).toString());
    if (k < 0) {
        return true;
    }
    const QString type = db.columns[k].type;
    const QString v = row.value(k);
    const QString want = cond.value(u"value"_s).toString();
    const QString op = cond.value(u"op"_s).toString();
    if (op == u"empty"_s) {
        return isEmptyValue(type, v);
    }
    if (op == u"not_empty"_s) {
        return !isEmptyValue(type, v);
    }
    if (type == u"checkbox"_s) {
        return op == u"is"_s ? isChecked(v) == isChecked(want) : true;
    }
    if (type == u"number"_s) {
        if (!isNumber(want)) {
            return true;
        }
        if (isEmptyValue(type, v)) {
            return op == u"ne"_s;
        }
        const double a = v.toDouble();
        const double b = want.toDouble();
        if (op == u"eq"_s) return a == b;
        if (op == u"ne"_s) return a != b;
        if (op == u"lt"_s) return a < b;
        if (op == u"lte"_s) return a <= b;
        if (op == u"gt"_s) return a > b;
        if (op == u"gte"_s) return a >= b;
        return true;
    }
    if (type == u"date"_s) {
        if (!isDate(want)) {
            return true;
        }
        if (isEmptyValue(type, v)) {
            return false;
        }
        if (op == u"is"_s) return v == want;
        if (op == u"before"_s) return v < want;
        if (op == u"after"_s) return v > want;
        if (op == u"on_or_before"_s) return v <= want;
        if (op == u"on_or_after"_s) return v >= want;
        return true;
    }
    if (type == u"select"_s) {
        if (op == u"is"_s) return v == want;
        if (op == u"is_not"_s) return v != want;
        return true;
    }
    const QString lv = v.toLower();
    const QString lw = want.toLower();
    if (op == u"contains"_s) return lv.contains(lw);
    if (op == u"not_contains"_s) return !lv.contains(lw);
    if (op == u"is"_s) return lv == lw;
    if (op == u"is_not"_s) return lv != lw;
    return true;
}

double compareValues(const Column &col, const QString &a, const QString &b)
{
    if (col.type == u"checkbox"_s) {
        return int(isChecked(a)) - int(isChecked(b));
    }
    if (col.type == u"number"_s) {
        return a.toDouble() - b.toDouble();
    }
    if (col.type == u"select"_s) {
        const qsizetype ia = col.options.indexOf(a);
        const qsizetype ib = col.options.indexOf(b);
        if (ia >= 0 || ib >= 0) {
            const double inf = std::numeric_limits<double>::infinity();
            return (ia < 0 ? inf : double(ia)) - (ib < 0 ? inf : double(ib));
        }
    }
    const QString la = a.toLower();
    const QString lb = b.toLower();
    return la < lb ? -1 : la > lb ? 1 : a < b ? -1 : a > b ? 1 : 0;
}

double cmpEmptyLast(const Column &col, const QString &a, const QString &b, bool desc)
{
    const bool ea = isEmptyValue(col.type, a);
    const bool eb = isEmptyValue(col.type, b);
    if (ea || eb) {
        return ea == eb ? 0 : ea ? 1 : -1;
    }
    const double c = compareValues(col, a, b);
    return desc ? -c : c;
}
}

QStringList types()
{
    return {u"text"_s, u"number"_s, u"select"_s, u"date"_s, u"checkbox"_s};
}

QStringList operators(const QString &type)
{
    if (type == u"number"_s) {
        return {u"eq"_s, u"ne"_s, u"lt"_s, u"lte"_s, u"gt"_s, u"gte"_s, u"empty"_s, u"not_empty"_s};
    }
    if (type == u"select"_s) {
        return {u"is"_s, u"is_not"_s, u"empty"_s, u"not_empty"_s};
    }
    if (type == u"date"_s) {
        return {u"is"_s, u"before"_s, u"after"_s, u"on_or_before"_s, u"on_or_after"_s, u"empty"_s, u"not_empty"_s};
    }
    if (type == u"checkbox"_s) {
        return {u"is"_s};
    }
    return {u"contains"_s, u"not_contains"_s, u"is"_s, u"is_not"_s, u"empty"_s, u"not_empty"_s};
}

QString stringify(const QJsonValue &v)
{
    switch (v.type()) {
    case QJsonValue::Null:
    case QJsonValue::Undefined:
        return u"null"_s;
    case QJsonValue::String:
        return jsonString(v.toString());
    case QJsonValue::Double:
        return numberString(v.toDouble());
    case QJsonValue::Bool:
        return v.toBool() ? u"true"_s : u"false"_s;
    case QJsonValue::Array: {
        QStringList parts;
        for (const auto &x : v.toArray()) {
            parts << stringify(x);
        }
        return u'[' + parts.join(u',') + u']';
    }
    case QJsonValue::Object: {
        const QJsonObject o = v.toObject();
        QStringList keys = o.keys();
        std::sort(keys.begin(), keys.end());
        QStringList parts;
        for (const QString &k : std::as_const(keys)) {
            parts << jsonString(k) + u':' + stringify(o.value(k));
        }
        return u'{' + parts.join(u',') + u'}';
    }
    }
    return u"null"_s;
}

QStringList splitRow(const QString &line)
{
    QString s = line.trimmed();
    if (s.startsWith(u'|')) {
        s = s.mid(1);
    }
    if (s.endsWith(u'|') && !s.endsWith(u"\\|"_s)) {
        s.chop(1);
    }
    QStringList cells;
    QString cur;
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s[i] == u'\\' && i + 1 < s.size() && s[i + 1] == u'|') {
            cur += u'|';
            ++i;
        } else if (s[i] == u'|') {
            cells << cur.trimmed();
            cur.clear();
        } else {
            cur += s[i];
        }
    }
    cells << cur.trimmed();
    return cells;
}

bool isChecked(const QString &value)
{
    static const QRegularExpression box(u"^\\[[xX]\\]$"_s);
    const QString t = value.trimmed();
    return box.match(t).hasMatch() || t.toLower() == u"true"_s;
}

QString normalizeCell(const QString &type, const QString &value)
{
    if (type == u"checkbox"_s) {
        return isChecked(value) ? u"[x]"_s : u"[ ]"_s;
    }
    QString s = value;
    s.replace(newlineRe(), u" "_s);
    return s.trimmed();
}

View viewFromJson(const QJsonValue &value)
{
    View view;
    const QJsonObject v = value.toObject();
    for (auto it = v.begin(); it != v.end(); ++it) {
        if (it.key() != u"filter"_s && it.key() != u"sort"_s && it.key() != u"group"_s) {
            view.extra.insert(it.key(), it.value());
        }
    }
    for (const auto &s : v.value(u"sort"_s).toArray()) {
        const QJsonObject so = s.toObject();
        if (s.isObject() && so.value(u"col"_s).isString()) {
            view.sort << QJsonObject{{u"col"_s, so.value(u"col"_s)}, {u"dir"_s, so.value(u"dir"_s).toString() == u"desc"_s ? u"desc"_s : u"asc"_s}};
        }
    }
    for (const auto &g : v.value(u"group"_s).toArray()) {
        if (g.isString()) {
            view.group << g.toString();
        }
    }
    view.filter = cleanFilter(v.value(u"filter"_s));
    return view;
}

QJsonObject viewToJson(const View &view)
{
    QJsonObject out = view.extra;
    out[u"filter"_s] = view.filter;
    out[u"sort"_s] = view.sort;
    out[u"group"_s] = QJsonArray::fromStringList(view.group);
    return out;
}

QList<Database> findBlocks(const QString &body)
{
    static const QRegularExpression fenceRe(u"^ {0,3}(`{3,}|~{3,})(.*)$"_s);
    const QStringList lines = QString(body).replace(u"\r\n"_s, u"\n"_s).split(u'\n');
    QList<Database> blocks;
    QChar fence;
    qsizetype fenceLength = 0;
    for (int i = 0; i < lines.size(); ++i) {
        const auto f = fenceRe.match(lines[i]);
        if (!fence.isNull()) {
            if (f.hasMatch() && f.captured(1).at(0) == fence && f.captured(1).size() >= fenceLength && f.captured(2).trimmed().isEmpty()) {
                fence = QChar();
            }
            continue;
        }
        if (f.hasMatch() && !(f.captured(1).at(0) == u'`' && f.captured(2).contains(u'`'))) {
            fence = f.captured(1).at(0);
            fenceLength = f.captured(1).size();
            continue;
        }
        if (auto db = parseBlockAt(lines, i)) {
            blocks << *db;
            i = db->end - 1;
        }
    }
    return blocks;
}

std::optional<Database> locate(const QString &body, int line)
{
    for (const Database &db : findBlocks(body)) {
        if (line >= db.start && line < db.end) {
            return db;
        }
    }
    return std::nullopt;
}

std::optional<Database> parse(const QString &markdown)
{
    const auto blocks = findBlocks(markdown);
    return blocks.isEmpty() ? std::nullopt : std::optional<Database>(blocks.first());
}

QStringList serialize(const Database &db)
{
    QJsonObject columns;
    for (const Column &c : db.columns) {
        QJsonObject o{{u"type"_s, c.type}};
        if (c.type == u"select"_s) {
            o[u"options"_s] = QJsonArray::fromStringList(c.options);
        }
        if (c.width > 0) {
            o[u"width"_s] = c.width;
        }
        columns[c.name] = o;
    }
    QJsonObject view = db.view.extra;
    if (db.view.filter.isObject()) {
        const QJsonObject f = db.view.filter.toObject();
        if (!f.value(filterKey(f)).toArray().isEmpty()) {
            view[u"filter"_s] = f;
        }
    }
    if (!db.view.sort.isEmpty()) {
        view[u"sort"_s] = db.view.sort;
    }
    if (!db.view.group.isEmpty()) {
        view[u"group"_s] = QJsonArray::fromStringList(db.view.group);
    }
    QJsonObject meta = db.extra;
    meta[u"columns"_s] = columns;
    meta[u"view"_s] = view;

    auto row = [](const QStringList &cells) {
        QStringList out;
        for (const QString &c : cells) {
            out << escapeCell(c);
        }
        return u"| "_s + out.join(u" | "_s) + u" |"_s;
    };
    QStringList names;
    QStringList delims;
    for (const Column &c : db.columns) {
        names << c.name;
        delims << (c.type == u"number"_s ? u"---:"_s : u"---"_s);
    }
    QStringList lines{u"<!-- marknote-db "_s + stringify(meta) + u" -->"_s, row(names), u"| "_s + delims.join(u" | "_s) + u" |"_s};
    for (const QStringList &r : db.rows) {
        QStringList cells;
        for (int k = 0; k < db.columns.size(); ++k) {
            cells << normalizeCell(db.columns[k].type, r.value(k));
        }
        lines << row(cells);
    }
    return lines;
}

QString newBlock()
{
    Database db;
    db.columns = {Column{u"Name"_s, u"text"_s, {}}, Column{u"Status"_s, u"select"_s, {u"To do"_s, u"Doing"_s, u"Done"_s}}, Column{u"Date"_s, u"date"_s, {}}};
    db.rows = {QStringList{QString(), QString(), QString()}};
    return serialize(db).join(u'\n');
}

std::optional<QString> apply(const QString &body, const QJsonObject &op)
{
    if (!body.contains(u"\r\n"_s)) {
        return applyLf(body, op);
    }
    const auto out = applyLf(QString(body).replace(u"\r\n"_s, u"\n"_s), op);
    return out ? std::optional<QString>(QString(*out).replace(u'\n', u"\r\n"_s)) : std::nullopt;
}

bool matches(const Database &db, const QStringList &row, const QJsonValue &filter)
{
    if (!filter.isObject()) {
        return true;
    }
    const QJsonObject f = filter.toObject();
    const bool isAnd = f.contains(u"and"_s);
    const QJsonArray items = f.value(isAnd ? u"and"_s : u"or"_s).toArray();
    if (items.isEmpty()) {
        return true;
    }
    for (const auto &c : items) {
        const bool ok = isGroup(c) ? matches(db, row, c) : testCondition(db, row, c.toObject());
        if (isAnd && !ok) {
            return false;
        }
        if (!isAnd && ok) {
            return true;
        }
    }
    return isAnd;
}

QJsonObject query(const Database &db, const View &view)
{
    QList<int> rows;
    for (int i = 0; i < db.rows.size(); ++i) {
        if (matches(db, db.rows[i], view.filter)) {
            rows << i;
        }
    }
    struct Level {
        int k;
        bool desc;
    };
    QList<Level> sorts;
    for (const auto &s : view.sort) {
        const QJsonObject so = s.toObject();
        const int k = colIndex(db, so.value(u"col"_s).toString());
        if (k >= 0) {
            sorts << Level{k, so.value(u"dir"_s).toString() == u"desc"_s};
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) {
        for (const Level &s : sorts) {
            const double c = cmpEmptyLast(db.columns[s.k], db.rows[a][s.k], db.rows[b][s.k], s.desc);
            if (c != 0) {
                return c < 0;
            }
        }
        return a < b;
    });
    QList<int> levels;
    for (const QString &g : view.group) {
        const int k = colIndex(db, g);
        if (k >= 0) {
            levels << k;
        }
    }
    std::function<QJsonObject(const QList<int> &, int)> group = [&](const QList<int> &list, int depth) -> QJsonObject {
        if (depth >= levels.size()) {
            QJsonArray out;
            for (int i : list) {
                out << i;
            }
            return QJsonObject{{u"rows"_s, out}};
        }
        const int k = levels[depth];
        const Column &col = db.columns[k];
        QStringList keys;
        QHash<QString, QList<int>> by;
        for (int i : list) {
            const QString v = db.rows[i][k];
            const QString key = isEmptyValue(col.type, v) ? QString() : v;
            if (!by.contains(key)) {
                keys << key;
            }
            by[key] << i;
        }
        std::stable_sort(keys.begin(), keys.end(), [&](const QString &a, const QString &b) {
            return cmpEmptyLast(col, a, b, false) < 0;
        });
        QJsonArray groups;
        for (const QString &key : std::as_const(keys)) {
            QJsonObject g = group(by.value(key), depth + 1);
            g[u"col"_s] = col.name;
            g[u"value"_s] = key;
            g[u"count"_s] = by.value(key).size();
            groups << g;
        }
        return QJsonObject{{u"groups"_s, groups}};
    };
    return group(rows, 0);
}
}

DatabaseHelper::DatabaseHelper(QObject *parent)
    : QObject(parent)
{
}

QVariantMap DatabaseHelper::parse(const QString &markdown) const
{
    const auto db = DatabaseBlock::parse(markdown);
    if (!db) {
        return {};
    }
    QVariantList columns;
    for (const auto &c : db->columns) {
        columns << QVariantMap{{u"name"_s, c.name}, {u"type"_s, c.type}, {u"options"_s, c.options}, {u"width"_s, c.width}};
    }
    QVariantList rows;
    for (const QStringList &r : db->rows) {
        rows << QVariant(r);
    }
    QVariantMap view = DatabaseBlock::viewToJson(db->view).toVariantMap();
    view[u"filter"_s] = db->view.filter.isObject() ? db->view.filter.toVariant() : QVariant::fromValue(QVariantMap{{u"and"_s, QVariantList()}});
    return {{u"columns"_s, columns}, {u"rows"_s, rows}, {u"view"_s, view}};
}

QVariantMap DatabaseHelper::query(const QString &markdown) const
{
    const auto db = DatabaseBlock::parse(markdown);
    return db ? DatabaseBlock::query(*db).toVariantMap() : QVariantMap();
}

bool DatabaseHelper::shows(const QString &markdown, int row) const
{
    const auto db = DatabaseBlock::parse(markdown);
    return db && row >= 0 && row < db->rows.size() && DatabaseBlock::matches(*db, db->rows.at(row), db->view.filter);
}

QString DatabaseHelper::run(const QString &markdown, QJsonObject op) const
{
    op[u"line"_s] = 0;
    // The block's own markdown: its marker is the first non-empty line.
    const auto db = DatabaseBlock::parse(markdown);
    if (!db) {
        return markdown;
    }
    op[u"line"_s] = db->start;
    return DatabaseBlock::apply(markdown, op).value_or(markdown);
}

QString DatabaseHelper::setCell(const QString &markdown, int row, const QString &col, const QVariant &value) const
{
    return run(markdown, {{u"type"_s, u"cell"_s}, {u"row"_s, row}, {u"col"_s, col}, {u"value"_s, QJsonValue::fromVariant(value)}});
}

QString DatabaseHelper::addRow(const QString &markdown, const QVariantMap &values) const
{
    return run(markdown, {{u"type"_s, u"addRow"_s}, {u"values"_s, QJsonObject::fromVariantMap(values)}});
}

QString DatabaseHelper::deleteRow(const QString &markdown, int row) const
{
    return run(markdown, {{u"type"_s, u"deleteRow"_s}, {u"row"_s, row}});
}

QString DatabaseHelper::insertRow(const QString &markdown, int row, bool below) const
{
    return run(markdown, {{u"type"_s, u"insertRow"_s}, {u"row"_s, row}, {u"below"_s, below}});
}

QString DatabaseHelper::duplicateRow(const QString &markdown, int row) const
{
    return run(markdown, {{u"type"_s, u"duplicateRow"_s}, {u"row"_s, row}});
}

QString DatabaseHelper::moveRow(const QString &markdown, int row, int to) const
{
    return run(markdown, {{u"type"_s, u"moveRow"_s}, {u"row"_s, row}, {u"to"_s, to}});
}

QString DatabaseHelper::addColumn(const QString &markdown, const QString &name, const QString &type) const
{
    return run(markdown, {{u"type"_s, u"addColumn"_s}, {u"name"_s, name}, {u"colType"_s, type}});
}

QString DatabaseHelper::deleteColumn(const QString &markdown, const QString &col) const
{
    return run(markdown, {{u"type"_s, u"deleteColumn"_s}, {u"col"_s, col}});
}

QString DatabaseHelper::renameColumn(const QString &markdown, const QString &col, const QString &name) const
{
    return run(markdown, {{u"type"_s, u"renameColumn"_s}, {u"col"_s, col}, {u"name"_s, name}});
}

QString DatabaseHelper::moveColumn(const QString &markdown, const QString &col, int to) const
{
    return run(markdown, {{u"type"_s, u"moveColumn"_s}, {u"col"_s, col}, {u"to"_s, to}});
}

QString DatabaseHelper::setColumnType(const QString &markdown, const QString &col, const QString &type) const
{
    return run(markdown, {{u"type"_s, u"columnType"_s}, {u"col"_s, col}, {u"colType"_s, type}});
}

QString DatabaseHelper::setOptions(const QString &markdown, const QString &col, const QStringList &options) const
{
    return run(markdown, {{u"type"_s, u"options"_s}, {u"col"_s, col}, {u"options"_s, QJsonArray::fromStringList(options)}});
}

QString DatabaseHelper::setColumnWidth(const QString &markdown, const QString &col, qreal width) const
{
    return run(markdown, {{u"type"_s, u"columnWidths"_s}, {u"widths"_s, QJsonObject{{col, width}}}});
}

QString DatabaseHelper::setView(const QString &markdown, const QVariantMap &view) const
{
    return run(markdown, {{u"type"_s, u"view"_s}, {u"view"_s, QJsonObject::fromVariantMap(view)}});
}

QStringList DatabaseHelper::types() const
{
    return DatabaseBlock::types();
}

QString DatabaseHelper::typeLabel(const QString &type) const
{
    if (type == u"number"_s) return i18nc("@item database column type", "Number");
    if (type == u"select"_s) return i18nc("@item database column type", "Select");
    if (type == u"date"_s) return i18nc("@item database column type", "Date");
    if (type == u"checkbox"_s) return i18nc("@item database column type", "Checkbox");
    return i18nc("@item database column type", "Text");
}

QString DatabaseHelper::typeIcon(const QString &type) const
{
    if (type == u"number"_s) return u"format-list-ordered"_s;
    if (type == u"select"_s) return u"view-list-details"_s;
    if (type == u"date"_s) return u"view-calendar"_s;
    if (type == u"checkbox"_s) return u"checkbox"_s;
    return u"draw-text"_s;
}

QVariantList DatabaseHelper::operators(const QString &type) const
{
    static const QHash<QString, KLocalizedString> labels{
        {u"contains"_s, ki18nc("@item filter operator", "contains")},
        {u"not_contains"_s, ki18nc("@item filter operator", "does not contain")},
        {u"is"_s, ki18nc("@item filter operator", "is")},
        {u"is_not"_s, ki18nc("@item filter operator", "is not")},
        {u"empty"_s, ki18nc("@item filter operator", "is empty")},
        {u"not_empty"_s, ki18nc("@item filter operator", "is not empty")},
        {u"eq"_s, ki18nc("@item filter operator", "=")},
        {u"ne"_s, ki18nc("@item filter operator", "≠")},
        {u"lt"_s, ki18nc("@item filter operator", "<")},
        {u"lte"_s, ki18nc("@item filter operator", "≤")},
        {u"gt"_s, ki18nc("@item filter operator", ">")},
        {u"gte"_s, ki18nc("@item filter operator", "≥")},
        {u"before"_s, ki18nc("@item filter operator", "is before")},
        {u"after"_s, ki18nc("@item filter operator", "is after")},
        {u"on_or_before"_s, ki18nc("@item filter operator", "is on or before")},
        {u"on_or_after"_s, ki18nc("@item filter operator", "is on or after")},
    };
    QVariantList out;
    for (const QString &op : DatabaseBlock::operators(type)) {
        out << QVariantMap{{u"value"_s, op}, {u"label"_s, labels.value(op).toString()}};
    }
    return out;
}

bool DatabaseHelper::takesValue(const QString &op) const
{
    return op != u"empty"_s && op != u"not_empty"_s;
}

bool DatabaseHelper::isChecked(const QString &value) const
{
    return DatabaseBlock::isChecked(value);
}

int DatabaseHelper::conditionCount(const QVariant &filter) const
{
    std::function<int(const QJsonValue &)> count = [&](const QJsonValue &f) {
        const QJsonObject o = f.toObject();
        int n = 0;
        for (const auto &c : o.value(o.contains(u"and"_s) ? u"and"_s : u"or"_s).toArray()) {
            const QJsonObject co = c.toObject();
            n += co.contains(u"and"_s) || co.contains(u"or"_s) ? count(c) : 1;
        }
        return n;
    };
    return count(QJsonValue::fromVariant(filter));
}

QString DatabaseHelper::newBlock() const
{
    return DatabaseBlock::newBlock();
}

namespace DatabaseBlock
{
QString pastedDate(const QString &value)
{
    const QString v = value.trimmed();
    static const QStringList formats{u"yyyy-MM-dd"_s, u"yyyy/MM/dd"_s, u"yyyy.MM.dd"_s, u"M/d/yyyy"_s, u"d.M.yyyy"_s,
                                     u"MMM d, yyyy"_s, u"MMMM d, yyyy"_s, u"d MMM yyyy"_s, u"d MMMM yyyy"_s};
    for (const QString &f : formats) {
        const QDate d = QDate::fromString(v, f);
        if (d.isValid()) {
            return d.toString(u"yyyy-MM-dd"_s);
        }
    }
    return v;
}

std::optional<QString> pasteRange(const QString &body, int line, const QList<int> &displayedRows, int start, const QString &col, const QString &text,
                                  const QJsonObject &prefill)
{
    const auto located = locate(body, line);
    if (!located) {
        return std::nullopt;
    }
    QStringList columns;
    QStringList types;
    for (const Column &c : located->columns) {
        columns << c.name;
        types << c.type;
    }
    const int firstCol = columns.indexOf(col);
    if (firstCol < 0 || start < 0) {
        return std::nullopt;
    }
    QString t = text;
    t.replace(u"\r\n"_s, u"\n"_s);
    while (t.endsWith(u'\n')) {
        t.chop(1);
    }
    const QStringList lines = t.split(u'\n');
    QString out = body;
    int rowCount = located->rows.size();
    for (int i = 0; i < lines.size(); ++i) {
        int row;
        if (start + i < displayedRows.size()) {
            row = displayedRows[start + i];
        } else {
            QJsonObject add{{u"type"_s, u"addRow"_s}, {u"line"_s, line}, {u"values"_s, prefill}};
            const auto added = apply(out, add);
            if (!added) {
                return std::nullopt;
            }
            out = *added;
            row = rowCount++;
        }
        const QStringList values = lines[i].split(u'\t');
        for (int j = 0; j < values.size() && firstCol + j < columns.size(); ++j) {
            const int k = firstCol + j;
            static const QRegularExpression tickRe(u"^(\\[[xX]\\]|x|yes|y|true|1|done|✓|✔)$"_s, QRegularExpression::CaseInsensitiveOption);
            QString value = values[j].trimmed();
            if (types[k] == u"date"_s) {
                value = pastedDate(value);
            } else if (types[k] == u"checkbox"_s) {
                value = tickRe.match(value).hasMatch() ? u"[x]"_s : u"[ ]"_s;
            }
            QJsonObject op{{u"type"_s, u"cell"_s}, {u"line"_s, line}, {u"row"_s, row}, {u"col"_s, columns[k]}, {u"value"_s, value}};
            if (const auto next = apply(out, op)) {
                out = *next;
            }
        }
    }
    return out;
}
}

QString DatabaseHelper::pasteRange(const QString &markdown, const QVariantList &displayedRows, int start, const QString &col, const QString &text,
                                   const QVariantMap &prefill) const
{
    const auto db = DatabaseBlock::parse(markdown);
    if (!db) {
        return markdown;
    }
    QList<int> rows;
    for (const QVariant &r : displayedRows) {
        rows << r.toInt();
    }
    return DatabaseBlock::pasteRange(markdown, db->start, rows, start, col, text, QJsonObject::fromVariantMap(prefill)).value_or(markdown);
}

bool DatabaseHelper::isMultiCell(const QString &text) const
{
    QString t = text;
    while (t.endsWith(u'\n') || t.endsWith(u'\r')) {
        t.chop(1);
    }
    return t.contains(u'\t') || t.contains(u'\n');
}

QString DatabaseHelper::clipboardText() const
{
    return QGuiApplication::clipboard()->text();
}

void DatabaseHelper::copyText(const QString &text) const
{
    QGuiApplication::clipboard()->setText(text);
}
