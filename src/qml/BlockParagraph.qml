// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

import org.kde.kirigami as Kirigami

BlockTemplate {
    id: root

    isFinalBlock: true

    // Tight and even, as in Notion: about 4px between blocks.
    topMargin: root.isItemText ? EditorActions.itemPadding : Math.round(Kirigami.Units.smallSpacing * 0.75)
    bottomMargin: root.isItemText ? EditorActions.itemPadding : Math.round(Kirigami.Units.smallSpacing * 0.75)

    readonly property var blockData: root.block.data

    blockComponent: BlockText {
        id: blockText
        html: blockText.editing ? blockText.lastHtml : root.block.html // (it is not seen while the text is edited)
        md: root.blockData.md
        blockType: root.blockData.blockType
        delegateModel: root.delegateModel
        block: root.block
        index: root.index
        hangsMark: root.isTopLevel
        fontBold: root.isCalloutTitle && root.homeCallout.callout !== "toggle" ? 1 : Kirigami.Theme.defaultFont.bold
        emptyText: root.isCalloutTitle ? root.homeCallout.name : ""
    }
}