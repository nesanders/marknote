// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as Controls

import org.kde.kirigami as Kirigami
import org.kde.marknote

BlockTemplate {
    id: root

    isFinalBlock: false

    readonly property var blockData: root.block.data

    blockComponent: RowLayout {
        id: marker
        spacing: Kirigami.Units.smallSpacing

        // Markers in one narrow column, so the texts line up (Notion: 24px).
        readonly property real markerWidth: Math.round(Kirigami.Units.gridUnit * 1.2)

        Loader {
            // The item's text: the first line lines up with its marker.
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: item ? Math.max(0, (EditorActions.textLineHeight - item.height) / 2) + Math.round(Kirigami.Units.smallSpacing * 0.75) : 0
            Layout.preferredWidth: marker.markerWidth
            visible: item !== null

            sourceComponent: blockData.listType === MDOptions.ListType.TaskList ? checkBox
                : blockData.listType === MDOptions.ListType.UnorderedList ? bullet
                : blockData.listType === MDOptions.ListType.OrderedList ? number : null
        }
    }

    Component {
        id: checkBox
        TaskCheckBox {
            checked: blockData.isChecked
            enabled: !EditorActions.viewing
            onClicked: {
                CommandManager.toggleCheckbox(root.block);
            }
        }
    }

    Component {
        id: bullet
        Item {
            implicitWidth: dot.width
            implicitHeight: dot.height
            Rectangle {
                id: dot
                anchors.horizontalCenter: parent.horizontalCenter
                color: Kirigami.Theme.textColor
                width: Math.round(EditorActions.textLineHeight / 4)
                height: width
                radius: width / 2.0
            }
        }
    }

    Component {
        id: number
        Text {
            text: blockData.listIndex + "."
            horizontalAlignment: Text.AlignHCenter
            font: EditorActions.textFont
            color: Kirigami.Theme.textColor
        }
    }
}
