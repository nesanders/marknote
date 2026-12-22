// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.kde.marknote
import org.kde.ki18n

/// A quote, and what is written as one (docs/callouts.md): a callout, a tinted box
/// with an icon, and a toggle, a line with an arrow that folds what is under it.
BlockTemplate {
    id: root

    readonly property var head: root.block !== null ? root.block.data : ({})
    readonly property string callout: root.head.callout ?? ""
    readonly property bool isToggle: root.callout === "toggle"
    readonly property bool isBox: root.callout.length > 0 && !root.isToggle

    isFinalBlock: false
    // The size of the note's text, which the room in and around a box goes by (as in the web app).
    readonly property real em: root.firstLineHeight / 1.5
    readonly property real around: root.isBox ? Math.round(root.em * 0.4) : root.isToggle ? 0 : Kirigami.Units.smallSpacing
    readonly property real pad: root.isBox ? Math.round(root.em * 0.55) : 0
    // A heading that folds has a heading's room above it.
    readonly property real above: root.isToggle && root.titleLevel > 0 ? Kirigami.Units.gridUnit * (root.titleLevel === 1 ? 1.4 : root.titleLevel === 2 ? 1 : 0.6) : 0
    topMargin: root.around + root.pad + root.above
    // (A line of text has more room under it than above.)
    bottomMargin: root.around + root.pad - (root.isBox ? Math.round(root.em * 0.2) : 0)
    readonly property real raised: root.titleLevel > 0 ? 0 : Math.round(root.em * 0.12)
    rightPad: root.isBox ? Math.round(root.em * 0.9) : 0

    // The first block inside, beside the icon or arrow (and what is left when it is folded): where its first line is.
    property BlockTemplate firstChild: null
    titleHeight: root.firstLineHeight
    property real titleTop: 0
    property real titleLine: root.firstLineHeight
    property int titleLevel: 0
    function findFirst(): void {
        root.firstChild = root.childView !== null ? root.childView.itemAtIndex(0) as BlockTemplate : null;
    }
    function takeTitle(): void {
        const first = root.firstChild;
        if (first !== null && first.height > 0) {
            root.titleHeight = first.height;
            root.titleTop = first.topMargin;
            root.titleLine = first.firstLineHeight;
            root.titleLevel = first.block !== null && first.block.type === MDOptions.ElementType.Heading ? first.block.data.level : 0;
        }
    }
    onChildViewChanged: findFirst()
    onFirstChildChanged: takeTitle()
    Connections {
        target: root.callout.length > 0 ? root.childView : null
        function onContentHeightChanged() { Qt.callLater(root.findFirst); }
        function onCountChanged() { Qt.callLater(root.findFirst); }
    }
    Connections {
        target: root.firstChild
        function onHeightChanged() { root.takeTitle(); }
        function onTopMarginChanged() { root.takeTitle(); }
    }

    readonly property bool dark: Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor) === Kirigami.ColorUtils.Dark
    /// The types in menu order: [kind, the word in the file, name, icon].
    readonly property var types: [
        ["note", "NOTE", KI18n.i18nc("@item a kind of callout", "Note"), "documentinfo"],
        ["tip", "TIP", KI18n.i18nc("@item a kind of callout", "Tip"), "help-hint"],
        ["important", "IMPORTANT", KI18n.i18nc("@item a kind of callout", "Important"), "emblem-important"],
        ["warning", "WARNING", KI18n.i18nc("@item a kind of callout", "Warning"), "dialog-warning"],
        ["caution", "CAUTION", KI18n.i18nc("@item a kind of callout", "Caution"), "dialog-error"]
    ]
    function colorOf(kind: string): string {
        const colors = {
            note: ["#0969da", "#4493f8"],
            tip: ["#1a7f37", "#3fb950"],
            important: ["#8250df", "#ab7df8"],
            warning: ["#9a6700", "#d29922"],
            caution: ["#cf222e", "#f85149"]
        };
        return (colors[kind] ?? colors.note)[root.dark ? 1 : 0];
    }
    /// A line icon (the web app's: web/src/callouts.js) as an image.
    function picture(kind: string, color: string): string {
        const paths = {
            note: "M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18zM12 11v5M12 8h.01",
            tip: "M9 18h6M10 21h4M8.5 15c-1.5-1.2-2.5-3-2.5-5a6 6 0 0 1 12 0c0 2-1 3.8-2.5 5z",
            important: "M4 4h16v12h-8l-4 4v-4H4zM12 7v4M12 13.5h.01",
            warning: "M12 4 2.8 20h18.4zM12 10v4.5M12 17.2h.01",
            caution: "M8 3h8l5 5v8l-5 5H8l-5-5V8zM12 8v5M12 16h.01",
            arrow: "M9 6l6 6-6 6"
        };
        return "data:image/svg+xml;utf8," + encodeURIComponent("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"24\" height=\"24\" viewBox=\"0 0 24 24\"><path d=\""
            + paths[kind] + "\" fill=\"none\" stroke=\"" + color + "\" stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>");
    }

    Loader {
        active: root.isBox
        z: -1
        x: root.content.x
        y: root.around
        width: root.content.width + root.rightPad
        height: root.height - root.around * 2
        sourceComponent: Rectangle {
            radius: Kirigami.Units.cornerRadius
            color: Qt.alpha(root.colorOf(root.callout), 0.1)

            // One that can be folded has its arrow at the right.
            Arrow {
                visible: root.head.foldable === true
                anchors.right: parent.right
                anchors.rightMargin: Math.round(root.em * 0.4)
                y: root.pad + root.titleTop - root.raised
            }
        }
    }

    /// Folds what is under the title, or opens it.
    component Arrow: Item {
        width: Math.round(root.em * 1.4)
        height: Math.max(root.titleLine, 1)

        Rectangle {
            anchors.centerIn: parent
            width: Math.round(root.em * 1.3)
            height: width
            radius: Kirigami.Units.cornerRadius
            color: arrowArea.containsMouse ? Qt.alpha(Kirigami.Theme.textColor, 0.08) : "transparent"
        }
        Image {
            anchors.centerIn: parent
            width: Math.round(root.em * 1.1)
            height: width
            sourceSize: Qt.size(width * 2, height * 2)
            source: root.picture("arrow", Kirigami.Theme.disabledTextColor.toString())
            rotation: root.block !== null && root.block.folded ? 0 : 90
            Behavior on rotation { NumberAnimation { duration: Kirigami.Units.shortDuration } }
        }
        MouseArea {
            id: arrowArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: root.cppModel.setFolded(root.block, !root.block.folded)
        }
        QQC2.ToolTip.visible: arrowArea.containsMouse
        QQC2.ToolTip.text: root.block !== null && root.block.folded ? KI18n.i18nc("@info:tooltip", "Open (Ctrl+Enter)") : KI18n.i18nc("@info:tooltip", "Fold (Ctrl+Enter)")
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        Accessible.role: Accessible.Button
        Accessible.name: QQC2.ToolTip.text
        Accessible.onPressAction: root.cppModel.setFolded(root.block, !root.block.folded)
    }

    blockComponent: root.isBox ? icon : root.isToggle ? arrow : bar

    Component {
        id: arrow
        Item {
            implicitWidth: Math.round(root.em * 1.6) - root.content.spacing
            Arrow {
                y: root.titleTop - root.raised
            }
        }
    }

    Component {
        id: icon
        Item {
            implicitWidth: Math.round(root.em * 2.4) - root.content.spacing

            Item {
                id: iconSpot
                x: Math.round(root.em * 0.6)
                y: root.titleTop - root.raised
                width: Math.round(root.em * 1.5)
                height: Math.max(root.titleLine, 1)

                Rectangle {
                    anchors.fill: parent
                    radius: Kirigami.Units.cornerRadius
                    color: iconArea.containsMouse ? Qt.alpha(Kirigami.Theme.textColor, 0.08) : "transparent"
                }
                Image {
                    anchors.centerIn: parent
                    width: Math.round(root.em * 1.2)
                    height: width
                    sourceSize: Qt.size(width * 2, height * 2)
                    source: root.picture(root.callout, root.colorOf(root.callout))
                }
                MouseArea {
                    id: iconArea
                    anchors.fill: parent
                    enabled: !EditorActions.viewing
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        const menu = typeMenu.createObject(iconSpot) as QQC2.Menu;
                        menu.closed.connect(() => menu.destroy());
                        menu.popup(iconSpot, 0, iconSpot.height);
                    }
                }
                QQC2.ToolTip.visible: iconArea.containsMouse
                QQC2.ToolTip.text: KI18n.i18nc("@info:tooltip %1: a kind of callout", "%1: click for its menu", root.head.name ?? "")
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                Accessible.role: Accessible.Button
                Accessible.name: root.head.name ?? ""
            }
        }
    }

    Component {
        id: bar
        Item {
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

    Component {
        id: typeMenu
        QQC2.Menu {
            Repeater {
                model: root.types
                delegate: QQC2.MenuItem {
                    required property var modelData
                    text: modelData[2]
                    icon.name: modelData[3]
                    checkable: true
                    checked: modelData[0] === root.callout
                    onTriggered: CommandManager.setCalloutType(root.block, modelData[1])
                }
            }
            QQC2.MenuSeparator {}
            QQC2.MenuItem {
                text: KI18n.i18nc("@action:inmenu of a callout", "Can Be Folded")
                checkable: true
                checked: root.head.foldable === true
                onTriggered: CommandManager.setCalloutFoldable(root.block, checked)
            }
            QQC2.MenuItem {
                text: KI18n.i18nc("@action:inmenu", "Remove Callout")
                icon.name: "edit-delete-remove"
                onTriggered: CommandManager.removeCallout(root.block)
            }
        }
    }
}
