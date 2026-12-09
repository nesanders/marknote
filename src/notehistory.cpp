// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "notehistory.h"

#include "notemetadata/frontmatter.h"

#include <marknotesettings.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>
#include <QUrl>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace NoteHistory
{
namespace
{
QMutex s_mutex;
QString s_root;

QString hashOf(const QString &text, int length = 16)
{
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex().left(length));
}

QString clean(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

QString idOf(const QString &plain)
{
    const FrontMatter::Split s = FrontMatter::split(plain);
    if (!s.present) {
        return {};
    }
    const QString id = FrontMatter::value(s.raw, u"id"_s).toString().trimmed();
    // Used as a folder name: only what a ULID (or a sane id) is made of.
    for (const QChar c : id) {
        if (!c.isLetterOrNumber() && c != u'-' && c != u'_') {
            return {};
        }
    }
    return id.left(64);
}

QString notebookDir(const QString &notebook)
{
    return storeRoot() + u'/' + hashOf(clean(notebook));
}

QString pathKey(const QString &notebook, const QString &notePath)
{
    return u"p-"_s + hashOf(QDir(clean(notebook)).relativeFilePath(clean(notePath)), 24);
}

QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QFile::ReadOnly) ? f.readAll() : QByteArray();
}

QList<Entry> entriesIn(const QString &dir)
{
    QList<Entry> out;
    const QFileInfoList files = QDir(dir).entryInfoList({u"*.md"_s}, QDir::Files, QDir::Name | QDir::Reversed);
    for (const QFileInfo &info : files) {
        // "20261209T101500123_edit.md" (an optional "-2" before the reason when two share a time)
        const QString name = info.completeBaseName();
        const qsizetype us = name.indexOf(u'_');
        if (us < 0) {
            continue;
        }
        QString stamp = name.left(us);
        if (const qsizetype dash = stamp.indexOf(u'-'); dash >= 0) {
            stamp = stamp.left(dash);
        }
        QDateTime time = QDateTime::fromString(stamp, u"yyyyMMddTHHmmsszzz"_s);
        if (!time.isValid()) {
            continue;
        }
        time.setTimeZone(QTimeZone::UTC);
        out.append({info.absoluteFilePath(), time, name.mid(us + 1), info.size()});
    }
    std::stable_sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) {
        return a.time > b.time;
    });
    return out;
}

void prune(const QString &dir, const QDateTime &now)
{
    const QList<Entry> entries = entriesIn(dir);
    const QDateTime oldest = now.addDays(-MaxAgeDays);
    for (int i = 0; i < entries.size(); ++i) {
        if (i >= MaxVersions || (i >= KeepAlways && entries.at(i).time < oldest)) {
            QFile::remove(entries.at(i).file);
        }
    }
}
} // namespace

QString storeRoot()
{
    QMutexLocker lock(&s_mutex);
    if (s_root.isEmpty()) {
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + u"/history"_s;
    }
    return s_root;
}

void setStoreRoot(const QString &path)
{
    QMutexLocker lock(&s_mutex);
    s_root = path;
}

bool isEncryptedNotebook(const QString &notebook)
{
    return QFile::exists(notebook + u"/.marknote/vault.json"_s);
}

QString notebookOf(const QString &notePath)
{
    const QString path = clean(notePath);
    // An encrypted notebook has a vault file at its root.
    QString dir = QFileInfo(path).absolutePath();
    for (int depth = 0; depth < 64 && dir.size() > 1; ++depth) {
        if (isEncryptedNotebook(dir)) {
            return dir;
        }
        const QString parent = QFileInfo(dir).absolutePath();
        if (parent == dir) {
            break;
        }
        dir = parent;
    }
    QString storage = Config::self()->storage();
    if (storage.startsWith(u"file://"_s)) {
        storage = QUrl(storage).toLocalFile();
    }
    storage = storage.isEmpty() ? QString() : QDir::cleanPath(storage);
    if (!storage.isEmpty() && path.startsWith(storage + u'/')) {
        const QString rest = path.mid(storage.size() + 1);
        const qsizetype slash = rest.indexOf(u'/');
        if (slash > 0) {
            return storage + u'/' + rest.left(slash);
        }
    }
    return QFileInfo(path).absolutePath();
}

std::optional<QString> plainText(const QByteArray &raw, const std::optional<VaultCrypto::Key> &key, QString *error)
{
    const QString text = QString::fromUtf8(raw);
    if (!VaultCrypto::isEncryptedNote(text)) {
        return text;
    }
    if (!key) {
        if (error) {
            *error = u"The notebook is locked."_s;
        }
        return std::nullopt;
    }
    return VaultCrypto::decryptNote(text, *key, error);
}

