// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

#include "typeahead.h"
#include "mdtreemodel/treeitem.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QQuickItem>

TypeAhead::~TypeAhead() = default;

QQuickWindow *TypeAhead::window() const
{
    return m_window;
}

void TypeAhead::setWindow(QQuickWindow *window)
{
    if (m_window == window) {
        return;
    }
    if (m_window) {
        m_window->removeEventFilter(this);
        m_window->disconnect(this);
    }
    m_window = window;
    m_holding = false;
    m_keys.clear();
    if (m_window) {
        m_window->installEventFilter(this);
        connect(m_window, &QQuickWindow::activeFocusItemChanged, this, &TypeAhead::focusMoved);
    }
    // No editor came (nothing to type in): the keys mean what they always did.
    m_giveUp.setSingleShot(true);
    m_giveUp.setInterval(2000);
    connect(&m_giveUp, &QTimer::timeout, this, &TypeAhead::giveUp, Qt::UniqueConnection);
    Q_EMIT windowChanged();
}

bool TypeAhead::editorHasFocus() const
{
    const QQuickItem *item = m_window ? m_window->activeFocusItem() : nullptr;
    if (!item || !(item->inherits("QQuickTextEdit") || item->inherits("QQuickTextInput"))) {
        return false;
    }
    bool inNote = false;
    bool found = false;
    for (const QQuickItem *i = item; i; i = i->parentItem()) {
        if (auto *block = i->property("block").value<TreeItem *>()) {
            // (A block that was moved, a list item indented say, has a new editor: the old one, or
            // what it is in, is in no list any more, and goes.)
            if (const QVariant index = i->property("index"); index.isValid() && index.toInt() < 0) {
                return false;
            }
            found = found || block == m_block;
            inNote = true;
        }
    }
    return found || !inNote || !m_block;
}

void TypeAhead::hold(QObject *block)
{
    m_block = block;
    if (m_window) {
        m_holding = true;
        m_giveUp.start();
    }
}

void TypeAhead::focusMoved()
{
    if (m_holding && editorHasFocus()) {
        // Later: its caret is being placed.
        QMetaObject::invokeMethod(this, &TypeAhead::sendNext, Qt::QueuedConnection);
    }
}

void TypeAhead::giveUp()
{
    m_holding = false;
    m_giveUp.stop();
    if (!m_sending) { // (else the rest follow once the key being sent has done what it does)
        sendNext();
    }
}

void TypeAhead::sendNext()
{
    if (m_holding && !editorHasFocus()) {
        return; // (a key sent since this was asked for moved the focus on: later, when it is there)
    }
    // One at a time: an Enter among them waits for the next block's editor in turn.
    while (m_window && !m_keys.isEmpty()) {
        m_holding = false;
        const auto key = m_keys.takeFirst();
        m_sending = true;
        QCoreApplication::sendEvent(m_window, key.get());
        m_sending = false;
        if (m_holding && !editorHasFocus()) {
            return;
        }
    }
    m_holding = false;
    m_giveUp.stop();
}

bool TypeAhead::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress && watched == m_window && m_keys.isEmpty() && !m_sending) {
        m_holding = false; // what is typed next goes where the user clicks, not to the block that was to have the caret (a file's card has none)
        m_giveUp.stop();
    }
    if (!m_holding || m_sending || watched != m_window || event->type() != QEvent::KeyPress) {
        return QObject::eventFilter(watched, event);
    }
    if (m_keys.isEmpty() && editorHasFocus()) {
        m_holding = false;
        m_giveUp.stop();
        return false;
    }
    const auto *key = static_cast<QKeyEvent *>(event);
    if (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) {
        return false; // shortcuts
    }
    m_keys.append(std::shared_ptr<QKeyEvent>(key->clone()));
    return true;
}
