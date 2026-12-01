// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQml.Models

import org.kde.kirigami as Kirigami
import org.kde.marknote

Rectangle {
    id: root

    required property var index;
    required property var block;
    required property bool isFinalBlock;
    property int topMargin: 0
    property int bottomMargin: 0

    implicitWidth: ListView.view ? ListView.view.width : 0
    implicitHeight: row.implicitHeight + root.topMargin + root.bottomMargin

    property var delegateModel: ListView.view ? ListView.view.model : null
    property var cppModel: delegateModel ? delegateModel.model : null
    property var nodeIndex: delegateModel ? delegateModel.modelIndex(index) : null

    property Component blockComponent: null;

    function openContextMenu(targetItem, mouseX, mouseY) {
        let p = root;
        let menu = null;
        while (p) {
            if (p.globalBlockContextMenu) {
                menu = p.globalBlockContextMenu;
                break;
            }
            p = p.parent;
        }
        if (menu) {
            if (root.cppModel) {
                root.cppModel.clearFocus();
                if (!root.cppModel.hasSelection) {
                    root.cppModel.selectBlock(root.block);
                }
            }
            menu.currentBlock = root.block;
            menu.popup(targetItem, mouseX, mouseY);
        }
    }

    property bool isSelected: false
    // Dragging a list item's handle this far sideways changes its level by one.
    readonly property real levelStep: Kirigami.Units.gridUnit * 2
    readonly property bool isListRow: root.block && (CommandManager.isListItem(root.block) || root.block.data.type === MDOptions.ElementType.ListItem)
    // The text of a list item: its item's handle (left of the bullet or
    // checkbox) moves and selects the whole item, so the text has none.
    readonly property bool isItemText: root.block !== null && CommandManager.isListItem(root.block) && root.index === 0
    // A list: its items' handles move them (all of them: select them all); a
    // list-wide handle would sit on top of theirs.
    readonly property bool isList: root.block !== null && root.block.data.type === MDOptions.ElementType.List
    // A list item keeps room for its handle inside its own bounds (a nested
    // handle outside them gets no clicks).
    readonly property bool isListItemBlock: root.block !== null && root.block.data.type === MDOptions.ElementType.ListItem
    property bool isSearchMatched: false
    property bool inSelection: false

    Connections {
        target: root.cppModel
        function onSelectedBlocksChanged() {
            root.isSelected = root.cppModel ? root.cppModel.isBlockSelected(root.block) : false;
            root.inSelection = root.cppModel ? root.cppModel.isInSelection(root.block) : false;
        }
        function onSearchMatchedBlockChanged() {
            root.isSearchMatched = root.cppModel ? (root.cppModel.searchMatchedBlock === root.block) : false;
        }
    }

    Component.onCompleted: {
        if (root.cppModel) {
            root.isSelected = root.cppModel.isBlockSelected(root.block);
            root.isSearchMatched = (root.cppModel.searchMatchedBlock === root.block);
        }
    }

    radius: Kirigami.Units.smallSpacing
    color: isSelected ? Qt.alpha(Kirigami.Theme.highlightColor, 0.2) : (isSearchMatched ? Qt.alpha(Kirigami.Theme.highlightColor, 0.15) : "transparent")
    Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }

    Behavior on opacity {
        NumberAnimation {
            duration: Kirigami.Units.shortDuration
        }
    }

    ShaderEffectSource {
        id: dragProxy
        sourceItem: root
        parent: root.Overlay.overlay
        visible: dragMouseArea.drag.active
        live: false
        width: root.width
        height: root.height
        opacity: 0.8

        Drag.active: dragMouseArea.drag.active
        Drag.source: root.block
    }

    HoverHandler {
        id: blockHoverHandler
        // A list item's text lets the hover through to its item, whose handle
        // (left of the bullet/checkbox) then shows when anywhere on the row is hovered.
        blocking: !root.isItemText
    }

    Rectangle {
        id: topDragIndicator
        // Where the item lands, shifted by the level it would get.
        transform: Translate { x: topDragIndicator.shown ? EditorActions.dragLevelDelta * root.levelStep : 0 }
        anchors.top: parent.top
        anchors.topMargin: - Kirigami.Units.smallSpacing / 2.0
        anchors.left: parent.left
        anchors.right: parent.right
        height: Kirigami.Units.smallSpacing
        color: Kirigami.Theme.highlightColor
        radius: Kirigami.Units.cornerRadius
        opacity: shown ? 0.5 : 0
        z: 99

        property bool shown: false

        Behavior on opacity {
            NumberAnimation {
                duration: Kirigami.Units.shortDuration
            }
        }
    }

    Rectangle {
        id: bottomDragIndicator
        // Where the item lands, shifted by the level it would get.
        transform: Translate { x: bottomDragIndicator.shown ? EditorActions.dragLevelDelta * root.levelStep : 0 }
        anchors.bottom: parent.bottom
        anchors.bottomMargin: - Kirigami.Units.smallSpacing / 2.0
        anchors.left: parent.left
        anchors.right: parent.right
        height: Kirigami.Units.smallSpacing
        color: Kirigami.Theme.highlightColor
        radius: Kirigami.Units.cornerRadius
        opacity: shown ? 0.5 : 0
        z: 99

        property bool shown: false

        Behavior on opacity {
            NumberAnimation {
                duration: Kirigami.Units.shortDuration
            }
        }
    }

    DropArea {
        id: dropArea
        anchors.fill: parent

        onPositionChanged: (drag) => {
            let isTopHalf = drag.y < (height / 2.0)

            if (CommandManager.isValidMove(drag.source, root.block.parent, isTopHalf ? root.index : root.index + 1) || EditorActions.dragLevelDelta !== 0) {
                topDragIndicator.shown = isTopHalf;
                bottomDragIndicator.shown = !isTopHalf;
            } else {
                topDragIndicator.shown = false;
                bottomDragIndicator.shown = false;
            }
        }

        onExited: () => {
            topDragIndicator.shown = false;
            bottomDragIndicator.shown = false;
        }

        onDropped: (drag) => {
            topDragIndicator.shown = false;
            bottomDragIndicator.shown = false;

            let isTopHalf = drag.y < (height / 2.0);
            const index = isTopHalf ? root.index : root.index + 1;
            const selected = root.cppModel ? root.cppModel.selectedBlocks() : [];
            if (selected.length > 1 && root.cppModel.isInSelection(drag.source)) {
                // Several rows selected: they move together, in order.
                CommandManager.moveBlocks(selected, root.block.parent, index);
            } else {
                // A list item also takes the level it was dragged sideways to.
                CommandManager.moveListItem(drag.source, root.block.parent, index, EditorActions.dragLevelDelta);
            }
            EditorActions.dragLevelDelta = 0;

            drag.accept();
        }
    }

    Rectangle {
        id: dragHandle
        
        anchors.right: row.left
        anchors.rightMargin: Kirigami.Units.mediumSpacing
        anchors.verticalCenter: root.verticalCenter
        
        implicitWidth: handleText.implicitWidth + Kirigami.Units.smallSpacing * 2
        implicitHeight: root.height
        radius: Kirigami.Units.cornerRadius

        function blend(color, bg, alpha) {
            return Qt.rgba(
                color.r * alpha + bg.r * (1 - alpha),
                color.g * alpha + bg.g * (1 - alpha),
                color.b * alpha + bg.b * (1 - alpha),
                1.0
            )
        }

        color: blend(Kirigami.Theme.textColor, Kirigami.Theme.backgroundColor, 0.1)

        opacity: dragMouseArea.containsMouse ? 1.0 : (blockHoverHandler.hovered ? 0.2 : 0)
        visible: !root.isList && !root.isItemText
        Behavior on opacity { NumberAnimation { duration: Kirigami.Units.shortDuration } }
        z: 99

        Text {
            id: handleText
            text: "\u205D\u205D"
            color: Kirigami.Theme.textColor
            anchors.centerIn: parent
        }

        MouseArea {
            id: dragMouseArea
            anchors.left: dragHandle.left
            anchors.top: dragHandle.top
            anchors.bottom: dragHandle.bottom
            width: dragHandle.implicitWidth * 2
            hoverEnabled: true
            cursorShape: Qt.OpenHandCursor
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            drag.target: (dragMouseArea.pressedButtons & Qt.LeftButton) ? dragProxy : null

            property real pressX: 0
            onPositionChanged: (mouse) => {
                // A full step sideways per level (a slightly diagonal drag changes nothing);
                // several selected rows move as they are.
                const group = root.cppModel && root.cppModel.selectedBlocks().length > 1;
                if (dragMouseArea.drag.active && root.isListRow && !group) {
                    EditorActions.dragLevelDelta = Math.max(-6, Math.min(6, Math.trunc((mouse.x - pressX) / root.levelStep)));
                }
            }

            onPressed: (mouse) => {
                pressX = mouse.x;
                EditorActions.dragLevelDelta = 0;
                if (mouse.button === Qt.LeftButton && (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))) {
                    // Shift: select the rows from the first selected one to here; Ctrl: add or remove this one.
                    EditorActions.keepSelection = true;
                    if (root.cppModel) {
                        root.cppModel.clearFocus();
                        if (mouse.modifiers & Qt.ShiftModifier) {
                            root.cppModel.extendSelection(root.block);
                        } else {
                            root.cppModel.toggleSelection(root.block);
                        }
                    }
                    return;
                }
                if (mouse.button === Qt.LeftButton) {
                    cursorShape = Qt.ClosedHandCursor
                    let mappedPos = root.mapToItem(root.Overlay.overlay, 0, 0)
                    dragProxy.x = mappedPos.x
                    dragProxy.y = mappedPos.y
                    dragProxy.scheduleUpdate()
                    root.opacity = 0.3
                }
                
                if (root.cppModel && !root.cppModel.isInSelection(root.block)) {
                    root.cppModel.clearFocus();
                    root.cppModel.selectBlock(root.block);
                }
                EditorActions.keepSelection = true;
            }

            onReleased: (mouse) => {
                cursorShape = Qt.OpenHandCursor
                root.opacity = 1.0

                dragProxy.Drag.drop();
                EditorActions.dragLevelDelta = 0;
            }

            onClicked: (mouse) => {
                if (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) {
                    return; // a selection click
                }
                root.openContextMenu(dragMouseArea, mouse.x, mouse.y);
            }
        }
    }

    MouseArea {
        anchors.fill: row
        acceptedButtons: Qt.RightButton
        preventStealing: true

        onClicked: (mouse) => {
            root.openContextMenu(root, mouse.x, mouse.y);
        }
    }

    RowLayout {
        id: row

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: root.isListItemBlock ? dragHandle.implicitWidth + Kirigami.Units.mediumSpacing * 2
                          : dragMouseArea.containsMouse ? Kirigami.Units.largeSpacing * 2 : Kirigami.Units.mediumSpacing
        anchors.rightMargin: Kirigami.Units.mediumSpacing
        anchors.topMargin: root.topMargin
        anchors.bottomMargin: root.bottomMargin
        anchors.verticalCenter: parent.verticalCenter

        Behavior on anchors.leftMargin {
            SequentialAnimation {
                PauseAnimation {
                    duration: Kirigami.Units.longDuration
                }
                NumberAnimation {
                    duration: Kirigami.Units.shortDuration
                }
            }
        }

        Loader {
            id: blockLoader

            Layout.fillHeight: !root.isFinalBlock
            Layout.preferredHeight: root.isFinalBlock ? -1 : 0

            Layout.fillWidth: root.isFinalBlock;
            visible: blockComponent !== null

            sourceComponent: blockComponent
        }

        Loader {
            id: childLoader
            active: !root.isFinalBlock
            visible: active

            Layout.fillWidth: true

            sourceComponent: ListView {
                id: childWrapper

                implicitHeight: contentHeight
                interactive: false

                model: DelegateModel {
                    id: childDelegateModel
                    model: root.cppModel
                    rootIndex: root.nodeIndex

                    delegate: root.delegateModel ? root.delegateModel.delegate : null 
                }
            }
        }
    }
}