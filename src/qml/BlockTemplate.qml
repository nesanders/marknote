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
    /// Room at the right of the content.
    property real rightPad: 0
    /// The block's own component and its children side by side, and the room between them.
    readonly property alias content: row
    /// The view of its children, once it is made.
    property ListView childView: null
    /// How high the first of them is: all there is to see when the block is folded (docs/callouts.md).
    property real titleHeight: 0

    // The model is being reset (another note is loading into it): this block
    // is about to go. Its children's view lets go of the model first, or it
    // would show the new note's top-level blocks (its rootIndex no longer
    // valid), each list in it doing the same: switching from a note with a
    // list to a long note built the long note several times over.
    property bool modelResetting: false
    /// The same for a block that was removed or moved elsewhere (its index is -1 then): until its item is
    /// deleted, its children's view would show the note's top-level blocks, all of them.
    readonly property bool isGone: root.modelResetting || root.index < 0
    Connections {
        target: root.cppModel
        function onModelAboutToBeReset() {
            root.modelResetting = true;
        }
    }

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
                EditorActions.viewOf(root)?.leaveText();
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
    readonly property bool isListRow: root.block && (CommandManager.isListItem(root.block) || root.block.type === MDOptions.ElementType.ListItem)
    // The text of a list item: its item's handle (left of the bullet or
    // checkbox) moves and selects the whole item, so the text has none.
    readonly property bool isItemText: root.block !== null && CommandManager.isListItem(root.block) && root.index === 0
    // A list: its items' handles move them (all of them: select them all); a
    // list-wide handle would sit on top of theirs.
    readonly property bool isList: root.block !== null && root.block.type === MDOptions.ElementType.List
    // A list item keeps room for its handle inside its own bounds (a nested
    // handle outside them gets no clicks).
    readonly property bool isListItemBlock: root.block !== null && root.block.type === MDOptions.ElementType.ListItem
    /// The children of a list item or a quote start this far left of its text: a list among
    /// them has its bullets under the text, as in Notion, with their handles left of it.
    readonly property real childOutdent: root.isListItemBlock || root.isQuote ? root.listItemMargin + row.spacing : 0
    /// The callout or toggle this block is right in (its data), or null (docs/callouts.md).
    readonly property var homeCallout: {
        const parent = root.isTopLevel ? null : root.block?.parent ?? null;
        const data = parent !== null && parent.type === MDOptions.ElementType.Blockquote ? parent.data : null;
        return data !== null && data.callout !== undefined ? data : null;
    }
    readonly property bool isCalloutTitle: root.homeCallout !== null && root.index === 0 && root.homeCallout.titled
    /// Beside the icon or arrow, which is where its handle would be: the callout's own moves it.
    readonly property bool isCalloutHead: root.homeCallout !== null && root.index === 0
    readonly property bool isQuote: root.block !== null && root.block.type === MDOptions.ElementType.Blockquote
    readonly property bool isOutdented: {
        const parent = root.isTopLevel ? null : root.block?.parent ?? null;
        return parent !== null && (parent.type === MDOptions.ElementType.ListItem || parent.type === MDOptions.ElementType.Blockquote);
    }
    /// Right in a quote, where its handle is on the quote's bar.
    readonly property bool isOnQuoteBar: {
        const place = root.isListItemBlock ? root.block?.parent?.parent : root.isTopLevel ? null : root.block?.parent;
        return (place ?? null) !== null && place.type === MDOptions.ElementType.Blockquote && place.data.callout === undefined;
    }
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
    color: isSelected ? Qt.alpha(Kirigami.Theme.highlightColor, 0.14) : (isSearchMatched ? Qt.alpha(Kirigami.Theme.highlightColor, 0.15) : "transparent")
    Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }

    Behavior on opacity {
        NumberAnimation {
            duration: Kirigami.Units.shortDuration
        }
    }

    HoverHandler {
        id: blockHoverHandler
        // A list item's text lets the hover through to its item, whose handle
        // (left of the bullet/checkbox) then shows when anywhere on the row is hovered.
        blocking: !root.isItemText && !root.isCalloutHead
    }

    // What a block shows only while the mouse is on it, or while something is
    // dragged over it, is made then: a note has many blocks (each item of a
    // list is two), and all of it at once was most of the time to open one.
    property bool dropSeen: false
    property bool dropAbove: false
    property bool dropBelow: false
    property bool dropInto: false // files, which this new block becomes

    // Where the item lands, shifted by the level it would get.
    component DropIndicator: Rectangle {
        property bool shown: false
        property real levelStep: 0
        transform: Translate { x: shown ? EditorActions.dragLevelDelta * levelStep : 0 }
        height: Kirigami.Units.smallSpacing
        color: Kirigami.Theme.highlightColor
        radius: Kirigami.Units.cornerRadius
        opacity: shown ? 0.5 : 0

        Behavior on opacity {
            NumberAnimation {
                duration: Kirigami.Units.shortDuration
            }
        }
    }

    Loader {
        active: root.dropSeen
        anchors.fill: parent
        anchors.topMargin: - Kirigami.Units.smallSpacing / 2.0
        anchors.bottomMargin: - Kirigami.Units.smallSpacing / 2.0
        z: 99
        sourceComponent: Item {
            DropIndicator {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                shown: root.dropAbove
                levelStep: root.levelStep
            }
            DropIndicator {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                shown: root.dropBelow
                levelStep: root.levelStep
            }
            Rectangle {
                anchors.fill: parent
                visible: root.dropInto
                color: Qt.alpha(Kirigami.Theme.highlightColor, 0.10)
                border.color: Kirigami.Theme.highlightColor
                border.width: 2
                radius: Kirigami.Units.cornerRadius
            }
        }
    }

    DropArea {
        id: dropArea
        anchors.fill: parent

        onEntered: (drag) => {
            if (drag.source === null) {
                drag.accepted = false; // files from another app: the note takes them (BlockView)
                return;
            }
            root.dropSeen = true;
        }

        onPositionChanged: (drag) => {
            let isTopHalf = drag.y < (height / 2.0)

            if (CommandManager.isValidMove(drag.source, root.block.parent, isTopHalf ? root.index : root.index + 1) || EditorActions.dragLevelDelta !== 0) {
                root.dropAbove = isTopHalf;
                root.dropBelow = !isTopHalf;
            } else {
                root.dropAbove = false;
                root.dropBelow = false;
            }
        }

        onExited: () => {
            root.dropAbove = false;
            root.dropBelow = false;
        }

        onDropped: (drag) => {
            root.dropAbove = false;
            root.dropBelow = false;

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

    // The note's own blocks (not the blocks inside a list or quote): their
    // handles sit in a gutter left of the text, the column stays centred.
    readonly property bool isTopLevel: root.ListView.view !== null && root.ListView.view.objectName === "noteBlocks"
    readonly property real gutter: Kirigami.Units.gridUnit * 3
    /// Height of the block's first line, to line the handles up with it.
    property real firstLineHeight: Math.round(Config.editorFont.pointSize * Config.editorZoom / 100 * 1.333 * 1.5)
    readonly property bool handlesShown: blockHoverHandler.hovered || root.handleHovered || root.addHovered
    property bool handleHovered: false // (a handle can stick out of a low block)
    property bool addHovered: false
    // They are there once the mouse was on the block; for a finger, always (it does not hover).
    property bool handlesSeen: false
    onHandlesShownChanged: if (handlesShown) handlesSeen = true
    readonly property bool handlesMade: handlesSeen || Kirigami.Settings.isMobile || Kirigami.Settings.hasTransientTouchInput
    readonly property real handleSize: Kirigami.Units.gridUnit * 1.25
    // Room a list item keeps for its handle, left of its marker.
    readonly property real listItemMargin: Math.round(handleSize * 0.8) + Kirigami.Units.smallSpacing * 2

    component HandleBackground: Rectangle {
        property bool hot: false
        property bool down: false
        radius: Kirigami.Units.cornerRadius
        color: down ? Qt.alpha(Kirigami.Theme.textColor, 0.14) : hot ? Qt.alpha(Kirigami.Theme.textColor, 0.08) : "transparent"
        Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }
    }

    // "+": a new empty paragraph below (type "/" there for the block menu).
    Loader {
        id: addHandle
        anchors.right: dragHandle.left
        anchors.top: dragHandle.top
        width: root.handleSize
        height: root.handleSize
        active: root.handlesMade && root.isTopLevel && !root.isList && !EditorActions.viewing
        z: 99

        sourceComponent: Item {
            property bool made: false // (fades in, also the first time)
            Component.onCompleted: made = true
            opacity: made && root.handlesShown ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Kirigami.Units.shortDuration } }

            HandleBackground {
                anchors.fill: parent
                hot: addArea.containsMouse
                down: addArea.pressed
            }
            Kirigami.Icon {
                anchors.centerIn: parent
                source: "list-add"
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
                color: Kirigami.Theme.disabledTextColor
                isMask: true
            }
            MouseArea {
                id: addArea
                anchors.fill: parent
                hoverEnabled: true
                onContainsMouseChanged: root.addHovered = containsMouse
                onClicked: CommandManager.insertParagraphBelow(root.block, "")
                ToolTip.visible: containsMouse
                ToolTip.text: i18nc("@info:tooltip", "Add a block below")
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
        }
    }

    Loader {
        id: dragHandle

        anchors.right: row.left
        anchors.rightMargin: Kirigami.Units.smallSpacing
        // On the first line of the block, not its middle.
        anchors.top: row.top
        anchors.topMargin: Math.max(0, (root.firstLineHeight - height) / 2)

        width: Math.round(root.handleSize * 0.8)
        height: root.handleSize
        active: root.handlesMade && !root.isList && !root.isItemText && !root.isCalloutHead
        z: 99

        sourceComponent: Item {
            property bool made: false // (fades in, also the first time)
            Component.onCompleted: made = true
            opacity: made && root.handlesShown ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Kirigami.Units.shortDuration } }

            Rectangle { // in place of a bit of the bar
                anchors.fill: parent
                visible: root.isOnQuoteBar
                color: Kirigami.Theme.backgroundColor
            }

            HandleBackground {
                anchors.fill: parent
                hot: dragMouseArea.containsMouse
                down: dragMouseArea.pressed
            }

            Text {
                id: handleText
                text: "\u205D\u205D"
                color: Kirigami.Theme.disabledTextColor
                anchors.centerIn: parent
            }

            ShaderEffectSource {
                id: dragProxy
                // Only while the handle is pressed: an idle one still asked for a
                // texture of the whole block (a long list: larger than allowed).
                sourceItem: dragMouseArea.pressed ? root : null
                parent: root.Overlay.overlay
                visible: dragMouseArea.drag.active
                live: false
                width: root.width
                height: root.height
                opacity: 0.8

                Drag.active: dragMouseArea.drag.active
                Drag.source: root.block
            }

            MouseArea {
                id: dragMouseArea
                objectName: "blockHandle"
                anchors.fill: parent
                hoverEnabled: true
                onContainsMouseChanged: root.handleHovered = containsMouse
                cursorShape: Qt.OpenHandCursor
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                drag.target: (dragMouseArea.pressedButtons & Qt.LeftButton) ? dragProxy : null
                ToolTip.visible: containsMouse && !pressed
                ToolTip.text: i18nc("@info:tooltip", "Drag to move, click for the block menu")
                ToolTip.delay: Kirigami.Units.toolTipDelay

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
                            EditorActions.viewOf(root)?.leaveText();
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
                        EditorActions.viewOf(root)?.leaveText();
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
        // Content never moves when the handles show.
        // A top-level list gives its items' handles room in the gutter, so its
        // bullets line up with the text column.
        anchors.leftMargin: root.isListItemBlock ? root.listItemMargin
                          : root.isTopLevel && root.isList ? Math.max(0, root.gutter - root.listItemMargin - row.spacing)
                          : root.isTopLevel ? root.gutter
                          : root.isOutdented && !root.isList ? root.listItemMargin + row.spacing : 0 // (see childOutdent)
        anchors.rightMargin: (root.isTopLevel ? root.gutter : 0) + root.rightPad
        anchors.topMargin: root.topMargin
        anchors.bottomMargin: root.bottomMargin
        anchors.verticalCenter: parent.verticalCenter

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
            // Only once the block knows its view (a delegate created while the
            // model resets does not yet): whether it is a top-level block
            // decides whether its items are all created (see childArea).
            active: !root.isFinalBlock && root.ListView.view !== null && !root.isGone
            visible: active

            Layout.fillWidth: true

            sourceComponent: Item {
                id: childArea

                implicitHeight: childArea.total
                readonly property bool folded: root.block !== null && root.block.folded
                readonly property real total: childArea.folded ? root.titleHeight : childWrapper.contentHeight
                onTotalChanged: updateSlice()
                // As wide as the row until the layout places it: at 0 wide (the
                // default), its items would first lay their text out a
                // character per line, and a list view would take that height
                // as the typical item's size.
                implicitWidth: row.width

                // A top-level list (or quote) creates only the items near the
                // note's viewport, as the note's own blocks are: the view
                // covers just that slice and moves along when the note
                // scrolls. Creating every item took about 6 ms each (a list
                // of 3000 items: 20 s to open). Nested blocks show everything.
                // The items a screen above and below what is seen are made
                // too, but one at a time while nothing else is to do (the
                // view's cache).
                readonly property Flickable outerView: root.isTopLevel ? root.ListView.view : null
                property real sliceTop: 0
                property real sliceHeight: 0

                function updateSlice(): void {
                    if (!childArea.outerView) {
                        return;
                    }
                    const top = childArea.mapFromItem(childArea.outerView, 0, 0).y;
                    const margin = Kirigami.Units.gridUnit;
                    const total = childArea.total;
                    const from = Math.max(0, Math.min(total, top - margin));
                    const to = Math.max(from, Math.min(total, top + childArea.outerView.height + margin));
                    childArea.sliceTop = from;
                    // At least a pixel: an empty view creates no items, so it would never learn their size.
                    childArea.sliceHeight = Math.max(1, to - from);
                    if (childWrapper.contentY !== childWrapper.originY + from) {
                        childWrapper.contentY = childWrapper.originY + from;
                    }
                }

                Connections {
                    target: childArea.outerView
                    function onContentYChanged() { childArea.updateSlice(); }
                    function onHeightChanged() { childArea.updateSlice(); }
                    function onContentHeightChanged() { childArea.updateSlice(); }
                }
                Connections {
                    target: childArea.outerView ? childWrapper : null
                    function onContentHeightChanged() { childArea.updateSlice(); }
                    function onOriginYChanged() { childArea.updateSlice(); }
                }
                Component.onCompleted: {
                    updateSlice();
                    root.childView = childWrapper;
                }

                ListView {
                    id: childWrapper

                    currentIndex: -1 // (see noteBlocks: a current item takes the focus)
                    x: -root.childOutdent
                    width: parent.width + root.childOutdent
                    // Sliced: the view sits where its first shown item belongs.
                    y: childArea.outerView ? contentY - originY : 0
                    height: childArea.outerView ? childArea.sliceHeight : childArea.total
                    clip: childArea.folded
                    interactive: false
                    cacheBuffer: childArea.folded ? 0 : childArea.outerView ? Math.max(0, childArea.outerView.height) : 0

                    model: DelegateModel {
                        id: childDelegateModel
                        model: root.isGone ? null : root.cppModel
                        rootIndex: root.nodeIndex

                        delegate: root.delegateModel ? root.delegateModel.delegate : null
                    }
                }
            }
        }
    }
}