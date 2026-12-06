// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick

import org.kde.kirigami as Kirigami

/// The page chips' rounded backgrounds and theme icons (docs/pages.md), drawn
/// behind @p view: put it under the text (z: -1) and fill the text with it.
Item {
    id: chipLayer

    required property TextEdit view
    /// PageChips.chips of the text's document; [] while the text is not shown.
    property var chips: []

    /// The link at @p x, @p y in the text's coordinates: TextEdit.linkAt, else the
    /// page chip there (linkAt misses when the text is aligned, e.g. centered).
    function linkAt(x: real, y: real): string {
        const link = chipLayer.view.linkAt(x, y);
        if (link.length > 0) {
            return link;
        }
        const pos = chipLayer.view.positionAt(x, y);
        const r = chipLayer.view.positionToRectangle(pos);
        for (const c of chipLayer.chips) {
            // positionAt rounds to the nearest gap: the chip's own characters only.
            if ((pos > c.start && pos < c.end) || (pos === c.start && x >= r.x) || (pos === c.end && x < r.x)) {
                return c.href;
            }
        }
        return "";
    }

    Repeater {
        model: chipLayer.chips
        delegate: Item {
            id: chip
            required property var modelData
            // Layout changes (width, text) move the chips.
            readonly property var a: chipLayer.view && chipLayer.view.width > 0 && chipLayer.view.contentHeight > 0 ? chipLayer.view.positionToRectangle(modelData.start) : Qt.rect(0, 0, 0, 0)
            readonly property var b: chipLayer.view && chipLayer.view.width > 0 && chipLayer.view.contentHeight > 0 ? chipLayer.view.positionToRectangle(modelData.end) : Qt.rect(0, 0, 0, 0)
            readonly property bool wrapped: b.y > a.y + 1
            readonly property real pad: Math.round(Kirigami.Units.smallSpacing / 2)
            readonly property color fill: Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, modelData.missing ? 0.05 : 0.09))
            readonly property color edge: Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.2))
            anchors.fill: parent

            Rectangle {
                x: chip.a.x - chip.pad
                y: chip.a.y
                width: (chip.wrapped ? chipLayer.view.width - chipLayer.view.rightPadding : chip.b.x) - chip.a.x + chip.pad * 2
                height: chip.a.height
                radius: Kirigami.Units.cornerRadius
                color: chip.fill
                border.width: 1
                border.color: chip.edge
            }
            Rectangle {
                visible: chip.wrapped
                x: chipLayer.view.leftPadding - chip.pad
                y: chip.b.y
                width: chip.b.x - chipLayer.view.leftPadding + chip.pad * 2
                height: chip.b.height
                radius: Kirigami.Units.cornerRadius
                color: chip.fill
                border.width: 1
                border.color: chip.edge
            }
            readonly property real iconSize: Math.round(Math.min(chip.a.height * 0.75, Kirigami.Units.iconSizes.smallMedium))
            Kirigami.Icon {
                visible: chip.modelData.placeholder && chip.modelData.icon.length > 0
                x: chip.a.x
                y: chip.a.y + (chip.a.height - height) / 2
                width: chip.iconSize
                height: chip.iconSize
                source: chip.modelData.icon
            }
            // A note without an icon: the plain square of the note list.
            Rectangle {
                visible: chip.modelData.placeholder && chip.modelData.icon.length === 0
                width: Math.round(chip.iconSize * 0.75)
                height: width
                x: chip.a.x + (chip.iconSize - width) / 2
                y: chip.a.y + (chip.a.height - height) / 2
                radius: Math.max(2, width / 5)
                color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.12)
                border.width: 1
                border.color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, chip.modelData.missing ? 0.15 : 0.3)
            }
        }
    }
}
