// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QVariantList>

/**
 * The tags of the open notebook and how many notes have each, for the sidebar,
 * the filter bar and the tag editor. Found on another thread: all of the
 * notebook's notes are looked at.
 */
class NotebookTags : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString notebook READ notebook WRITE setNotebook NOTIFY notebookChanged)
    /// [{name, count}], by name.
    Q_PROPERTY(QVariantList tags READ tags NOTIFY tagsChanged)

public:
    explicit NotebookTags(QObject *parent = nullptr);

    QString notebook() const;
    void setNotebook(const QString &notebook);
    QVariantList tags() const;

    /// Something in the notebook changed.
    Q_INVOKABLE void refresh();

Q_SIGNALS:
    void notebookChanged();
    void tagsChanged();

private:
    void set(const QVariantList &tags);
    QString m_notebook;
    QString m_of; ///< the notebook m_tags are of
    QVariantList m_tags;
    bool m_running = false;
    bool m_again = false; ///< asked for while it was running
};
