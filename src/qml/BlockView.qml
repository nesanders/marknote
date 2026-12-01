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
                richDocumentHandler.treeModel.clearFocus();
                richDocumentHandler.treeModel.selectAll();
            }
            root.forceActiveFocus();
        }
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
    
    property int selectionStartIndex: -1
    property int selectionCurrentIndex: -1

    function getIndexAtContentY(yPos) {
        let children = blockListView.contentItem.children;
        let closestIndex = -1;
        let minDistance = Infinity;
        
        for (let i = 0; i < children.length; ++i) {
            let child = children[i];
            if (child.index !== undefined) {
                if (yPos >= child.y && yPos <= child.y + child.height) {
                    return child.index;
                }
                
                let distToTop = Math.abs(yPos - child.y);
                let distToBottom = Math.abs(yPos - (child.y + child.height));
                let dist = Math.min(distToTop, distToBottom);
                
                if (dist < minDistance) {
                    minDistance = dist;
                    closestIndex = child.index;
                }
            }
        }
        return closestIndex;
    }

    function updateSelection() {
        if (!isSelecting) return;
        
        selectionCurrentIndex = getIndexAtContentY(selectionCurrentContentY);
        
        if (selectionStartIndex !== -1 && selectionCurrentIndex !== -1) {
            let start = Math.min(selectionStartIndex, selectionCurrentIndex);
            let end = Math.max(selectionStartIndex, selectionCurrentIndex);
            
            let newSelected = [];
            for (let i = start; i <= end; ++i) {
                newSelected.push(i);
            }
            richDocumentHandler.treeModel.selectedIndices = newSelected;
        }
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
                    root.selectionCurrentContentY = localY + blockListView.contentY;
                    root.updateSelection();
                }
            }
        }
    }

    DragHandler {
        id: selectionDragHandler
        target: null
        onActiveChanged: {
            if (active) {
                if (richDocumentHandler && richDocumentHandler.treeModel) {
                    richDocumentHandler.treeModel.clearFocus();
                }
                root.forceActiveFocus();

                root.isSelecting = true;
                root.selectionStartContentX = centroid.position.x - blockListView.x + blockListView.contentX;
                root.selectionStartContentY = centroid.position.y - blockListView.y + blockListView.contentY;
                root.selectionCurrentContentX = centroid.position.x - blockListView.x + blockListView.contentX;
                root.selectionCurrentContentY = centroid.position.y - blockListView.y + blockListView.contentY;
                
                root.selectionStartIndex = root.getIndexAtContentY(root.selectionStartContentY);
                root.selectionCurrentIndex = root.selectionStartIndex;
                
                blockListView.interactive = false;
            } else {
                root.isSelecting = false;
                blockListView.interactive = true;
            }
        }
        onCentroidChanged: {
            if (active) {
                root.selectionCurrentContentX = centroid.position.x - blockListView.x + blockListView.contentX;
                root.selectionCurrentContentY = centroid.position.y - blockListView.y + blockListView.contentY;
                root.updateSelection();
            }
        }
    }

    Rectangle {
        visible: root.isSelecting
        x: Math.min(root.selectionStartContentX, root.selectionCurrentContentX) - blockListView.contentX + blockListView.x
        y: Math.min(root.selectionStartContentY, root.selectionCurrentContentY) - blockListView.contentY + blockListView.y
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
            const contentY = drop.y - blockListView.y + blockListView.contentY;
            let index = root.getIndexAtContentY(contentY);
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
                property var selectedIndices: richDocumentHandler.treeModel ? richDocumentHandler.treeModel.selectedIndices : []
                model: treeDelegateModel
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
            Layout.leftMargin: Kirigami.Units.largeSpacing * 3 + verticalScrollBar.width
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
                    blockListView.currentIndex = row;
                }
            }
        }
    }

    Connections {
        target: root.richDocumentHandler
        function onRequestScrollToBlock(topLevelBlockIndex) {
            if (topLevelBlockIndex >= 0 && topLevelBlockIndex < blockListView.count) {
                blockListView.positionViewAtIndex(topLevelBlockIndex, ListView.Center);
                blockListView.currentIndex = topLevelBlockIndex;
            }
        }
    }
}
