// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "notemetadata.h"
#include <QClipboard>
#include <QGuiApplication>

#include "colors.h"
#include "imagelinks.h"
#include "crypto/vaults.h"

#include <KConfig>
#include <KConfigGroup>
#include <KFormat>
#include <KLocalizedString>

#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>

using namespace Qt::StringLiterals;

namespace
{
QString localPath(const QUrl &url)
{
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}

const auto desktopGroup = "Desktop Entry";
const auto emojiKey = "X-Marknote-Emoji";
}

NoteMetadata::NoteMetadata(QObject *parent)
    : QObject(parent)
{
    // Unlocking or locking a notebook changes what its notes reveal.
    connect(Vaults::instance(), &Vaults::changed, this, [this]() {
        forget({});
        m_bodyCache.clear();
        ++m_revision;
        Q_EMIT revisionChanged();
    });
}

NoteMetadata *NoteMetadata::instance()
{
    static NoteMetadata *s_instance = new NoteMetadata();
    return s_instance;
}

NoteMetadata *NoteMetadata::create(QQmlEngine *, QJSEngine *)
{
    auto *self = instance();
    QJSEngine::setObjectOwnership(self, QJSEngine::CppOwnership);
    return self;
}

int NoteMetadata::revision() const
{
    return m_revision;
}

FrontMatter::Meta NoteMetadata::metaForFile(const QString &filePath) const
{
    const QFileInfo info(filePath);
    if (!info.isFile()) {
        return {};
    }
    return metaForFile(filePath, FrontMatter::fileModified(info), info.size());
}

FrontMatter::Meta NoteMetadata::metaForFile(const QString &filePath, qint64 modified, qint64 size) const
{
    int forgotten;
    {
        QMutexLocker lock(&m_mutex);
        forgotten = m_forgotten;
        const auto it = m_cache.constFind(filePath);
        if (it != m_cache.constEnd() && it->modified == modified && it->size == size) {
            return it->meta;
        }
    }
    CacheEntry entry;
    entry.modified = modified;
    entry.size = size;
    // The head of the file is enough, whatever the note's length.
    entry.meta = FrontMatter::parse(FrontMatter::readRawFromFile(filePath));
    if (entry.meta.encrypted) {
        // Encrypted notes: their real metadata once unlocked, nothing while locked.
        entry.meta = FrontMatter::parse(FrontMatter::split(NoteIO::readText(filePath)).raw);
    }
    QMutexLocker lock(&m_mutex);
    if (forgotten == m_forgotten) { // (else its notebook may have been unlocked while it was read as locked)
        m_cache.insert(filePath, entry);
    }
    return entry.meta;
}

void NoteMetadata::forget(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    ++m_forgotten;
    if (path.isEmpty()) {
        m_cache.clear();
    } else {
        m_cache.remove(path);
    }
}

QDateTime NoteMetadata::createdForFile(const QString &filePath) const
{
    const QDateTime created = metaForFile(filePath).created;
    return created.isValid() ? created : FrontMatter::fileCreationTime(filePath);
}

QVariantMap NoteMetadata::read(const QUrl &note) const
{
    const QString path = localPath(note);
    const FrontMatter::Meta meta = metaForFile(path);
    const QDateTime created = meta.created.isValid() ? meta.created : FrontMatter::fileCreationTime(path);
    return {
        {u"id"_s, meta.id},
        {u"created"_s, created},
        {u"createdText"_s, formatCreated(created)},
        {u"icon"_s, meta.icon},
        {u"isEmoji"_s, isEmoji(meta.icon)},
        {u"tags"_s, meta.tags},
        {u"title"_s, meta.title},
    };
}

bool NoteMetadata::editFrontMatter(const QString &filePath, const std::function<QString(const QString &)> &edit)
{
    QString text;
    if (NoteIO::read(filePath, &text) != NoteIO::Status::Ok) {
        return false;
    }
    const FrontMatter::Split parts = FrontMatter::split(text);

    QString raw = parts.present ? parts.raw : FrontMatter::initialRaw(FrontMatter::fileCreationTime(filePath));
    if (FrontMatter::value(raw, u"id"_s).toString().isEmpty()) {
        raw = FrontMatter::setValue(raw, u"id"_s, FrontMatter::newId());
    }
    raw = edit(raw);

    if (!NoteIO::write(filePath, FrontMatter::join(raw, parts.body))) {
        return false;
    }
    bump(filePath);
    return true;
}

void NoteMetadata::bump(const QString &path)
{
    forget(path);
    ++m_revision;
    Q_EMIT metadataChanged(path);
    Q_EMIT revisionChanged();
}

