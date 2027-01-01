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
    /// How much of the bottom is under the toolbar.
    property real covered: Kirigami.Units.gridUnit * 3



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
    /// Ctrl+J: in the text being edited, or in all that is selected.
    function joinLines(): void {
        const m = richDocumentHandler.treeModel;
        if (m.hasSelection) {
            CommandManager.joinLinesOf(m.selectedBlocks());
        } else {
            root.activeItem?.joinLines?.();
        }
    }
    /// The field with the caret, or what it is in, that has a function of its own for a key (a row of a to-do block).
    function fieldWith(name: string): Item {
        for (let at = root.activeItem; at && at !== root; at = at.parent) {
            if (typeof at[name] === "function") {
                return at;
            }
        }
        return null;
    }
    /// What the keys for blocks act on: all that is selected, or the block with the caret.
    function keyBlocks(): var {
        const m = richDocumentHandler.treeModel;
        if (m.hasSelection) {
            return m.selectedBlocks();
        }
        const block = m.focusedBlock();
        return CommandManager.isInNote(block) ? [block] : [];
    }
    /// The block with the caret, with what was typed in it parsed: before it is copied or moved, not after
    /// that (an undo would undo only the parsing, or the typing with it).
    function typedBlock(): var {
        const m = richDocumentHandler.treeModel;
        const block = m.focusedBlock();
        if (!CommandManager.isInNote(block)) {
            return null;
        }
        const line = m.lineOf(block);
        if (line >= 0) {
            root.leaveText();
        }
        return CommandManager.isInNote(block) ? block : m.lineAt(line);
    }
    /// Ctrl+D.
    function duplicateBlocks(): void {
        const row = root.fieldWith("duplicateRow");
        if (row) {
            row.duplicateRow();
            return;
        }
        const m = richDocumentHandler.treeModel;
        if (m.hasSelection) {
            CommandManager.duplicateBlocks(m.selectedBlocks(), null, 0);
            return;
        }
        const pos = Math.max(0, m.focusedBlockCursorPos());
        const block = root.typedBlock();
        if (block) {
            CommandManager.duplicateBlocks([block], block, pos);
        }
    }
    /// Ctrl+K.
    function deleteBlocks(): void {
        const row = root.fieldWith("deleteRow");
        if (row) {
            row.deleteRow();
            return;
        }
        CommandManager.deleteBlocks(root.keyBlocks(), true);
    }
    /// Ctrl+Shift+Up and Down.
    function moveBlocks(delta: int): void {
        const row = root.fieldWith("moveRow");
        if (row) {
            row.moveRow(delta);
            return;
        }
        const m = richDocumentHandler.treeModel;
        if (m.hasSelection) {
            CommandManager.moveBlocksBy(m.selectedBlocks(), delta);
            return;
        }
        const pos = m.focusedBlockCursorPos();
        const block = root.typedBlock();
        if (block) {
            CommandManager.moveBlockBy(block, delta);
            m.requestFocus(block, pos);
        }
    }
    /// Another case for what is selected, or for the word at the caret (0 upper, 1 lower, 2 capitals).
    function changeCase(how: int): void {
        const m = richDocumentHandler.treeModel;
        if (m.hasSelection) {
            CommandManager.changeCaseOf(m.selectedBlocks(), how);
            return;
        }
        const own = root.fieldWith("changeCase");
        if (own) {
            own.changeCase(how);
            return;
        }
        // Code, or a cell of a table.
        const field = root.activeItem;
        if (!field || field.readOnly !== false || field.selectionStart === undefined) {
            return;
        }
        const was = field.text;
        const r = CommandManager.changedCase(was, field.selectionStart, field.selectionEnd, how, m.focusedBlock()?.data.type !== MDOptions.ElementType.Code);
        if (r.text === was) {
            return;
        }
        let from = 0;
        while (was[from] === r.text[from]) ++from;
        let end = 0;
        while (end < was.length - from && end < r.text.length - from && was[was.length - 1 - end] === r.text[r.text.length - 1 - end]) ++end;
        field.remove(from, was.length - end);
        field.insert(from, r.text.slice(from, r.text.length - end));
        field.select(r.from, r.to);
    }
    /// Colors what is selected, or the word at the caret (docs/colors.md). @p look: {color} or {back}, a name of the
    /// palette or "" for none; empty: the one used last, or none where it is that already.
    function colorText(look: var): void {
        const m = richDocumentHandler.treeModel;
        if (m.hasSelection) {
            CommandManager.colorOf(m.selectedBlocks(), look);
        } else {
            root.fieldWith("colorText")?.colorText(look);
        }
    }
    /// The colors there: {color, back}.
    function lookNow(): var {
        const m = richDocumentHandler.treeModel;
        return m.hasSelection ? CommandManager.lookOf(m.selectedBlocks()) : root.fieldWith("lookNow")?.lookNow() ?? {};
    }
    /// Shows a block, with the caret at its start.
    function goToBlock(block): void {
        if (!block) {
            return;
        }
        richDocumentHandler.treeModel.requestFocus(block, 0);
        let top = block;
        while (top.parent && top.parent.parent) {
            top = top.parent;
        }
        const row = top.parent ? top.parent.children.indexOf(top) : -1;
        if (row >= 0) {
            Qt.callLater(() => blockListView.positionViewAtIndex(row, top === block ? ListView.Beginning : ListView.Contain));
        }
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
    // Ctrl+Shift+Home/End): whole blocks, and items of a list, are selected, from
    // the one the selection started in (the anchor) to the moving end.
    property var kbAnchor: null
    property var kbCursor: null
    property var kbAnchorBlock: null
    property int kbAnchorPos: 0
    property bool kbMoving: false
    readonly property int pageRows: Math.max(1, Math.round(blockListView.height / (Kirigami.Units.gridUnit * 2.5)))

    /// From a text block being edited: starts a selection of blocks @p delta lines on (±Infinity: the note's start/end).
    function extendBlockSelection(block, cursorPos: int, delta: real): bool {
        const m = richDocumentHandler ? richDocumentHandler.treeModel : null;
        const line = m ? m.lineOf(block) : -1;
        if (line < 0) {
            return false;
        }
        // Leave the block first: its edits are committed (and parsed) now.
        root.leaveText();
        const inNote = CommandManager.isInNote(block); // (what was typed may be another block now)
        root.kbAnchor = m.lineAt(inNote ? m.lineOf(block) : line);
        root.kbAnchorBlock = inNote ? block : root.kbAnchor;
        root.kbAnchorPos = cursorPos;
        root.kbCursor = root.kbAnchor;
        root.moveKeyboardSelection(delta);
        return true;
    }
    function moveKeyboardSelection(delta: real): void {
        root.kbMoving = true;
        root.kbCursor = richDocumentHandler.treeModel.extendLines(root.kbAnchor, root.kbCursor, Math.max(-1e9, Math.min(1e9, delta)));
        root.kbMoving = false;
        root.showLine(root.kbCursor, delta, 4);
    }
    /// Scrolls to a line the selection was moved to by @p delta.
    function showLine(line, delta: real, tries: int): void {
        const row = richDocumentHandler.treeModel.topLevelRow(line);
        if (Math.abs(delta) === Infinity) {
            blockListView.positionViewAtIndex(row, delta < 0 ? ListView.Beginning : ListView.End);
            return;
        }
        const holders = [];
        for (let at = line; at?.parent; at = at.parent) {
            holders.unshift(at);
        }
        let view = blockListView;
        let item = null;
        for (const holder of holders) {
            item = Array.from(view?.contentItem.children ?? []).find((child) => child.block === holder) ?? null;
            if (!item) {
                break;
            }
            view = item.childView ?? null;
        }
        if (item) {
            root.ensureVisible(item, 0, Math.min(item.height, blockListView.height / 2));
        } else if (tries > 0) {
            // Not made yet: closer to it, then again.
            if (view === blockListView) {
                blockListView.positionViewAtIndex(row, delta < 0 ? ListView.End : ListView.Beginning);
            } else {
                blockListView.contentY += (delta < 0 ? -1 : 1) * blockListView.height / 2;
            }
            Qt.callLater(root.showLine, line, delta, tries - 1);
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
            CommandManager.typeOverBlocks(m.selectedBlocks(), event.text);
            return;
        }
        // Ctrl+V: what is on the clipboard in place of the blocks.
        if (event.matches(StandardKey.Paste)) {
            event.accepted = true;
            if (EditorActions.suggesting) {
                EditorActions.deleteBlockAction.trigger(); // says why whole blocks are not changed
            } else if (!EditorActions.viewing) {
                CommandManager.pasteOverBlocks(m.selectedBlocks(), ReviewHelper.clipboardText());
            }
            return;
        }
        // Enter: into the text of the last one.
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            const blocks = m.selectedBlocks();
            const last = blocks[blocks.length - 1];
            m.requestFocus(last.type === MDOptions.ElementType.ListItem ? last : m.selectedLine(true), -1);
            event.accepted = true;
            return;
        }
        let delta = 0;
        if (event.key === Qt.Key_Up || event.key === Qt.Key_Left) delta = -1;
        else if (event.key === Qt.Key_Down || event.key === Qt.Key_Right) delta = 1;
        else if (event.key === Qt.Key_PageUp) delta = -root.pageRows;
        else if (event.key === Qt.Key_PageDown) delta = root.pageRows;
        else if (event.key === Qt.Key_Home && ctrl) delta = -Infinity;
        else if (event.key === Qt.Key_End && ctrl) delta = Infinity;
        if (delta !== 0 && shift) {
            if (!root.kbAnchor || !root.kbCursor) {
                // A selection made with the mouse: extend it from its ends.
                root.kbAnchor = m.selectedLine(false);
                root.kbCursor = m.selectedLine(true);
                root.kbAnchorBlock = null;
            }
            const from = root.kbCursor;
            root.moveKeyboardSelection(delta);
            if (root.kbCursor === root.kbAnchor && from !== root.kbAnchor && root.kbAnchorBlock) {
                // Back to where it started: the caret goes back in there.
                m.requestFocus(root.kbAnchorBlock, root.kbAnchorPos);
            }
            event.accepted = true;
        } else if (delta !== 0 && !ctrl) {
            // A plain arrow ends the selection at its start or end.
            m.requestFocus(m.selectedLine(delta > 0), delta > 0 ? -1 : 0);
            event.accepted = true;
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
        function onFocusRequestedOnTable(block, row, column, cursorPosition) {
            typeAhead.hold(block);
        }
        function onSelectedBlocksChanged() {
            if (!root.kbMoving) {
                root.kbAnchor = null; // (selected in another way since)
            }
        }
        function onHasSelectionChanged() {
            if (!richDocumentHandler.treeModel.hasSelection) {
                root.selectionPress = Qt.point(-1, -1);
            } else {
                typeAhead.giveUp(); // no caret comes now (the copies of several blocks are selected): keys are for the selection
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
        let bottomPadding = root.covered + Kirigami.Units.gridUnit * 3;
        
        let minContentY = blockListView.originY;

        // Already in view: leave the scroll position alone (a click must not move
        // the note). The bottom band under the toolbar does not count.
        const visibleBottom = viewBottom - root.covered;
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

    // Files dropped from a file manager anywhere on the note: one block each,
    // where the mark shows it, between two blocks or in place of a new one with
    // nothing in it (images as images, other files as attachments).
    DropArea {
        id: fileDrop
        anchors.fill: parent
        z: 100 // before the text fields, which would take the files' addresses as text
        keys: ["text/uri-list", "application/vnd.portal.filetransfer"]

        property Item target: null
        function mark(item: Item, place: int): void {
            if (fileDrop.target && fileDrop.target !== item) {
                fileDrop.target.dropAbove = fileDrop.target.dropBelow = fileDrop.target.dropInto = false;
            }
            fileDrop.target = item;
            if (item) {
                item.dropSeen = true;
                item.dropAbove = place === CommandManager.AboveBlock;
                item.dropBelow = place === CommandManager.BelowBlock;
                item.dropInto = place === CommandManager.IntoBlock;
            }
        }
        /// The top-level block at a point of this area, and where in relation to it.
        function aim(x: real, y: real): var {
            const at = root.contentPoint(fileDrop.mapToItem(null, x, y)).y;
            const item = root.delegateAt(blockListView, at);
            return item ? { item: item, place: CommandManager.filePlace(item.block, at < item.y + item.height / 2) } : null;
        }

        onEntered: (drag) => {
            if (EditorActions.viewing || drag.source !== null || !richDocumentHandler.treeModel) {
                drag.accepted = false;
            }
        }
        onPositionChanged: (drag) => {
            const to = fileDrop.aim(drag.x, drag.y);
            fileDrop.mark(to?.item ?? null, to?.place ?? 0);
        }
        onExited: fileDrop.mark(null, 0)
        onDropped: (drop) => {
            fileDrop.mark(null, 0);
            const sandbox = "application/vnd.portal.filetransfer";
            const transfer = drop.formats.includes(sandbox) ? drop.getDataAsString(sandbox) : "";
            const to = fileDrop.aim(drop.x, drop.y);
            const block = to ? to.item.block : CommandManager.insertionTarget();
            if (block) {
                AttachmentHelper.dropFiles(block, drop.urls, transfer, to ? to.place : CommandManager.BelowBlock);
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
