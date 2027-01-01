// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <optional>

/// Database blocks (docs/database.md): a Markdown table with typed columns and
/// a saved view (nested filters, sorts, group-bys) in a JSON comment above it.
/// A port of web/src/database.js, checked against the same fixtures
/// (src/autotests/data/database.json).
namespace DatabaseBlock
{
struct Column {
    QString name;
    QString type = QStringLiteral("text"); ///< text, number, select, date or checkbox
    QStringList options; ///< select: the choices, in order
    int width = 0; ///< in pixels at the normal size of text; 0: as wide as its type is
};
/// What a column can be resized to.
constexpr int MinColumnWidth = 40;
constexpr int MaxColumnWidth = 2000;

struct View {
    QJsonValue filter; ///< {"and": [...]} or {"or": [...]}, nested; null when none
    QJsonArray sort; ///< [{col, dir}]
    QStringList group; ///< column names, outermost first
    QJsonObject extra; ///< other keys, kept as they are
};

struct Database {
    int start = 0; ///< marker line
    int end = 0; ///< one past the last table row
    QList<Column> columns;
    QList<QStringList> rows; ///< cell values, one per column, in file order
    View view;
    QJsonObject extra; ///< other keys of the JSON, kept as they are
};

/// The column types, in menu order.
QStringList types();
/// The filter operators for a column type.
QStringList operators(const QString &type);

/// JSON as both apps write it: keys sorted, no spaces, "<" and ">" escaped.
QString stringify(const QJsonValue &value);
/// Splits a table row into cells ("\|" is a pipe inside a cell).
QStringList splitRow(const QString &line);
/// A cell value as stored (checkboxes as "[x]"/"[ ]", one line).
QString normalizeCell(const QString &type, const QString &value);
bool isChecked(const QString &value);

QList<Database> findBlocks(const QString &body);
std::optional<Database> locate(const QString &body, int line);
/// The first block of @p markdown (a block's own markdown, as the desktop holds it).
std::optional<Database> parse(const QString &markdown);
QStringList serialize(const Database &db);
/// Markdown for a new block.
QString newBlock();

/// Applies an operation ({type, line, ...}, as in web/src/database.js) to the
/// block containing op.line. Returns the new body, or nothing when it does not apply.
std::optional<QString> apply(const QString &body, const QJsonObject &op);

/// Pastes @p text (tab-separated columns, one row per line, as copied from a
/// spreadsheet) into the block starting on @p line: the first value goes to
/// row @p displayedRows[@p start], column @p col; further lines go to the next
/// displayed rows (new rows, with @p prefill, past the end) and further values
/// to the columns on the right (extra ones are dropped). Dates in other common
/// forms are written as YYYY-MM-DD. Returns the new body, or nullopt.
std::optional<QString> pasteRange(const QString &body, int line, const QList<int> &displayedRows, int start, const QString &col, const QString &text,
                                  const QJsonObject &prefill = {});

/// A pasted date as YYYY-MM-DD when it is one (also "2026/12/01", "12/1/2026", "Dec 1, 2026"…), else as given.
QString pastedDate(const QString &value);

/// Whether a row passes a filter tree.
bool matches(const Database &db, const QStringList &row, const QJsonValue &filter);
/// Runs a view: {rows: [...]} or {groups: [{col, value, count, rows | groups}]}.
QJsonObject query(const Database &db, const View &view);
inline QJsonObject query(const Database &db)
{
    return query(db, db.view);
}
/// Reads a view from JSON ({filter, sort, group}), cleaned up as when a block is read.
View viewFromJson(const QJsonValue &value);
QJsonObject viewToJson(const View &view);
}

/// What the database block delegate needs from the core, for QML. Every edit
/// takes the block's markdown (the marker line first) and returns the new one
/// (the same markdown when the edit does not apply).
class DatabaseHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(int minColumnWidth READ minColumnWidth CONSTANT)
    Q_PROPERTY(int maxColumnWidth READ maxColumnWidth CONSTANT)

public:
    explicit DatabaseHelper(QObject *parent = nullptr);

    int minColumnWidth() const
    {
        return DatabaseBlock::MinColumnWidth;
    }
    int maxColumnWidth() const
    {
        return DatabaseBlock::MaxColumnWidth;
    }

    /// {columns: [{name, type, options, width}], rows: [[...]], view: {filter, sort, group}}; empty when not a block.
    Q_INVOKABLE QVariantMap parse(const QString &markdown) const;
    /// The saved view run: {rows: [...]} or {groups: [{col, value, count, rows | groups}]}.
    Q_INVOKABLE QVariantMap query(const QString &markdown) const;

    /// Whether row @p row (its number in the file) is one that the view shows.
    Q_INVOKABLE bool shows(const QString &markdown, int row) const;
    Q_INVOKABLE QString setCell(const QString &markdown, int row, const QString &col, const QVariant &value) const;
    Q_INVOKABLE QString addRow(const QString &markdown, const QVariantMap &values) const;
    Q_INVOKABLE QString deleteRow(const QString &markdown, int row) const;
    /// An empty row above (or below) row @p row.
    Q_INVOKABLE QString insertRow(const QString &markdown, int row, bool below) const;
    /// A copy of row @p row, right below it.
    Q_INVOKABLE QString duplicateRow(const QString &markdown, int row) const;
    Q_INVOKABLE QString moveRow(const QString &markdown, int row, int to) const;
    Q_INVOKABLE QString addColumn(const QString &markdown, const QString &name, const QString &type) const;
    Q_INVOKABLE QString deleteColumn(const QString &markdown, const QString &col) const;
    Q_INVOKABLE QString renameColumn(const QString &markdown, const QString &col, const QString &name) const;
    Q_INVOKABLE QString moveColumn(const QString &markdown, const QString &col, int to) const;
    Q_INVOKABLE QString setColumnType(const QString &markdown, const QString &col, const QString &type) const;
    Q_INVOKABLE QString setOptions(const QString &markdown, const QString &col, const QStringList &options) const;
    /// @p width in pixels at the normal size of text; 0: as wide as its type is.
    Q_INVOKABLE QString setColumnWidth(const QString &markdown, const QString &col, qreal width) const;
    Q_INVOKABLE QString setView(const QString &markdown, const QVariantMap &view) const;
    /// Pastes tab/newline-separated @p text from displayed row @p start, column @p col (see DatabaseBlock::pasteRange).
    Q_INVOKABLE QString pasteRange(const QString &markdown, const QVariantList &displayedRows, int start, const QString &col, const QString &text,
                                   const QVariantMap &prefill) const;
    /// Whether @p text holds more than one cell (a tab or a line break).
    Q_INVOKABLE bool isMultiCell(const QString &text) const;
    /// The clipboard's text, and copying text to it.
    Q_INVOKABLE QString clipboardText() const;
    Q_INVOKABLE void copyText(const QString &text) const;

    Q_INVOKABLE QStringList types() const;
    Q_INVOKABLE QString typeLabel(const QString &type) const;
    Q_INVOKABLE QString typeIcon(const QString &type) const;
    /// [{value, label}] filter operators for a column type.
    Q_INVOKABLE QVariantList operators(const QString &type) const;
    /// Whether an operator takes a value (not "empty"/"not_empty").
    Q_INVOKABLE bool takesValue(const QString &op) const;
    Q_INVOKABLE bool isChecked(const QString &value) const;
    /// Number of conditions in a filter tree.
    Q_INVOKABLE int conditionCount(const QVariant &filter) const;
    Q_INVOKABLE QString newBlock() const;

private:
    QString run(const QString &markdown, QJsonObject op) const;
};
