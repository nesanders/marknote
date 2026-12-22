// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls as QQC2

import org.kde.kirigami as Kirigami

/// A task's checkbox, as in Notion: a 16px rounded square, filled with the
/// accent colour and ticked when checked. No label.
QQC2.AbstractButton {
    id: box

    checkable: true
    hoverEnabled: true
    focusPolicy: Qt.NoFocus // the caret stays in the text
    implicitWidth: 16 + 2 * padding
    implicitHeight: implicitWidth
    padding: 2

    contentItem: Item {
        Rectangle {
            id: square
            anchors.centerIn: parent
            width: 16
            height: 16
            radius: 3
            color: box.checked ? Kirigami.Theme.highlightColor
                 : box.hovered ? Qt.alpha(Kirigami.Theme.textColor, 0.06) : "transparent"
            border.width: box.checked ? 0 : 1.5
            border.color: Qt.alpha(Kirigami.Theme.textColor, box.hovered ? 0.6 : 0.45)
            opacity: box.enabled ? 1 : 0.6
            Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }

            // (Made when ticked: a list has many boxes.)
            Loader {
                anchors.centerIn: parent
                width: 14
                height: 14
                active: box.checked
                sourceComponent: Kirigami.Icon {
                    source: "checkmark"
                    isMask: true
                    color: Kirigami.Theme.highlightedTextColor
                }
            }
        }
    }
    background: null
}