QString NoteMetadata::imageLink(const QUrl &note, const QUrl &image, const QString &notebookPath)
{
    const QString notePath = note.isLocalFile() ? note.toLocalFile() : note.toString();
    const QString imagePath = image.isLocalFile() ? image.toLocalFile() : image.toString();
    if (!image.isLocalFile() && !image.isRelative()) {
        return image.toString(); // a web image stays a web link
    }
    const QString notebook = notebookPath.startsWith(u"file:"_s) ? QUrl(notebookPath).toLocalFile() : notebookPath;
    QString error;
    const QString link = ImageLinks::linkForNewImage(notePath, imagePath, notebook, &error);
    if (link.isEmpty()) {
        Q_EMIT statusMessage(error);
    } else {
        bump(notePath);
    }
    return link;
}

QString NoteMetadata::pastedImages(const QUrl &note, const QString &notebookPath)
{
    const QString notePath = note.isLocalFile() ? note.toLocalFile() : note.toString();
    const QString notebook = notebookPath.startsWith(u"file:"_s) ? QUrl(notebookPath).toLocalFile() : notebookPath;
    QString error;
    const QString md = ImageLinks::markdownForPastedImages(QGuiApplication::clipboard()->mimeData(), notePath, notebook, &error);
    if (!error.isEmpty()) {
        Q_EMIT statusMessage(error);
    } else if (!md.isEmpty()) {
        bump(notePath);
    }
    return md;
}

QString NoteMetadata::makeImageLinksRelative(const QString &notebookPath)
{
    const QString notebook = notebookPath.startsWith(u"file:"_s) ? QUrl(notebookPath).toLocalFile() : notebookPath;
    beginRewrite();
    const ImageLinks::Report r = ImageLinks::makeRelative(notebook);
    endRewrite(r.changedNotes);
    QString summary;
    if (r.rewritten == 0 && r.missing == 0 && r.errors.isEmpty()) {
        summary = i18n("All image links in this notebook are already relative.");
    } else {
        summary = i18np("Made 1 image link relative", "Made %1 image links relative", r.rewritten);
        if (r.copied) {
            summary += i18np(", copied 1 image into the notebook", ", copied %1 images into the notebook", r.copied);
        }
        if (r.missing) {
            summary += i18np(", 1 image not found", ", %1 images not found", r.missing);
        }
        if (!r.errors.isEmpty()) {
            summary += u". "_s + r.errors.first();
        }
        summary += u'.';
    }
    Q_EMIT statusMessage(summary);
    return summary;
}

void NoteMetadata::beginRewrite()
{
    Q_EMIT aboutToRewriteNotes();
}

void NoteMetadata::endRewrite(const QStringList &changedNotes)
{
    if (changedNotes.isEmpty()) {
        return;
    }
    QList<QUrl> urls;
    for (const QString &path : changedNotes) {
        urls << QUrl::fromLocalFile(path);
        forget(path);
        m_bodyCache.remove(path);
    }
    ++m_revision;
    Q_EMIT revisionChanged();
    Q_EMIT notesRewritten(urls);
}

void NoteMetadata::filesChanged(const QStringList &paths)
{
    for (const QString &path : paths) {
        forget(path);
        m_bodyCache.remove(path);
        if (path.endsWith(u"/.directory"_s)) {
            const QString folder = QFileInfo(path).absolutePath();
            m_orderCache.remove(folder);
            Q_EMIT orderChanged(folder);
        }
    }
    ++m_revision;
    Q_EMIT revisionChanged();
}

bool NoteMetadata::setIcon(const QUrl &note, const QString &icon)
{
    return editFrontMatter(localPath(note), [&icon](const QString &raw) {
        return FrontMatter::setValue(raw, u"icon"_s, icon.trimmed());
    });
}

bool NoteMetadata::setTags(const QUrl &note, const QStringList &tags)
{
    QStringList clean;
    for (const QString &tag : tags) {
        const QString t = normalizeTag(tag);
        if (!t.isEmpty() && !clean.contains(t)) {
            clean << t;
        }
    }
    return editFrontMatter(localPath(note), [&clean](const QString &raw) {
        return FrontMatter::setValue(raw, u"tags"_s, clean);
    });
}

bool NoteMetadata::addTag(const QUrl &note, const QString &tag)
{
    QStringList tags = metaForFile(localPath(note)).tags;
    const QString t = normalizeTag(tag);
    if (t.isEmpty() || tags.contains(t)) {
        return false;
    }
    tags << t;
    return setTags(note, tags);
}

bool NoteMetadata::removeTag(const QUrl &note, const QString &tag)
{
    QStringList tags = metaForFile(localPath(note)).tags;
    if (!tags.removeAll(tag)) {
        return false;
    }
    return setTags(note, tags);
}

