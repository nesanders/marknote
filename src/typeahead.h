// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QTimer>
#include <memory>
#include <qqmlregistration.h>

class QKeyEvent;

/// Keeps what is typed while a block's editor is not there yet. After Enter,
/// the new block's editor exists only once the view has laid it out, which
/// takes a moment in a long note; keys typed until then went to the list,
/// which dropped them (or to the editor going away). hold() keeps them, and
/// they are sent again, in order, once the block's own editor has the focus.
class TypeAhead : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickWindow *window READ window WRITE setWindow NOTIFY windowChanged)

public:
    using QObject::QObject;
    ~TypeAhead() override;

    QQuickWindow *window() const;
    void setWindow(QQuickWindow *window);

    /// The focus is about to go to @p block's editor.
    Q_INVOKABLE void hold(QObject *block);
    /// No editor is waited for any more (blocks are selected instead): the keys mean what they always do.
    Q_INVOKABLE void giveUp();
    /// How many keys wait for an editor.
    int held() const
    {
        return int(m_keys.size());
    }

Q_SIGNALS:
    void windowChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    /// Whether the keys may go where the focus is: the block's editor, or a field outside the note.
    bool editorHasFocus() const;
    void focusMoved();
    void sendNext();

    QPointer<QQuickWindow> m_window;
    QPointer<QObject> m_block;
    QList<std::shared_ptr<QKeyEvent>> m_keys;
    QTimer m_giveUp;
    bool m_holding = false;
    bool m_sending = false;
};
