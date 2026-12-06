// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

import org.kde.kirigami as Kirigami

BlockTemplate {
    id: root

    isFinalBlock: true

    blockComponent: Item {
        height: Kirigami.Units.gridUnit
        width: parent.width

        Rectangle {
            color: Qt.alpha(Kirigami.Theme.textColor, 0.12) // thin and muted
            height: 1
            width: parent.width
            anchors.centerIn: parent
        }
    }
}