bool snapshot(const QString &notePath, const QByteArray &previousRaw, const Options &options)
{
    if (previousRaw.isEmpty()) {
        return false;
    }
    const QString notebook = options.notebook.isEmpty() ? notebookOf(notePath) : clean(options.notebook);
    const bool encryptedNotebook = isEncryptedNotebook(notebook);
    const bool envelope = VaultCrypto::isEncryptedNote(QString::fromUtf8(previousRaw));

    // What is stored: never the plain text of an encrypted notebook.
    QByteArray stored = previousRaw;
    if (encryptedNotebook && !envelope) {
        if (!options.key) {
            return false;
        }
        stored = VaultCrypto::encryptNote(QString::fromUtf8(previousRaw), *options.key).toUtf8();
    }
    const std::optional<QString> plain = plainText(previousRaw, options.key);

    QString id = options.id;
    if (id.isEmpty() && plain) {
        id = idOf(*plain);
    }
    const QString dir = notebookDir(notebook) + u'/' + (id.isEmpty() ? pathKey(notebook, notePath) : u"id-"_s + id);
    const QDateTime now = options.at.isValid() ? options.at.toUTC() : QDateTime::currentDateTimeUtc();

    const QString root = storeRoot();
    QMutexLocker lock(&s_mutex);
    const QList<Entry> existing = entriesIn(dir);
    if (!existing.isEmpty()) {
        const Entry &newest = existing.first();
        if (options.throttle && newest.reason == QLatin1String(Reason::Edit) && newest.time.secsTo(now) < EditIntervalSecs) {
            return false;
        }
        const QByteArray last = readAll(newest.file);
        if (last == stored) {
            return false;
        }
        if (plain) {
            const std::optional<QString> lastPlain = plainText(last, options.key);
            if (lastPlain && *lastPlain == *plain) {
                return false; // the same text (an envelope differs every time)
            }
        }
    }

    if (!QDir().mkpath(dir)) {
        return false;
    }
    QFile::setPermissions(root, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    const QString stamp = now.toString(u"yyyyMMddTHHmmsszzz"_s);
    QString file = dir + u'/' + stamp + u'_' + options.reason + u".md"_s;
    for (int n = 2; QFile::exists(file); ++n) {
        file = dir + u'/' + stamp + u'-' + QString::number(n) + u'_' + options.reason + u".md"_s;
    }
    QSaveFile out(file);
    if (!out.open(QFile::WriteOnly)) {
        return false;
    }
    out.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    out.write(stored);
    if (!out.commit()) {
        return false;
    }
    prune(dir, now);
    return true;
}

bool snapshotFile(const QString &notePath, const Options &options)
{
    QFile f(notePath);
    if (!f.open(QFile::ReadOnly)) {
        return false;
    }
    return snapshot(notePath, f.readAll(), options);
}

QList<Entry> list(const QString &notePath, const std::optional<VaultCrypto::Key> &key, const QString &notebookPath)
{
    const QString notebook = notebookPath.isEmpty() ? notebookOf(notePath) : clean(notebookPath);
    const QString base = notebookDir(notebook);
    QList<Entry> out;
    QStringList dirs{base + u'/' + pathKey(notebook, notePath)};
    if (const auto plain = plainText(readAll(notePath), key)) {
        if (const QString id = idOf(*plain); !id.isEmpty()) {
            dirs.prepend(base + u"/id-"_s + id);
        }
    }
    QMutexLocker lock(&s_mutex);
    for (const QString &dir : std::as_const(dirs)) {
        out += entriesIn(dir);
    }
    std::stable_sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) {
        return a.time > b.time;
    });
    return out;
}

int rewriteNotebook(const QString &notebook, const std::function<std::optional<QByteArray>(const QByteArray &)> &convert)
{
    int count = 0;
    // Merge bases of the notebook sync: content as last synced. Recreated by the next sync.
    const QFileInfoList syncFiles = QDir(clean(notebook) + u"/.marknote/sync"_s).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &info : syncFiles) {
        if (info.fileName().endsWith(u".base"_s)) {
            QDir(info.absoluteFilePath()).removeRecursively();
        }
    }
    const QString dir = notebookDir(notebook);
    QMutexLocker lock(&s_mutex);
    const QFileInfoList notes = QDir(dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &note : notes) {
        for (const Entry &e : entriesIn(note.absoluteFilePath())) {
            const QByteArray before = readAll(e.file);
            const std::optional<QByteArray> after = convert(before);
            if (!after) {
                QFile::remove(e.file);
                continue;
            }
            if (*after == before) {
                continue;
            }
            QSaveFile out(e.file);
            if (out.open(QFile::WriteOnly)) {
                out.write(*after);
                if (out.commit()) {
                    ++count;
                }
            }
        }
    }
    return count;
}

std::optional<QString> read(const Entry &entry, const std::optional<VaultCrypto::Key> &key, QString *error)
{
    QFile f(entry.file);
    if (!f.open(QFile::ReadOnly)) {
        if (error) {
            *error = f.errorString();
        }
        return std::nullopt;
    }
    return plainText(f.readAll(), key, error);
}

} // namespace NoteHistory
