// SPDX-FileCopyrightText: 2026 Siddharth Chopra <contact.sid.chopra@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "raw_documenthandler.h"
#include "notehistory.h"
#include "crypto/vaults.h"
#include "sync/textmerge.h"

#include <KColorScheme>
#include <KLocalizedString>
#include <KStandardShortcut>

#include <QAbstractTextDocumentLayout>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QMimeDatabase>
#include <QPalette>
#include <QQmlFile>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>

using namespace Qt::StringLiterals;

RawDocumentHandler::RawDocumentHandler(QObject *parent)
    : DocumentHandler(parent)
{
    m_document = nullptr;
    m_textArea = nullptr;
    m_cursorPosition = -1;
    m_selectionStart = 0;
    m_selectionEnd = 0;
}

void RawDocumentHandler::load(const QUrl &fileUrl)
{
    if (fileUrl == m_fileUrl)
        return;

    if (!QFile::exists(fileUrl.toLocalFile()))
        return;

    m_fileUrl = fileUrl;
    Q_EMIT fileUrlChanged();

    // A note in a locked notebook (or an unreadable one) opens empty, so no
    // earlier plaintext stays on screen. NoteIO refuses to save it.
    QString content;
    if (NoteIO::read(fileUrl.toLocalFile(), &content) != NoteIO::Status::Ok)
        content.clear();

    if (QTextDocument *doc = textDocument()) {
        doc->setUndoRedoEnabled(false);


        Q_EMIT loaded(content, Qt::PlainText);
        m_savedText = content;
        m_savedPlain = doc->toPlainText();

        doc->setModified(false);
        doc->clearUndoRedoStacks();
        doc->setUndoRedoEnabled(true);
    }

    QTextCursor cursor = textCursor();
    cursor.movePosition(QTextCursor::End);
    moveCursor(cursor.position());
    reset();
}

bool RawDocumentHandler::saveAs(const QUrl &fileUrl)
{
    QTextDocument *doc = textDocument();
    if (!doc)
        return true;

    const QString path = fileUrl.toLocalFile();
    if (fileUrl == m_fileUrl) {
        if (doc->toPlainText() == m_savedPlain)
            return true;
        // The file is not what was loaded or saved last (a sync still running, another program):
        // merge that in first, never write over it.
        QString disk;
        if (NoteIO::read(path, &disk) == NoteIO::Status::Ok && disk != m_savedText)
            mergeDisk(disk);
    }

    const QString text = doc->toPlainText();
    QString writeError;
    if (!NoteIO::write(path, text, &writeError)) {
        Q_EMIT error(writeError);
        return false;
    }
    m_savedText = text;
    m_savedPlain = text;

    if (fileUrl == m_fileUrl)
        return true;
    m_fileUrl = fileUrl;
    Q_EMIT fileUrlChanged();
    return true;
}

void RawDocumentHandler::reset()
{
}

void RawDocumentHandler::reloadFiles(const QList<QUrl> &fileUrls)
{
    QTextDocument *doc = textDocument();
    QString disk;
    if (m_fileUrl.isEmpty() || !fileUrls.contains(m_fileUrl) || !doc || doc->toPlainText() == m_savedPlain
        || NoteIO::read(m_fileUrl.toLocalFile(), &disk) != NoteIO::Status::Ok) {
        DocumentHandler::reloadFiles(fileUrls);
        return;
    }
    // Edits not saved yet: merge the file's new text into them instead of dropping them.
    if (disk != m_savedText) {
        mergeDisk(disk);
        saveAs(m_fileUrl);
    }
}

void RawDocumentHandler::mergeDisk(const QString &disk)
{
    QTextDocument *doc = textDocument();
    const TextMerge::Result merged = TextMerge::mergeNote(m_savedText, doc->toPlainText(), disk);
    m_savedText = disk;
    m_savedPlain = disk;
    if (merged.clean) {
        QTextCursor cursor(doc);
        cursor.beginEditBlock(); // one undo step
        cursor.select(QTextCursor::Document);
        cursor.insertText(merged.text);
        cursor.endEditBlock();
        Q_EMIT externalChangesMerged({});
        return;
    }
    // Overlapping edits: ours stay here, the version on disk becomes a separate note.
    const QString path = m_fileUrl.toLocalFile();
    const QString copy = keepDiskVersionAsCopy(path, disk);
    if (copy.isEmpty()) {
        NoteHistory::snapshotFile(path); // at least in Version History
    }
    Q_EMIT externalChangesMerged(copy);
}

void RawDocumentHandler::pasteFromClipboard()
{
    const QMimeData *mimeData = QGuiApplication::clipboard()->mimeData();
    if (!mimeData) {
        return;
    }

    QTextCursor cursor = textCursor();
    cursor.beginEditBlock();

    if (mimeData->hasFormat(QStringLiteral("text/markdown"))) {
        const QByteArray md = mimeData->data(QStringLiteral("text/markdown"));
        cursor.insertText(QString::fromUtf8(md));
    } else if (mimeData->hasText()) {
        cursor.insertText(mimeData->text());
    }

    cursor.endEditBlock();
}

#include "moc_raw_documenthandler.cpp"
