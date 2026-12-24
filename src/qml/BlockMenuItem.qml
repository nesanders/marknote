// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

/// An item of a block's menu, with the keys that do the same (they are only shown here).
Controls.MenuItem {
    id: root

    property string keys: ""

    contentItem: RowLayout {
        spacing: Kirigami.Units.smallSpacing

        Item { // (in line with the style's own items)
            Layout.preferredWidth: Kirigami.Units.smallSpacing
        }
        Kirigami.Icon {
            source: root.icon.name
            Layout.preferredWidth: Kirigami.Units.iconSizes.small
            Layout.preferredHeight: Kirigami.Units.iconSizes.small
        }
        Controls.Label {
            text: root.text
            elide: Text.ElideRight
            color: root.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
            opacity: root.enabled ? 1 : 0.5
            Layout.fillWidth: true
        }
        Controls.Label {
            text: root.keys
            visible: text.length > 0
            color: root.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
            Layout.leftMargin: Kirigami.Units.largeSpacing
        }
    }
}
