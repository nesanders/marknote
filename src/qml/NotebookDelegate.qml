// SPDX-License-Identifier: GPL-2.0-or-later
// SPDX-FileCopyrightText: 2024 Carl Schwan <carl@carlschwan.eu>
// SPDX-FileCopyrightText: 2026 Shubham Shinde <shindeshubham0520@gmail.com>
// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts

import org.kde.kirigamiaddons.delegates as Delegates
import org.kde.kirigami as Kirigami
import org.kde.marknote
import org.kde.ki18n

Delegates.RoundedItemDelegate {
    id: root

    required property int index
    required property string name
    required property string path
    required property string iconName
    required property string color
    required property int noteCount
    required property var model

    icon.name: iconName ? iconName : "adress-book-new-symbolic"
    text: name
    highlighted: NavigationController.notebookPath === path || isDropTarget
    property bool isDropTarget: false
    activeFocusOnTab: true

    DropArea {
        anchors.fill: parent
        anchors.margins: -Kirigami.Units.gridUnit * 1.5
        z: 99
        keys: ["application/x-marknote-note"]

        onEntered: (drag) => {
            root.isDropTarget = true;
            drag.accept(Qt.MoveAction);
        }

        onPositionChanged: (drag) => {
            drag.accept(Qt.MoveAction);
        }

        onExited: {
            root.isDropTarget = false;
        }

        onDropped: (drop) => {
            if (drop.keys.indexOf("application/x-marknote-note") !== -1) {
                const noteUri = drop.getDataAsString("application/x-marknote-note");
                root.model.moveNote(noteUri, root.path);
                drop.acceptProposedAction();
            } else if (drop.keys.indexOf("text/uri-list") !== -1) {
                const uriList = drop.getDataAsString("text/uri-list");
                const noteUri = uriList.split("\n")[0].trim();
                root.model.moveNote(noteUri, root.path);
                drop.acceptProposedAction();
            }
            root.isDropTarget = false;
        }
    }

    Behavior on implicitHeight {
        NumberAnimation {
            id: mainAnim
            duration: Kirigami.Units.shortDuration * 2
            easing.type: Easing.InOutQuart
        }
    }

    function updateColor(): void {
        if (!root.background) {
            return;
        }

        if (color !== '#ffffff' && color !== '#00000000') {
            root.background.Kirigami.Theme.highlightColor = color;
        } else if (Controls.ApplicationWindow.window) {
            root.background.Kirigami.Theme.highlightColor = Controls.ApplicationWindow.window.Kirigami.Theme.highlightColor;
        }
    }

    onColorChanged: updateColor();
    onBackgroundChanged: updateColor();
    Component.onCompleted: updateColor();

    contentItem: Item{
        implicitHeight: Config.expandedSidebar ? icon.height + 2 * Kirigami.Units.smallSpacing : icon.height + label.height + 3 * Kirigami.Units.smallSpacing
        Kirigami.Icon {
            id: icon
            source: root.icon.name
            y: Kirigami.Units.smallSpacing
            x: Config.expandedSidebar ? parent.x:  (80 - Kirigami.Units.largeSpacing * 2) / 2 - width / 2
            Behavior on x {
                NumberAnimation {
                    duration: mainAnim.duration
                    easing.type: mainAnim.easing.type
                }
            }
        }
        Controls.Label {
            id: label
            text: root.name
            textFormat: Text.PlainText
            width: Config.expandedSidebar
            ? parent.width - x - (menuButton.width + countLabel.implicitWidth + (lockIcon.visible ? lockIcon.width + Kirigami.Units.smallSpacing : 0) + (unseenBadge.visible ? unseenBadge.width + Kirigami.Units.smallSpacing : 0) + Kirigami.Units.largeSpacing * 2)
            : Math.min(parent.width, implicitWidth)
            elide: Text.ElideRight
            y: Config.expandedSidebar ? parent.implicitHeight / 2 - height / 2 : icon.height + icon. y + Kirigami.Units.smallSpacing
            x: Config.expandedSidebar ? icon.width + Kirigami.Units.largeSpacing * 2 : (80 - Kirigami.Units.largeSpacing * 2) / 2 - Math.min((80 - Kirigami.Units.largeSpacing * 2), implicitWidth) / 2
            Behavior on x {
                NumberAnimation {
                    duration: mainAnim.duration
                    easing.type: mainAnim.easing.type
                }
            }
            Behavior on y {
                NumberAnimation {
                    duration: mainAnim.duration
                    easing.type: mainAnim.easing.type
                }
            }
        }
        Controls.ToolButton {
            id: menuButton
            x: parent.width - width - Kirigami.Units.smallSpacing
            y: parent.height / 2 - height / 2
            icon.name: "overflow-menu"
            onClicked: {
                const menuComponent = Qt.createComponent("org.kde.marknote", "NotebookContextMenu");
                const menu = menuComponent.createObject(root, {
                    path: root.path,
                    name: root.name,
                    model: root.model
                }) as Controls.Menu;
                menu.popup();
            }

            opacity: Config.expandedSidebar ? Kirigami.Settings.isMobile ? 1 : root.hovered  ? 1 : 0  : 0
            enabled: Config.expandedSidebar ? Kirigami.Settings.isMobile ? true : root.hovered  ? true : false  : false

            Behavior on opacity {
                NumberAnimation {
                    duration: mainAnim.duration
                    easing.type: mainAnim.easing.type
                }
            }
        }

        // Encrypted notebook: closed padlock while locked, open one while unlocked.
        Kirigami.Icon {
            id: lockIcon
            readonly property bool encrypted: Vaults.revision >= 0 && Vaults.isEncrypted(root.path)
            readonly property bool isLocked: Vaults.revision >= 0 && Vaults.isLocked(root.path)
            visible: encrypted
            source: isLocked ? "object-locked" : "object-unlocked"
            width: Kirigami.Units.iconSizes.small
            height: width
            x: Config.expandedSidebar ? label.x + Math.min(label.implicitWidth, label.width) + Kirigami.Units.smallSpacing : icon.x + icon.width - width / 2
            y: Config.expandedSidebar ? parent.implicitHeight / 2 - height / 2 : icon.y + icon.height - height / 2
            Controls.ToolTip.visible: lockHover.hovered
            Controls.ToolTip.text: isLocked ? KI18n.i18nc("@info:tooltip", "Encrypted, locked") : KI18n.i18nc("@info:tooltip", "Encrypted, unlocked")
            HoverHandler { id: lockHover }
        }

        // Notes updated by sync and not opened yet.
        Rectangle {
            id: unseenBadge
            readonly property int count: SyncManager.activityRevision >= 0 ? SyncManager.unseenCount(root.path) : 0
            visible: count > 0
            height: Math.round(Kirigami.Units.gridUnit * 0.8)
            width: Config.expandedSidebar ? Math.max(height, unseenText.implicitWidth + Kirigami.Units.smallSpacing * 2) : height * 0.6
            radius: height / 2
            color: Kirigami.Theme.highlightColor
            x: Config.expandedSidebar
               ? (lockIcon.visible ? lockIcon.x + lockIcon.width : label.x + Math.min(label.implicitWidth, label.width)) + Kirigami.Units.smallSpacing
               : icon.x + icon.width - width
            y: Config.expandedSidebar ? parent.implicitHeight / 2 - height / 2 : icon.y + icon.height - height
            Controls.Label {
                id: unseenText
                anchors.centerIn: parent
                visible: Config.expandedSidebar
                text: unseenBadge.count
                color: Kirigami.Theme.highlightedTextColor
                font: Kirigami.Theme.smallFont
            }
            HoverHandler { id: unseenHover }
            Controls.ToolTip.visible: unseenHover.hovered
            Controls.ToolTip.text: KI18n.i18ncp("@info:tooltip", "1 note updated by sync", "%1 notes updated by sync", count)
        }

        Controls.Label {
            id: countLabel

            visible: Config.expandedSidebar && !menuButton.enabled
            opacity: visible ? 1 : 0

            text: root.noteCount < 0 ? "" : root.noteCount // (not counted yet)
            font.pixelSize: Kirigami.Units.gridUnit / 1.5
            color: Kirigami.Theme.textColor

            anchors.verticalCenter: parent.verticalCenter
            anchors.right: menuButton.enabled? menuButton.left :menuButton.right
            anchors.rightMargin: menuButton.enabled? Kirigami.Units.smallSpacing : Kirigami.Units.largeSpacing



            Behavior on opacity {
                NumberAnimation {
                    duration: mainAnim.duration
                    easing.type: mainAnim.easing.type
                }
            }
        }

        Rectangle {
            id: badge

            visible: !Config.expandedSidebar && root.noteCount > 0
            opacity: visible ? 1 : 0

            readonly property int badgeHeight: Math.round(Kirigami.Units.gridUnit * 0.8)
            readonly property int badgePadding: Kirigami.Units.smallSpacing
            readonly property int badgeMaxWidth: icon.width

            height: badgeHeight
            width: Math.min(badgeMaxWidth, Math.max(badgeHeight, textBadge.implicitWidth + badgePadding * 2))
            radius: height / 2

            anchors.verticalCenter: icon.top
            anchors.horizontalCenter: icon.right

            anchors.verticalCenterOffset: Kirigami.Units.smallSpacing / 2
            anchors.horizontalCenterOffset: -Kirigami.Units.smallSpacing / 2

            color: root.highlighted
            ? root.background.Kirigami.Theme.highlightColor
            : Kirigami.Theme.alternateBackgroundColor
            Behavior on opacity {
                NumberAnimation {
                    duration: mainAnim.duration
                    easing.type: mainAnim.easing.type
                }
            }

            Text {
                id: textBadge
                text: root.noteCount
                anchors.centerIn: parent
                color: Kirigami.Theme.textColor
                font.pixelSize: Math.round(Kirigami.Units.gridUnit * 0.6)
                width: parent.width - badge.badgePadding * 2
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }

    TapHandler {
        onTapped: NavigationController.notebookPath = root.path
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: {
            const menuComponent = Qt.createComponent("org.kde.marknote", "NotebookContextMenu");
            const menu = menuComponent.createObject(root, {
                path: root.path,
                name: root.name,
                model: root.model
            }) as Controls.Menu;
            menu.popup();
        }
    }

    Layout.fillWidth: true

    Controls.ToolTip {
        id: myToolTip
        text: root.text
        visible: root.hovered && label.truncated
        delay: Kirigami.Units.toolTipDelay

        x: root.width + Kirigami.Units.smallSpacing
        y: (root.height - height) / 2
    }
}
