// SPDX-FileCopyrightText: 2026 Siddharth Chopra <contact.sid.chopra@gmail.com>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#ifndef MARKNOTE_DOCUMENTHANDLER_H
#define MARKNOTE_DOCUMENTHANDLER_H

#include <QFont>
#include <QObject>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QTextCursor>
#include <QUrl>

class QTextDocument;

class DocumentHandler : public QObject
{
    Q_OBJECT
    QML_ANONYMOUS

    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    Q_PROPERTY(QQuickItem *textArea READ textArea WRITE setTextArea NOTIFY textAreaChanged)
    Q_PROPERTY(int cursorPosition READ cursorPosition WRITE setCursorPosition NOTIFY cursorPositionChanged)
    Q_PROPERTY(int selectionStart READ selectionStart WRITE setSelectionStart NOTIFY selectionStartChanged)
    Q_PROPERTY(int selectionEnd READ selectionEnd WRITE setSelectionEnd NOTIFY selectionEndChanged)

    Q_PROPERTY(QString fileName READ fileName NOTIFY fileUrlChanged)
    Q_PROPERTY(QString fileType READ fileType NOTIFY fileUrlChanged)
    Q_PROPERTY(QUrl fileUrl READ fileUrl NOTIFY fileUrlChanged)

    Q_PROPERTY(bool modified READ modified WRITE setModified NOTIFY modifiedChanged)
    Q_PROPERTY(int searchMatchCount READ searchMatchCount NOTIFY searchMatchCountChanged)
    Q_PROPERTY(int searchCurrentMatch READ searchCurrentMatch NOTIFY searchCurrentMatchChanged)

public:
    explicit DocumentHandler(QObject *parent = nullptr);

    QQuickTextDocument *document() const;
    void setDocument(QQuickTextDocument *document);

    QQuickItem *textArea() const;
    void setTextArea(QQuickItem *textArea);

    int cursorPosition() const;
    void setCursorPosition(int position);

    int selectionStart() const;
    void setSelectionStart(int position);

    int selectionEnd() const;
    void setSelectionEnd(int position);

    QString fileName() const;
    QString fileType() const;
    QUrl fileUrl() const;

    bool modified() const;
    void setModified(bool m);

    virtual int searchMatchCount() const;
    virtual int searchCurrentMatch() const;

    Q_INVOKABLE [[nodiscard]] QString anchorAt(const QPointF &p) const;
    Q_INVOKABLE void clearUndoRedoStacks();

    virtual Q_INVOKABLE int findText(const QString &searchTerm);
    virtual Q_INVOKABLE void findNext();
    virtual Q_INVOKABLE void findPrevious();
    virtual Q_INVOKABLE void clearSearch();
    virtual Q_INVOKABLE void replaceCurrent(const QString &replaceText);
    virtual Q_INVOKABLE int replaceAll(const QString &replaceText);

    Q_INVOKABLE void slotMouseMovedWithControl(QPointF position);
    Q_INVOKABLE void slotMouseMovedWithControlReleased();

public Q_SLOTS:
    virtual void load(const QUrl &fileUrl) = 0;
    /// False when the text could not be written (error() says why): it is only in the editor then.
    virtual bool saveAs(const QUrl &fileUrl) = 0;
    virtual void updateFileUrl(const QUrl &newUrl);
    /// The files changed on disk (e.g. after a sync): re-read the open one.
    virtual void reloadFiles(const QList<QUrl> &fileUrls);

protected:
    /// Files whose text this handler holds in memory (open note and caches).
    virtual QList<QUrl> heldFiles() const;
    /// A notebook was locked: forget its plaintext.
    void dropNotebook(const QString &notebook);

public:

Q_SIGNALS:
    void documentChanged();
    void textAreaChanged();
    void cursorPositionChanged();
    void selectionStartChanged();
    void selectionEndChanged();

    void fileUrlChanged();
    void loaded(const QString &text, int format);
    void error(const QString &message);

    void modifiedChanged();
    void searchMatchCountChanged();
    void searchCurrentMatchChanged();

    void moveCursor(int position);
    void selectCursor(int start, int end);

    /// The open note changed on disk (a sync) while it had unsaved edits.
    /// Both were merged, or, where they overlap, the edits stayed and the
    /// version on disk was saved as the separate note @p conflictCopy.
    void externalChangesMerged(const QString &conflictCopy);

protected:
    virtual void reset() = 0;
    /// The disk version of the open note goes to a separate note (a conflict
    /// copy, with its own id); its path.
    static QString keepDiskVersionAsCopy(const QString &notePath, const QString &diskText);
    QTextCursor textCursor() const;
    QTextDocument *textDocument() const;

    QQuickTextDocument *m_document;
    QQuickItem *m_textArea;

    int m_cursorPosition;
    int m_selectionStart;
    int m_selectionEnd;

    QFont m_font;
    QUrl m_fileUrl;

    QString m_searchTerm;
    int m_searchCurrentMatch = -1;
    QList<QTextCursor> m_searchMatches;
};

#endif // MARKNOTE_DOCUMENTHANDLER_H