QString NoteMetadata::folderIconForPath(const QString &folderPath) const
{
    const QString dotDirectory = folderPath + u"/.directory"_s;
    if (!QFile::exists(dotDirectory)) {
        return {};
    }
    const KConfig config(dotDirectory, KConfig::SimpleConfig);
    const KConfigGroup group = config.group(QString::fromLatin1(desktopGroup));
    const QString emoji = group.readEntry(emojiKey, QString());
    return emoji.isEmpty() ? group.readEntry("Icon", QString()) : emoji;
}

namespace
{
const auto orderKey = "X-Marknote-Order";

/// What the notes list shows of a folder: subfolders and Markdown notes, no hidden files.
QStringList listedEntries(const QString &folder)
{
    QStringList out;
    const QDir dir(folder);
    for (const QFileInfo &info : dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot)) {
        if (info.isDir() || info.fileName().endsWith(u".md"_s)) {
            out << info.fileName();
        }
    }
    return out;
}

QString displayName(const QString &fileName)
{
    return fileName.endsWith(u".md"_s) ? fileName.chopped(3) : fileName;
}
} // namespace

const NoteMetadata::Order &NoteMetadata::orderOf(const QString &folder) const
{
    auto it = m_orderCache.constFind(folder);
    if (it != m_orderCache.constEnd()) {
        return *it;
    }
    QStringList names;
    const QString dotDirectory = folder + u"/.directory"_s;
    if (QFile::exists(dotDirectory)) {
        const KConfig config(dotDirectory, KConfig::SimpleConfig);
        names = config.group(QString::fromLatin1(desktopGroup)).readEntry(orderKey, QStringList());
    }
    return rememberOrder(folder, names);
}

const NoteMetadata::Order &NoteMetadata::rememberOrder(const QString &folder, const QStringList &names) const
{
    Order order;
    order.names = names;
    order.places.reserve(names.size());
    for (int i = int(names.size()) - 1; i >= 0; --i) {
        order.places.insert(names.at(i), i); // (backwards: the first of a name listed twice counts)
    }
    return *m_orderCache.insert(folder, order);
}

QStringList NoteMetadata::folderOrder(const QString &folderPath) const
{
    return orderOf(QDir::cleanPath(folderPath)).names;
}

QString NoteMetadata::manualSortKey(const QString &filePath) const
{
    // Asked for every comparison while a list is sorted: string work only.
    const qsizetype slash = filePath.lastIndexOf(u'/');
    const QString name = filePath.mid(slash + 1);
    const Order &order = orderOf(QDir::cleanPath(filePath.left(slash)));
    const auto place = order.places.constFind(name);
    if (place != order.places.constEnd()) {
        return QString::number(*place).rightJustified(6, u'0');
    }
    return u"~"_s + displayName(name).toLower();
}

bool NoteMetadata::writeOrder(const QString &folder, const QStringList &order)
{
    KConfig config(folder + u"/.directory"_s, KConfig::SimpleConfig);
    KConfigGroup group = config.group(QString::fromLatin1(desktopGroup));
    group.writeEntry(orderKey, order);
    const bool ok = config.sync();
    rememberOrder(folder, order);
    ++m_revision;
    Q_EMIT orderChanged(folder);
    Q_EMIT revisionChanged();
    return ok;
}

bool NoteMetadata::placeInOrder(const QString &folderPath, const QString &name, const QString &target, bool after)
{
    QString folder = folderPath.startsWith(u"file:"_s) ? QUrl(folderPath).toLocalFile() : folderPath;
    folder = QDir::cleanPath(folder);
    if (name == target) {
        return true;
    }
    // The order as shown now: listed entries that still exist, then the rest by name.
    const QStringList present = listedEntries(folder);
    QStringList order;
    for (const QString &entry : folderOrder(folder)) {
        if (present.contains(entry) && !order.contains(entry)) {
            order << entry;
        }
    }
    QStringList rest;
    for (const QString &entry : present) {
        if (!order.contains(entry)) {
            rest << entry;
        }
    }
    std::sort(rest.begin(), rest.end(), [](const QString &a, const QString &b) {
        return displayName(a).toLower() < displayName(b).toLower();
    });
    order << rest;

    order.removeAll(name);
    qsizetype at = order.indexOf(target);
    if (at < 0) {
        at = order.size();
    } else if (after) {
        ++at;
    }
    order.insert(at, name);
    return writeOrder(folder, order);
}

void NoteMetadata::renameInOrder(const QString &folderPath, const QString &oldName, const QString &newName)
{
    const QString folder = QDir::cleanPath(folderPath);
    QStringList order = folderOrder(folder);
    const qsizetype at = order.indexOf(oldName);
    if (at >= 0) {
        order[at] = newName;
        writeOrder(folder, order);
    }
}

