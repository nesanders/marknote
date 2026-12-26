// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

/// CSV files as Markdown tables and database blocks (docs/attachments.md, "CSV
/// files"). A port of web/src/csv.js, checked against the same cases
/// (src/autotests/data/csv.json).
namespace Csv
{
/// More does not fit a note: every edit of it would take long.
constexpr int MaxRows = 2000;
constexpr int MaxColumns = 200;
constexpr int MaxCells = 40000;
constexpr qint64 MaxBytes = 8 * 1024 * 1024;

bool isCsvName(const QString &fileName);

/// The text of a file: UTF-8, UTF-16 with its mark, or else Windows-1252 (Excel's).
QString decode(const QByteArray &data);

enum class Kind {
    Table,
    Database,
};

struct Converted {
    QString markdown;
    int rows = 0;
    int columns = 0;
};
/// Nothing, and why in @p error (for the user), when it cannot be done.
std::optional<Converted> convert(const QByteArray &data, const QString &fileName, Kind kind, QString *error = nullptr);
}
