// SPDX-License-Identifier: GPL-2.0-or-later
// SPDX-FileCopyrightText: 2024 Carl Schwan <carl@carlschwan.eu>
// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>

#include "navigationcontroller.h"

#include <KConfig>
#include <KConfigGroup>
#include <KDesktopFile>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>

using namespace Qt::StringLiterals;

NavigationController::NavigationController(QObject *parent)
    : QObject(parent)
{
}

bool NavigationController::mobileMode() const
{
    return m_mobileMode;
}

void NavigationController::setMobileMode(bool mobileMode)
{
    if (m_mobileMode == mobileMode) {
        return;
    }
    m_mobileMode = mobileMode;
    Q_EMIT mobileModeChanged();
}

QString NavigationController::notebookPath() const
{
    return m_notebookPath;
}

QString NavigationController::notebookName() const
{
    return m_notebookPath.split(QLatin1Char('/')).constLast();
}

QString NavigationController::notebookColor() const
{
    // Every text block of a note asks for it: the file is parsed again only when it changed.
    const QFileInfo dotDirectory(m_notebookPath % u'/' % QStringLiteral(".directory"));
    if (!dotDirectory.exists()) {
        return QStringLiteral("#00000000");
    }
    if (m_colorFile != dotDirectory.filePath() || m_colorModified != dotDirectory.lastModified()) {
        m_colorFile = dotDirectory.filePath();
        m_colorModified = dotDirectory.lastModified();
        m_color = KDesktopFile(m_colorFile).desktopGroup().readEntry("X-MarkNote-Color");
    }
    return m_color;
}

void NavigationController::setNotebookPath(const QString &notebookPath)
{
    if (m_notebookPath == notebookPath) {
        return;
    }
    m_notebookPath = notebookPath;
    if (!m_notePath.isEmpty()) {
        m_notePath = QString{};
        Q_EMIT notePathChanged();
    }
    Q_EMIT notebookPathChanged();
    Q_EMIT notebookColorChanged(); // the editor's page is made before its notebook is known (Main.sparePage)

    if (m_mobileMode) {
        return;
    }
    const QString dotDirectory = QDir::cleanPath(m_notebookPath + u'/' + u".directory"_s);

    if (QFile::exists(dotDirectory)) {
        const auto lastEntry = KDesktopFile(dotDirectory).desktopGroup().readEntry("X-MarkNote-LastEntry");
        if (lastEntry.length() > 0 && QFileInfo::exists(QDir::cleanPath(m_notebookPath + u'/' + lastEntry))) {
            setNotePath(lastEntry);
        }
    }
}

QString NavigationController::notePath() const
{
    return m_notePath;
}

QString NavigationController::absoluteNotePath() const
{
    if (m_notebookPath.isEmpty() || m_notePath.isEmpty()) {
        return {};
    }
    return QDir::cleanPath(m_notebookPath + QDir::separator() + m_notePath);
}

void NavigationController::setNotePath(const QString &notePath)
{
    if (m_notePath == notePath) {
        return;
    }

    if (!notePath.isEmpty() && !m_notebookPath.isEmpty()) {
        const QString fullPath = QDir::cleanPath(m_notebookPath + QDir::separator() + notePath);
        if (!QFileInfo::exists(fullPath)) {
            return;
        }
    }

    m_notePath = notePath;
    Q_EMIT notePathChanged();

    if (m_notebookPath.isEmpty()) {
        return;
    }

    const QString dotDirectory = QDir::cleanPath(m_notebookPath + u'/' + u".directory"_s);
    KConfig desktopFile(dotDirectory, KConfig::SimpleConfig);
    auto desktopEntry = desktopFile.group(u"Desktop Entry"_s);
    if (notePath.isEmpty()) {
        desktopEntry.deleteEntry("X-MarkNote-LastEntry");
    } else {
        desktopEntry.writeEntry("X-MarkNote-LastEntry", notePath);
    }
    desktopFile.sync();
}

QString NavigationController::noteName() const
{
    return m_notePath.split(QLatin1Char('/')).last().replace(u".md"_s, QString{});
}

QUrl NavigationController::noteFullPath() const
{
    if (m_notebookPath.isEmpty() || m_notePath.isEmpty()) {
        return {};
    }
    return QUrl::fromLocalFile(QDir::cleanPath(m_notebookPath + u'/' + m_notePath));
}

bool NavigationController::sourceMode() const
{
    return m_sourceMode;
}

void NavigationController::setSourceMode(bool sourceMode)
{
    if (m_sourceMode != sourceMode) {
        m_sourceMode = sourceMode;
        Q_EMIT sourceModeChanged();
    }
}

bool NavigationController::openReplaceOnSourceMode() const
{
    return m_openReplaceOnSourceMode;
}

void NavigationController::setOpenReplaceOnSourceMode(bool open)
{
    if (m_openReplaceOnSourceMode != open) {
        m_openReplaceOnSourceMode = open;
        Q_EMIT openReplaceOnSourceModeChanged();
    }
}

QString NavigationController::initialSearchText() const
{
    return m_initialSearchText;
}

void NavigationController::setInitialSearchText(const QString &text)
{
    if (m_initialSearchText != text) {
        m_initialSearchText = text;
        Q_EMIT initialSearchTextChanged();
    }
}

void NavigationController::noteRenamed(const QUrl &oldUrl, const QUrl &newUrl)
{
    const QString oldAbsPath = oldUrl.isLocalFile() ? oldUrl.toLocalFile() : oldUrl.toString();
    const QString newAbsPath = newUrl.isLocalFile() ? newUrl.toLocalFile() : newUrl.toString();

    const QString cleanOld = QDir::cleanPath(oldAbsPath);
    const QString currentAbs = absoluteNotePath();

    // The open note is under the renamed folder, or among the renamed note's
    // sub-pages ("X.md" renamed: its folder "X" was renamed too, docs/pages.md).
    const auto subPagesFolder = [](const QString &path) {
        const QFileInfo info(path);
        return path.endsWith(u".md"_s) ? info.absolutePath() + u'/' + info.completeBaseName() : path;
    };
    const QString oldFolder = subPagesFolder(cleanOld);
    if (!cleanOld.isEmpty() && currentAbs.startsWith(oldFolder + u'/')) {
        const QString newCurrent = subPagesFolder(QDir::cleanPath(newAbsPath)) + currentAbs.mid(oldFolder.length());
        noteRenamed(QUrl::fromLocalFile(currentAbs), QUrl::fromLocalFile(newCurrent));
        return;
    }

    if (!cleanOld.isEmpty() && cleanOld == currentAbs) {
        QString newRel = QDir::cleanPath(newAbsPath);
        const QString cleanNotebook = QDir::cleanPath(m_notebookPath);
        if (newRel.startsWith(cleanNotebook)) {
            newRel = newRel.mid(cleanNotebook.length());
            if (newRel.startsWith(u'/')) {
                newRel = newRel.mid(1);
            }
        }
        Q_EMIT noteRenamedSignal(oldUrl, newUrl);
        setNotePath(newRel);
    }
}

#include "moc_navigationcontroller.cpp"