QString NoteMetadata::folderIcon(const QUrl &folder) const
{
    return folderIconForPath(localPath(folder));
}

bool NoteMetadata::setFolderIcon(const QUrl &folder, const QString &icon)
{
    const QString path = localPath(folder);
    if (!QFileInfo(path).isDir()) {
        return false;
    }
    KConfig config(path + u"/.directory"_s, KConfig::SimpleConfig);
    KConfigGroup group = config.group(QString::fromLatin1(desktopGroup));
    const QString value = icon.trimmed();
    // Emoji live in a Marknote key so Dolphin's own "Icon" stays a valid theme icon name.
    if (value.isEmpty()) {
        group.deleteEntry(emojiKey);
        group.deleteEntry("Icon");
    } else if (isEmoji(value)) {
        group.writeEntry(emojiKey, value);
        group.deleteEntry("Icon");
    } else {
        group.writeEntry("Icon", value);
        group.deleteEntry(emojiKey);
    }
    const bool ok = config.sync();
    bump(path);
    return ok;
}

bool NoteMetadata::noteContains(const QString &filePath, const QString &text) const
{
    const QString needle = text.trimmed().toLower();
    if (needle.isEmpty()) {
        return true;
    }
    QString path = filePath;
    if (path.startsWith(u"file://"_s)) {
        path = QUrl(path).toLocalFile();
    }
    const QFileInfo info(path);
    if (!info.isFile()) {
        return false;
    }
    auto it = m_bodyCache.constFind(path);
    if (it == m_bodyCache.constEnd() || it->modified != FrontMatter::fileModified(info) || it->size != info.size()) {
        if (info.size() > 4 * 1024 * 1024) {
            return false; // a stray huge file must not stall filtering
        }
        BodyEntry entry;
        entry.modified = FrontMatter::fileModified(info);
        entry.size = info.size();
        // Locked encrypted notes have no searchable text.
        entry.lowerBody = Colors::withoutColors(FrontMatter::split(NoteIO::readText(path)).body).toLower();
        it = m_bodyCache.insert(path, entry);
    }
    return it->lowerBody.contains(needle);
}

QVariantList NoteMetadata::tagsInNotebook(const QString &notebookPath) const
{
    QString root = QUrl::fromUserInput(notebookPath).toLocalFile();
    if (root.isEmpty()) {
        root = notebookPath;
    }
    QMap<QString, int> counts;
    QDirIterator it(root, {u"*.md"_s}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo file = it.nextFileInfo();
        const QStringList tags = metaForFile(file.filePath(), FrontMatter::fileModified(file), file.size()).tags;
        for (const QString &tag : tags) {
            counts[tag] += 1;
        }
    }
    QVariantList result;
    for (auto c = counts.cbegin(); c != counts.cend(); ++c) {
        result.append(QVariantMap{{u"name"_s, c.key()}, {u"count"_s, c.value()}});
    }
    return result;
}

bool NoteMetadata::isEmoji(const QString &icon)
{
    for (const QChar c : icon) {
        if (c.unicode() > 0x7f) {
            return true;
        }
    }
    return false;
}

QString NoteMetadata::formatCreated(const QDateTime &created) const
{
    if (!created.isValid()) {
        return {};
    }
    const QDate date = created.date();
    const QDate today = QDate::currentDate();
    if (date == today || date == today.addDays(-1)) {
        return KFormat().formatRelativeDateTime(created, QLocale::ShortFormat);
    }
    return QLocale().toString(date, QLocale::ShortFormat);
}

QString NoteMetadata::formatCreatedShort(const QDateTime &created) const
{
    if (!created.isValid()) {
        return {};
    }
    const QLocale locale;
    const QDateTime local = created.toLocalTime();
    const QDate date = local.date();
    const QDate today = QDate::currentDate();
    if (date == today) {
        return locale.toString(local.time(), QLocale::ShortFormat);
    }
    if (date.year() == today.year()) {
        // "Nov 20", or "20 Nov" where the locale puts the day first.
        const QString format = locale.dateFormat(QLocale::ShortFormat);
        const bool dayFirst = format.indexOf(u'd') >= 0 && format.indexOf(u'd') < format.indexOf(u'M');
        return locale.toString(date, dayFirst ? u"d MMM"_s : u"MMM d"_s);
    }
    return locale.toString(date, QLocale::ShortFormat);
}

QString NoteMetadata::normalizeTag(const QString &tag)
{
    QString t = tag.trimmed();
    while (t.startsWith(u'#')) {
        t.remove(0, 1);
    }
    t.replace(QRegularExpression(u"\\s+"_s), u"-"_s);
    t.remove(u',');
    return t;
}

#include "moc_notemetadata.cpp"
