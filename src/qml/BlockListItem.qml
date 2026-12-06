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
        spacing: Kirigami.Units.smallSpacing

        // The item's text: the first line lines up with its marker.
        FontMetrics {
            id: fm
            font.family: Config.editorFont.family
            font.pointSize: Math.max(4, Math.round(Config.editorFont.pointSize * Config.editorZoom / 100))
        }

        function getTopMargin(loadedItem) {
            return loadedItem ? Math.max(0, (fm.height - loadedItem.height) / 2) + Math.round(Kirigami.Units.smallSpacing * 0.75) : 0;
        }

        // Markers in one narrow column, so the texts line up (Notion: 24px).
        readonly property real markerWidth: Math.round(Kirigami.Units.gridUnit * 1.2)

        Loader {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: getTopMargin(item)
            Layout.preferredWidth: parent.markerWidth
            active: blockData.listType === MDOptions.ListType.TaskList
            visible: active

            sourceComponent: TaskCheckBox {
                checked: blockData.isChecked
                enabled: !EditorActions.viewing
                onClicked: {
                    CommandManager.toggleCheckbox(root.block);
                }
            }
        }

        Loader {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: getTopMargin(item)
            Layout.preferredWidth: parent.markerWidth
            active: blockData.listType === MDOptions.ListType.UnorderedList
            visible: active

            sourceComponent: Item {
                implicitWidth: dot.width
                implicitHeight: dot.height
                Rectangle {
                    id: dot
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: Kirigami.Theme.textColor
                    width: Math.round(fm.height / 4)
                    height: width
                    radius: width / 2.0
                }
            }
        }

        Loader {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: getTopMargin(item)
            Layout.preferredWidth: parent.markerWidth
            active: blockData.listType === MDOptions.ListType.OrderedList
            visible: active

            sourceComponent: Text {
                text: blockData.listIndex + "."
                horizontalAlignment: Text.AlignHCenter
                font: fm.font
                color: Kirigami.Theme.textColor
            }
        }
    }
}
