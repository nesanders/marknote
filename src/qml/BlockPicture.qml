// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls
import org.kde.kirigami as Kirigami
import org.kde.ki18n
import org.kde.marknote

/**
 * A picture that is a block of its own (docs/images.md), with its caption under it and a
 * handle at its side: dragging that makes the picture as wide as that, a double click gives
 * it its own size again.
 */
Item {
    id: root

    required property var block
    /// {alt, width, caption} (CommandManager.pictureOf)
    required property var picture
    required property string source
    required property real fontSize

    /// Images are shown at most this wide until they are resized.
    readonly property int usual: 512
    readonly property bool failed: image.status === Image.Error || root.source.length === 0
    readonly property real wanted: resizer.width_ > 0 ? resizer.width_ : root.picture.width > 0 ? root.picture.width : Math.min(root.usual, image.implicitWidth)

    implicitHeight: (root.failed ? missing.implicitHeight : frame.height) + (caption.visible ? caption.implicitHeight + caption.anchors.topMargin : 0)

    // (A click on the picture is one on the block: BlockText.)
    HoverHandler {
        id: hover
    }

    Item {
        id: frame
        visible: !root.failed
        width: Math.min(root.wanted, root.width)
        height: image.implicitWidth > 0 ? Math.round(width * image.implicitHeight / image.implicitWidth) : Kirigami.Units.gridUnit * 4

        Image {
            id: image
            anchors.fill: parent
            source: root.source
            // (A photo of the camera's size: not on the interface's time.)
            asynchronous: true
            autoTransform: true
            smooth: true
            mipmap: true
        }

        MouseArea {
            id: resizer
            objectName: "pictureHandle"
            anchors.right: parent.right
            anchors.rightMargin: -Kirigami.Units.smallSpacing
            height: parent.height
            width: Kirigami.Units.gridUnit
            hoverEnabled: true
            preventStealing: true
            cursorShape: Qt.SizeHorCursor
            enabled: !EditorActions.viewing

            /// The width it is being dragged to; 0: not now.
            property real width_: 0
            property real pressX: 0
            property real pressWidth: 0

            function blocked(): bool {
                if (EditorActions.suggesting) {
                    EditorActions.reviewPage?.onlyEditing();
                }
                return EditorActions.suggesting;
            }

            onPressed: (mouse) => {
                pressX = mapToItem(root, mouse.x, 0).x;
                pressWidth = frame.width;
            }
            onPositionChanged: (mouse) => {
                if (!pressed) {
                    return;
                }
                const by = mapToItem(root, mouse.x, 0).x - pressX;
                if (width_ > 0 || Math.abs(by) > 2) {
                    width_ = Math.round(Math.max(32, Math.min(root.width, pressWidth + by)));
                }
            }
            onReleased: {
                const now = width_;
                if (now > 0 && !blocked()) {
                    CommandManager.setPicture(root.block, now, root.picture.caption);
                }
                width_ = 0;
            }
            onCanceled: width_ = 0
            onDoubleClicked: if (!blocked()) CommandManager.setPicture(root.block, 0, root.picture.caption)

            ToolTip.text: KI18n.i18nc("@info:tooltip", "Drag to resize, double-click for the original size")
            ToolTip.visible: containsMouse && !pressed
            ToolTip.delay: Kirigami.Units.toolTipDelay

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                anchors.rightMargin: Kirigami.Units.smallSpacing * 2
                width: 6
                height: Math.min(48, parent.height * 0.6)
                radius: 3
                color: Qt.rgba(0.08, 0.08, 0.08, 0.6)
                border.width: 1
                border.color: Qt.rgba(1, 1, 1, 0.75)
                visible: resizer.enabled && (hover.hovered || resizer.containsMouse || resizer.pressed)
            }
        }
    }

    Label {
        id: missing
        objectName: "pictureMissing"
        visible: root.failed
        width: parent.width
        wrapMode: Text.Wrap
        color: Kirigami.Theme.disabledTextColor
        font.pointSize: root.fontSize
        text: "🖼 " + KI18n.i18nc("@info an image, by its description or file name", "%1 (not found)", root.picture.alt || decodeURIComponent(root.source.replace(/^.*\//, "")) || KI18n.i18nc("@info", "Image"))
    }

    Label {
        id: caption
        visible: root.picture.caption.length > 0
        anchors.top: root.failed ? missing.bottom : frame.bottom
        anchors.topMargin: Kirigami.Units.smallSpacing
        width: parent.width
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        text: root.picture.caption
        color: Kirigami.Theme.disabledTextColor
        font.pointSize: root.fontSize * 0.875

        MouseArea {
            objectName: "pictureCaption"
            enabled: !EditorActions.viewing
            width: Math.min(parent.width, parent.implicitWidth)
            height: parent.height
            cursorShape: Qt.IBeamCursor
            onClicked: EditorActions.reviewPage?.editCaption(root.block)
        }
    }
}
