// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQml.Models

import org.kde.kirigami as Kirigami

Item {
    id: root
    anchors.fill: parent

    required property var richDocumentHandler;

    property alias listView: blockListView

    property var globalBlockContextMenu: contextMenuObj

    required property bool tocPinned
    /// The note's GoogleDocLink (docs/gdocs.md), for the review panel.
    property var docLink: null
    readonly property alias reviewPanel: reviewPanel



    BlockContextMenu {
        id: contextMenuObj
    }

    Shortcut {
        sequences: [StandardKey.SelectAll] // all of its keys (e.g. Ctrl+C and Ctrl+Insert)
        onActivated: {
            if (richDocumentHandler && richDocumentHandler.treeModel) {
                root.selectAllBlocks(false);
            } else {
                root.forceActiveFocus();
            }
        }
    }

    /// Ends the editing of text. What was typed is parsed then, before anything is done with the blocks.
    function leaveText(): void {
        richDocumentHandler.treeModel.clearFocus();
        root.forceActiveFocus();
        typeAhead.giveUp();
    }
    function selectAllBlocks(includeTitle: bool): void {
        root.leaveText();
        richDocumentHandler.treeModel.selectAll(includeTitle);
    }

    Shortcut {
        sequence: "Escape"
        enabled: richDocumentHandler.treeModel && richDocumentHandler.treeModel.hasSelection
        onActivated: {
            if (richDocumentHandler && richDocumentHandler.treeModel) {
                richDocumentHandler.treeModel.clearSelection();
            }
        }
    }

    Shortcut {
        sequences: [StandardKey.Undo] // all of its keys (e.g. Ctrl+C and Ctrl+Insert)
        enabled: EditorActions.undoAction.enabled
        onActivated: EditorActions.undoAction.trigger()
    }

    Shortcut {
        sequences: [StandardKey.Redo] // all of its keys (e.g. Ctrl+C and Ctrl+Insert)
        enabled: EditorActions.redoAction.enabled
        onActivated: EditorActions.redoAction.trigger()
    }

    Shortcut {
        sequence: "Delete"
        enabled: EditorActions.deleteBlockAction.enabled
        onActivated: EditorActions.deleteBlockAction.trigger()
    }

    Shortcut {
        sequence: "Backspace"
        enabled: EditorActions.deleteBlockAction.enabled
        onActivated: EditorActions.deleteBlockAction.trigger()
    }

    Shortcut {
        sequences: [StandardKey.Copy] // all of its keys (e.g. Ctrl+C and Ctrl+Insert)
        enabled: EditorActions.copyAction.enabled
        onActivated: EditorActions.copyAction.trigger()
    }

    Shortcut {
        sequences: [StandardKey.Cut]
        enabled: EditorActions.copyAction.enabled && !EditorActions.viewing
        onActivated: {
            EditorActions.copyAction.trigger();
            EditorActions.deleteBlockAction.trigger();
        }
    }

    // Keyboard selection across blocks (Shift+Up/Down at a block's first/last
    // line, Shift+Left/Right at its start/end, Shift+PageUp/PageDown,
    // Ctrl+Shift+Home/End): whole top-level blocks are selected, from the
    // block the selection started in (the anchor) to the moving end.
    property int kbAnchor: -1
    property int kbCursor: -1
    property var kbAnchorBlock: null
    property int kbAnchorPos: 0
    readonly property int pageRows: Math.max(1, Math.round(blockListView.height / (Kirigami.Units.gridUnit * 2.5)))

    /// From a text block being edited: starts a selection of blocks @p delta rows on (±Infinity: the note's start/end).
    function extendBlockSelection(block, cursorPos: int, delta: real): bool {
        const m = richDocumentHandler ? richDocumentHandler.treeModel : null;
        if (!m) {
            return false;
        }
        const row = m.topLevelRow(block);
        if (row < 0) {
            return false;
        }
        // Leave the block first: its edits are committed (and parsed) now.
        root.leaveText();
        root.kbAnchor = row;
        root.kbAnchorBlock = CommandManager.isInNote(block) ? block : m.edgeBlockOfRow(row, false); // (what was typed may be another block now)
        root.kbAnchorPos = cursorPos;
        root.kbCursor = Math.max(0, Math.min(m.topLevelCount() - 1, row + delta));
        root.applyKeyboardSelection();
        return true;
    }
    function applyKeyboardSelection(): void {
        const m = richDocumentHandler.treeModel;
        const a = Math.min(root.kbAnchor, root.kbCursor);
        const b = Math.max(root.kbAnchor, root.kbCursor);
        const rows = [];
        for (let i = a; i <= b; ++i) {
            rows.push(i);
        }
        m.selectedIndices = rows;
        blockListView.positionViewAtIndex(root.kbCursor, ListView.Contain);
    }
    function endKeyboardSelection(row: int, atEnd: bool): void {
        const m = richDocumentHandler.treeModel;
        root.kbAnchor = -1;
        m.clearSelection();
        const target = m.edgeBlockOfRow(row, atEnd);
        if (target) {
            m.requestFocus(target, atEnd ? 1e9 : 0);
        }
    }

    Keys.onPressed: (event) => {
        const m = richDocumentHandler ? richDocumentHandler.treeModel : null;
        if (!m || !m.hasSelection) {
            return;
        }
        const shift = (event.modifiers & Qt.ShiftModifier) !== 0;
        const ctrl = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
        // Typing replaces the selected blocks with a paragraph holding the text.
        if (!ctrl && !(event.modifiers & Qt.AltModifier) && event.text.length > 0 && event.text.charCodeAt(0) >= 32 && event.text.charCodeAt(0) !== 127) {
            event.accepted = true;
            if (EditorActions.viewing) {
                return;
            }
            if (EditorActions.suggesting) {
                EditorActions.deleteBlockAction.trigger(); // says why whole blocks are not changed
                return;
            }
            const blocks = m.selectedBlocks();
            root.kbAnchor = -1;
            CommandManager.typeOverBlocks(blocks, event.text);
            return;
        }
        // Ctrl+V: what is on the clipboard in place of the blocks.
        if (event.matches(StandardKey.Paste)) {
            event.accepted = true;
            if (EditorActions.suggesting) {
                EditorActions.deleteBlockAction.trigger(); // says why whole blocks are not changed
            } else if (!EditorActions.viewing) {
                root.kbAnchor = -1;
                CommandManager.pasteOverBlocks(m.selectedBlocks(), ReviewHelper.clipboardText());
            }
            return;
        }
        // Enter: into the text of the last one.
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            const blocks = m.selectedBlocks();
            root.kbAnchor = -1;
            m.clearSelection();
            m.requestFocus(blocks[blocks.length - 1], -1);
            event.accepted = true;
            return;
        }
        const last = m.topLevelCount() - 1;
        let delta = 0;
        if (event.key === Qt.Key_Up || event.key === Qt.Key_Left) delta = -1;
        else if (event.key === Qt.Key_Down || event.key === Qt.Key_Right) delta = 1;
        else if (event.key === Qt.Key_PageUp) delta = -root.pageRows;
        else if (event.key === Qt.Key_PageDown) delta = root.pageRows;
        else if (event.key === Qt.Key_Home && ctrl) delta = -last - 1;
        else if (event.key === Qt.Key_End && ctrl) delta = last + 1;
        if (delta === 0) {
            return;
        }
        if (root.kbAnchor < 0) {
            // A selection made with the mouse: extend it from its ends.
            const blocks = m.selectedBlocks();
            if (m.selectedIndices.length < blocks.length && !shift && !ctrl) {
                // Items of a list: a plain arrow ends the selection at its start or end.
                m.clearSelection();
                m.requestFocus(blocks[delta < 0 ? 0 : blocks.length - 1], delta < 0 ? 0 : -1);
                event.accepted = true;
                return;
            }
            const rows = blocks.map((block) => m.topLevelRow(block));
            root.kbAnchor = Math.min(...rows);
            root.kbCursor = Math.max(...rows);
            root.kbAnchorBlock = null;
        }
        if (shift) {
            const next = Math.max(0, Math.min(last, root.kbCursor + delta));
            if (next === root.kbAnchor && root.kbCursor !== root.kbAnchor && root.kbAnchorBlock) {
                // Back to where it started: the caret goes back in there.
                const b = root.kbAnchorBlock;
                const pos = root.kbAnchorPos;
                root.kbAnchor = -1;
                m.clearSelection();
                m.requestFocus(b, pos);
            } else {
                root.kbCursor = next;
                root.applyKeyboardSelection();
            }
            event.accepted = true;
            return;
        }
        if (!ctrl) {
            // A plain arrow ends the selection at its start or end.
            const a = Math.min(root.kbAnchor, root.kbCursor);
            const b = Math.max(root.kbAnchor, root.kbCursor);
            root.endKeyboardSelection(delta < 0 ? a : b, delta > 0);
            event.accepted = true;
            return;
        }
    }

    // Keys typed while a new block's editor is not there yet (after Enter) go to it once it is.
    TypeAhead {
        id: typeAhead
        window: root.Window.window
    }

    Connections {
        target: richDocumentHandler ? richDocumentHandler.treeModel : null
        function onFocusRequested(block, cursorPosition) {
            typeAhead.hold(block);
        }
        function onHasSelectionChanged() {
            if (!richDocumentHandler.treeModel.hasSelection) {
                root.kbAnchor = -1;
                root.selectionPress = Qt.point(-1, -1);
            }
        }
    }

    property Item activeItem: root.Window.activeFocusItem
    
    onActiveItemChanged: {
        if (activeItem) {
            if ("cursorRectangle" in activeItem) {
                ensureVisible(activeItem, activeItem.cursorRectangle.y, activeItem.cursorRectangle.height);
            } else {
                ensureVisible(activeItem, 0, activeItem.height, true);
            }
        }
    }

    Connections {
        target: root.activeItem
        ignoreUnknownSignals: true
        function onCursorRectangleChanged() {
            if (root.activeItem && "cursorRectangle" in root.activeItem) {
                ensureVisible(root.activeItem, root.activeItem.cursorRectangle.y, root.activeItem.cursorRectangle.height);
            }
        }
    }

    /// Scrolls so the cursor (or, with @p wholeItem, any part of the item) is in view.
    function ensureVisible(item, itemY, itemHeight, wholeItem = false) {
        if (!item || !blockListView.contentItem) return;
        
        let ancestorNode = item;
        let isInsideListView = false;
        while (ancestorNode) {
            if (ancestorNode === blockListView.contentItem) {
                isInsideListView = true;
                break;
            }
            ancestorNode = ancestorNode.parent;
        }
        
        if (!isInsideListView) return;
        
        let mappedPosition = item.mapToItem(blockListView.contentItem, 0, itemY);
        let itemTop = mappedPosition.y;
        let itemBottom = mappedPosition.y + itemHeight;
        
        let viewTop = blockListView.contentY;
        let viewBottom = blockListView.contentY + blockListView.height;
        
        let topPadding = Kirigami.Units.largeSpacing * 2;
        let bottomPadding = Kirigami.Units.gridUnit * 6;
        
        let minContentY = blockListView.originY;

        // Already in view: leave the scroll position alone (a click must not move
        // the note). The bottom band under the floating toolbar does not count.
        const visibleBottom = viewBottom - Kirigami.Units.gridUnit * 3;
        if (wholeItem ? (itemBottom > viewTop && itemTop < visibleBottom)
                      : (itemTop >= viewTop && itemBottom <= visibleBottom)) {
            return;
        }

        if (itemBottom + bottomPadding > viewBottom) {
            blockListView.contentY = (itemBottom + bottomPadding) - blockListView.height;
        } else if (itemTop - topPadding < viewTop) {
            blockListView.contentY = Math.max(minContentY, itemTop - topPadding);
        }
    }

    property real selectionStartContentX: 0
    property real selectionStartContentY: 0
    property real selectionCurrentContentX: 0
    property real selectionCurrentContentY: 0
    property bool isSelecting: false
    
    property var selectionStartBlock: null
    property point selectionPress: Qt.point(-1, -1) ///< where the button went down there, if dragOutOfText() found it

    /// Where a point of the window is in the content of the list of blocks.
    function contentPoint(scenePoint: point): point {
        return blockListView.contentItem.mapFromItem(null, scenePoint.x, scenePoint.y);
    }
    /// The delegate at a height in the content of a list of blocks, or the nearest one.
    function delegateAt(view: ListView, contentY: real): Item {
        let nearest = null;
        let distance = Infinity;
        for (const child of view.contentItem.children) {
            if (child.block === undefined || child.block === null || !child.visible) {
                continue;
            }
            const away = Math.max(child.y - contentY, contentY - child.y - child.height, 0);
            if (away < distance) {
                distance = away;
                nearest = child;
            }
        }
        return nearest;
    }
    function getIndexAtContentY(contentY: real): int {
        return root.delegateAt(blockListView, contentY)?.index ?? -1;
    }
    /// The innermost block there: in a list, the item's text.
    function blockAtContentY(contentY: real): var {
        let found = root.delegateAt(blockListView, contentY);
        while (found?.childView && !found.block.folded) {
            const inner = root.delegateAt(found.childView, found.childView.contentItem.mapFromItem(blockListView.contentItem, 0, contentY).y);
            if (!inner) {
                break;
            }
            found = inner;
        }
        return found?.block ?? null;
    }

    function updateSelection() {
        if (!isSelecting) return;

        if (!CommandManager.isInNote(root.selectionStartBlock)) { // (a sync may put others in its place)
            root.selectionStartBlock = root.blockAtContentY(root.selectionStartContentY);
        }
        richDocumentHandler.treeModel.selectBetween(root.selectionStartBlock, root.blockAtContentY(root.selectionCurrentContentY));
    }

    MouseArea {
        parent: root.Overlay.overlay
        anchors.fill: parent
        visible: richDocumentHandler.treeModel && richDocumentHandler.treeModel.hasSelection
        acceptedButtons: Qt.LeftButton
        propagateComposedEvents: true
        preventStealing: false
        onPressed: (mouse) => {
            mouse.accepted = false;
            if (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) {
                return; // adding to the selection (a row handle)
            }
            // A press on a selected row's handle drags the selection: it says so
            // while handling the same press, before this runs.
            EditorActions.keepSelection = false;
            Qt.callLater(() => {
                if (!EditorActions.keepSelection && richDocumentHandler.treeModel) {
                    richDocumentHandler.treeModel.clearSelection();
                }
                EditorActions.keepSelection = false;
            });
        }
    }

    Timer {
        id: autoScrollTimer
        interval: 16
        repeat: true
        running: root.isSelecting
        onTriggered: {
            let localY = selectionDragHandler.centroid.position.y;
            let edgeMargin = 40;
            let scrollSpeed = 0;

            if (localY < edgeMargin) {
                scrollSpeed = (localY - edgeMargin) * 0.5;
            } else if (localY > root.height - edgeMargin) {
                scrollSpeed = (localY - (root.height - edgeMargin)) * 0.5;
            }

            if (scrollSpeed !== 0) {
                let minContentY = blockListView.originY;
                let maxContentY = Math.max(minContentY, blockListView.contentHeight - blockListView.height + blockListView.originY);
                
                let newContentY = blockListView.contentY + scrollSpeed;
                if (newContentY < minContentY) newContentY = minContentY;
                if (newContentY > maxContentY) newContentY = maxContentY;
                
                if (newContentY !== blockListView.contentY) {
                    blockListView.contentY = newContentY;
                    root.selectionCurrentContentY = root.contentPoint(selectionDragHandler.centroid.scenePosition).y;
                    root.updateSelection();
                }
            }
        }
    }

    /// A drag that started in the text being edited (DragOutOfText) is in another block now: it selects blocks
    /// from here on. (Without the field, the handler below has the mouse.)
    function dragOutOfText(scenePress: point, scenePoint: point): void {
        const press = root.contentPoint(scenePress).y;
        const now = root.contentPoint(scenePoint).y;
        // (Not yet when the mouse only strays a little from the line.)
        const slack = Math.min(Math.abs(now - press), Kirigami.Units.gridUnit * 0.4);
        const from = root.blockAtContentY(press);
        const to = root.blockAtContentY(now);
        if (from !== to && from !== root.blockAtContentY(now > press ? now - slack : now + slack)) {
            root.leaveText();
            root.selectionStartBlock = from;
            root.selectionPress = scenePress;
            richDocumentHandler.treeModel.selectBetween(from, to);
        }
    }

    DragHandler {
        id: selectionDragHandler
        target: null
        onActiveChanged: {
            if (active) {
                // From where the button went down (the mouse is further already), as it was then: what
                // is below moves up or down a little when the text being edited is left.
                const outOfText = root.selectionPress.x >= 0; // (dragOutOfText saw it, this did not)
                const press = root.contentPoint(outOfText ? root.selectionPress : centroid.scenePressPosition);
                if (!outOfText) {
                    root.selectionStartBlock = root.blockAtContentY(press.y);
                }
                root.leaveText();
                const now = root.contentPoint(centroid.scenePosition);
                root.selectionStartContentX = press.x;
                root.selectionStartContentY = press.y;
                root.selectionCurrentContentX = now.x;
                root.selectionCurrentContentY = now.y;
                root.isSelecting = true;
                blockListView.interactive = false;
                root.updateSelection();
            } else {
                root.isSelecting = false;
                blockListView.interactive = true;
            }
        }
        onCentroidChanged: {
            if (active) {
                const now = root.contentPoint(centroid.scenePosition);
                root.selectionCurrentContentX = now.x;
                root.selectionCurrentContentY = now.y;
                root.updateSelection();
            }
        }
    }

    Rectangle {
        parent: blockListView.contentItem
        visible: root.isSelecting
        x: Math.min(root.selectionStartContentX, root.selectionCurrentContentX)
        y: Math.min(root.selectionStartContentY, root.selectionCurrentContentY)
        width: Math.abs(root.selectionCurrentContentX - root.selectionStartContentX)
        height: Math.abs(root.selectionCurrentContentY - root.selectionStartContentY)
        color: Qt.alpha(Kirigami.Theme.highlightColor, 0.3)
        border.color: Kirigami.Theme.highlightColor
        border.width: 1
        z: 99
    }

    // Files dropped from a file manager anywhere on the note: one block each
    // below the block they land on (images as images, other files as
    // attachments; an empty attachment block takes them itself).
    DropArea {
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: (drop) => {
            if (!drop.hasUrls || !richDocumentHandler.treeModel) {
                return;
            }
            let index = root.getIndexAtContentY(root.contentPoint(root.mapToItem(null, drop.x, drop.y)).y);
            let item = index >= 0 ? blockListView.itemAtIndex(index) : null;
            if (!item && blockListView.count > 0) {
                item = blockListView.itemAtIndex(blockListView.count - 1);
            }
            const block = item ? item.block : CommandManager.insertionTarget();
            if (block) {
                AttachmentHelper.dropFiles(block, drop.urls, false);
                drop.accept(Qt.CopyAction);
            }
        }
    }

    DelegateModel {
        id: treeDelegateModel
        model: richDocumentHandler.treeModel

        delegate: BlockChooser { }
    }

    RowLayout {
        id: blockRowLayout
        anchors.fill: parent

        ScrollView {
            id: blockScrollView
            Layout.fillHeight: true
            contentChildren: ListView {
                id: blockListView
                objectName: "noteBlocks" // its delegates are the note's top-level blocks (BlockTemplate.isTopLevel)
                property var selectedIndices: richDocumentHandler.treeModel ? richDocumentHandler.treeModel.selectedIndices : []
                model: treeDelegateModel
                // No current block: a list gives it the focus when rows are added or
                // removed (by a sync, say), away from the text being typed.
                currentIndex: -1
                keyNavigationEnabled: false // (keys a block does not use are nobody's: the list took the focus with them)
                Layout.fillWidth: true
                Layout.fillHeight: true
                synchronousDrag: true

                // The space below the last block: a click there continues the
                // note (into an empty last paragraph, or a new one).
                footer: Item {
                    width: blockListView.width
                    height: Math.max(Kirigami.Units.gridUnit * 4, blockListView.height / 2.0)

                    HoverHandler {
                        cursorShape: Qt.IBeamCursor
                    }
                    TapHandler {
                        onTapped: CommandManager.focusEndOfDocument()
                    }
                }
            }
            Layout.fillWidth: true
            ScrollBar.vertical: ScrollBar {
                id: verticalScrollBar
                parent: blockRowLayout
                policy: ScrollBar.AlwaysOn
                Layout.alignment: Qt.AlignRight
                Layout.fillHeight: true
            }
            // The top-level blocks keep a gutter on both sides for their handles (BlockTemplate.gutter).
            Layout.leftMargin: verticalScrollBar.width
            Layout.rightMargin:  {
                    if (root.tocPinned) {
                        if ((parent.width - Layout.maximumWidth - Kirigami.Units.largeSpacing * 4) * 0.5 > Kirigami.Units.gridUnit * 14.5) {
                            return Kirigami.Units.largeSpacing
                        } else {
                            return Kirigami.Units.gridUnit * 14.5
                        }
                    } else {
                        Kirigami.Units.largeSpacing
                    }
                }
            Layout.topMargin: Kirigami.Units.largeSpacing
            Layout.bottomMargin: Kirigami.Units.largeSpacing
            Layout.maximumWidth: Config.fullWidth ? Infinity : Kirigami.Units.gridUnit * Config.textWidth
            Layout.alignment: { if (root.tocPinned) {
                                    if ((parent.width - Layout.maximumWidth - Kirigami.Units.largeSpacing * 3 - Kirigami.Units.largeSpacing) * 0.5 > Kirigami.Units.gridUnit * 14.5 ) {
                                        Qt.AlignCenter
                                    } else {
                                        Qt.AlignRight
                                    }
                                } else {
                                    Qt.AlignCenter
                                }
                            }

        }

        // Comments and suggested edits (docs/review.md).
        ReviewPanel {
            id: reviewPanel
            visible: Config.showReview && root.width > Kirigami.Units.gridUnit * 30
            treeModel: root.richDocumentHandler ? root.richDocumentHandler.treeModel : null
            docLink: root.docLink
            Layout.fillHeight: true
            Layout.preferredWidth: Kirigami.Units.gridUnit * 17
            onShowRow: (row) => {
                if (row >= 0 && row < blockListView.count) {
                    blockListView.positionViewAtIndex(row, ListView.Center);
                }
            }
        }
    }

    Connections {
        target: root.richDocumentHandler
        function onRequestScrollToBlock(topLevelBlockIndex) {
            if (topLevelBlockIndex >= 0 && topLevelBlockIndex < blockListView.count) {
                blockListView.positionViewAtIndex(topLevelBlockIndex, ListView.Center);
            }
        }
    }
}
