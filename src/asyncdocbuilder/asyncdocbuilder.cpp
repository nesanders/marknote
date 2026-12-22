// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "asyncdocbuilder.h"

#include "crypto/vaults.h"
#include "mdtreemodel/treeitem.h"
#include "notemetadata/frontmatter.h"

#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QTextStream>
#include <QtConcurrent/QtConcurrentRun>

AsyncDocBuilder::AsyncDocBuilder(QObject *parent)
    : QObject(parent)
{
}

AsyncDocBuilder::~AsyncDocBuilder() = default;

void AsyncDocBuilder::loadDocument(const QString &filePath)
{
    auto *watcher = new QFutureWatcher<Result>(this);

    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, watcher]() {
        const Result result = watcher->result();
        Q_EMIT documentReady(result.document, result.body);
        watcher->deleteLater();
    });

    watcher->setFuture(QtConcurrent::run(&AsyncDocBuilder::parseDocument, filePath));
}

AsyncDocBuilder::Result AsyncDocBuilder::parseDocument(const QString &filePath)
{
    MD::Parser parser;

    // Encrypted notes are decrypted here; a locked one opens empty (and is
    // never saved: NoteIO refuses to write into a locked notebook).
    QString text;
    if (NoteIO::read(filePath, &text) == NoteIO::Status::Error && !QFile::exists(filePath)) {
        return {parser.parse(filePath, false), QString()};
    }

    // Front matter (id, created, icon, tags) is note metadata, not content:
    // keep it out of the block editor. MDTreeModel::saveToFile puts it back.
    const FrontMatter::Split parts = FrontMatter::split(text);
    QByteArray body = parts.body.toUtf8();
    QTextStream stream(&body);
    stream.setEncoding(QStringConverter::Utf8);

    const QFileInfo info(filePath);
    auto doc = parser.parse(stream, info.absolutePath(), info.fileName());
    TreeItem::groupSpecialBlocks(doc, parts.body);

    return {doc, parts.body};
}
