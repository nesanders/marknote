// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.marknote

/// An "A" in a color of the palette, or highlighted with it, as text in a note is.
Rectangle {
    id: root

    property string name: ""
    property bool highlight: false
    readonly property bool dark: Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor) === Kirigami.ColorUtils.Dark

    radius: 3
    color: root.highlight && root.name.length > 0 ? ColorHelper.shade(root.name, true, root.dark) : Kirigami.Theme.backgroundColor
    border.width: 1
    border.color: Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.2)

    Text {
        anchors.centerIn: parent
        text: root.name.length > 0 ? "A" : "✕"
        color: root.highlight || root.name.length === 0 ? Kirigami.Theme.textColor : ColorHelper.shade(root.name, false, root.dark)
        font.family: Kirigami.Theme.defaultFont.family
        font.pixelSize: Math.round(root.height * 0.68)
        font.bold: root.name.length > 0
    }
}
