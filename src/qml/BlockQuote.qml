// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

BlockTemplate {
    id: root

    isFinalBlock: false
    topMargin: Kirigami.Units.smallSpacing
    bottomMargin: Kirigami.Units.smallSpacing

    blockComponent: Item {
        implicitWidth: rectangle.width + Kirigami.Units.largeSpacing

        // A 3px bar in the text colour, as in Notion.
        Rectangle {
            id: rectangle

            color: Kirigami.Theme.textColor
            implicitWidth: 3
            implicitHeight: parent.height - Kirigami.Units.smallSpacing
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            radius: 1
        }
    }
}