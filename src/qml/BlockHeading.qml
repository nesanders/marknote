// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

import org.kde.kirigami as Kirigami

BlockTemplate {
    id: root

    isFinalBlock: true
    readonly property int level: root.block.data.level ?? 3
    // The note's title: a level 1 heading first in the note (after md4qt's
    // invisible anchor block, which is always row 0).
    readonly property bool isTitle: root.isTopLevel && root.index <= 1 && level === 1
    readonly property real sizeFactor: isTitle ? 2.5 : level === 1 ? 1.875 : level === 2 ? 1.5 : level === 3 ? 1.25 : 1
    // More room above a heading than below it, so it reads with what follows.
    // (A heading that folds has that around its toggle.)
    topMargin: isTitle || root.isCalloutTitle ? Math.round(Kirigami.Units.smallSpacing * 0.75)
             : level === 1 ? Kirigami.Units.gridUnit * 1.5
             : level === 2 ? Kirigami.Units.gridUnit * 1.1
             : Kirigami.Units.gridUnit * 0.7
    bottomMargin: isTitle ? Kirigami.Units.largeSpacing * 1.5 : Math.round(Kirigami.Units.smallSpacing / 2)
    firstLineHeight: Math.round(Config.editorFont.pointSize * Config.editorZoom / 100 * 1.333 * 1.4 * sizeFactor)

    readonly property var blockData: root.block.data

    blockComponent: BlockText {
        id: blockText
        implicitWidth: parent.width
        html: blockText.editing ? blockText.lastHtml : root.block.html // (it is not seen while the text is edited)
        md: root.blockData.md
        blockType: root.blockData.blockType
        block: root.block
        delegateModel: root.delegateModel
        index: root.index
        isTitle: root.isTitle
        hangsMark: root.isTopLevel
        emptyText: root.isCalloutTitle ? root.homeCallout.name : ""
    }
}