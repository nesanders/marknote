// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.kirigami as Kirigami
import org.kde.marknote

/// A to-do block (docs/todo.md): open items, a collapsible Done section and
/// an "Add item" field. Every change rewrites the block's markdown through
/// TodoHelper and is applied as one undoable edit.
BlockTemplate {
    id: root

    isFinalBlock: true

    topMargin: Kirigami.Units.mediumSpacing
    bottomMargin: Kirigami.Units.mediumSpacing

    readonly property string todoMd: root.block.data.todo ?? ""
    TodoModel {
        id: todo
        markdown: root.todoMd
    }
    property bool doneExpanded: false
    // (No mouse to hover with: what shows on hovering a row is there anyway.)
    readonly property bool byTouch: Kirigami.Settings.isMobile || Kirigami.Settings.hasTransientTouchInput

    // The rows and the "Add item" field, from inside blockComponent (its ids are not seen here).
    property Repeater rows: null
    property Item adder: null

    readonly property int fontSize: Math.max(4, Math.round(Config.editorFont.pointSize * Config.editorZoom / 100))
    /// How high a row is before it is made: its field, or the calendar button (no date yet).
    readonly property real plainFieldHeight: Math.ceil(EditorActions.textLineHeight) + 2 * Math.round(Kirigami.Units.smallSpacing * 0.75)
    readonly property real plainRowHeight: Math.max(plainFieldHeight, Kirigami.Units.iconSizes.small + Kirigami.Units.smallSpacing * 2)
    FontMetrics {
        id: noteMetrics
        font: Kirigami.Theme.smallFont
    }

    // Text typed into an item, not saved yet: {line, text}. Every operation
    // starts from base(), which includes it, so a click elsewhere never loses it.
    property var pendingEdit: null

    function base(): string {
        const p = root.pendingEdit;
        return p ? TodoHelper.setText(root.todoMd, p.line, p.text) : root.todoMd;
    }

    /// What is typed is being saved: the field it is typed in stays as it is.
    property bool savingTyped: false

    function commit(markdown: string): void {
        pendingTimer.stop();
        root.savingTyped = root.pendingEdit !== null;
        root.pendingEdit = null;
        if (markdown !== root.todoMd) {
            CommandManager.editTodo(root.block, markdown);
        }
        root.savingTyped = false;
    }

    // Typed text is saved shortly after typing stops (so saving the note or
    // quitting right after typing keeps it).
    Timer {
        id: pendingTimer
        interval: 600
        onTriggered: if (root.pendingEdit) root.commit(root.base())
    }

    /// Moves the open item on @p line of this block into @p target (another
    /// BlockTodo) at position @p to, both blocks in one undo step.
    function giveTo(target: Item, line: int, to: int): void {
        const out = TodoHelper.transferItem(root.base(), line, target.base(), to);
        if (out.length !== 2) {
            return;
        }
        pendingTimer.stop();
        root.pendingEdit = null;
        target.pendingEdit = null;
        CommandManager.editTodos(root.block, out[0], target.block, out[1]);
    }

    /// Puts the cursor in open item @p index at @p position (-1: the end), after
    /// rows were rebuilt. No items: the "Add item" field.
    function focusItem(index: int, position = -1): void {
        Qt.callLater(() => {
            const row = root.rows.itemAt(Math.min(index, root.rows.count - 1));
            if (row) {
                row.focusText(position);
            } else {
                root.focusAddField(position);
            }
        });
    }

    function focusAddField(position = -1): void {
        root.adder.forceActiveFocus();
        root.adder.cursorPosition = position < 0 ? root.adder.length : Math.min(position, root.adder.length);
    }

    /// Saves typed text before the caret leaves the block.
    function flush(): void {
        if (root.pendingEdit) {
            root.commit(root.base());
        }
    }

    /// An edit that adds, removes or merges items: every row shows its item
    /// again (also the one being typed in), then the caret goes to @p index.
    function commitItems(markdown: string, index: int, position: int): void {
        root.commit(markdown);
        for (let i = 0; i < root.rows.count; ++i) {
            const row = root.rows.itemAt(i);
            if (row) {
                row.showItem();
            }
        }
        if (index >= 0) {
            root.focusItem(index, position);
        }
    }

    /// Enter on an empty item (or in an empty "Add item" field): the list ends
    /// there, as in Notion. The item goes and the caret moves to a new paragraph below.
    function leaveBlock(line: int): void {
        if (line >= 0) {
            root.commitItems(TodoHelper.removeItem(root.base(), line), -1, -1); // no caret in the block
        } else {
            root.flush();
        }
        Qt.callLater(() => CommandManager.insertParagraphBelow(root.block, ""));
    }

    function takeCaret(position: int): void {
        if (position >= 0 && root.rows.count > 0) {
            root.focusItem(0, position);
        } else {
            root.focusAddField(position);
        }
    }

    // Arrow keys from the blocks around (CommandManager.moveToPreviousBlock / moveToNextBlock):
    // a position >= 0 is the column in the first item, -1 the "Add item" field.
    Connections {
        target: root.cppModel
        function onEditsFlushRequested() {
            root.flush();
        }
        function onFocusRequested(requestedBlock, cursorPosition) {
            if (requestedBlock === root.block) {
                root.takeCaret(cursorPosition);
            }
        }
    }

    /// Caret keys shared by the items and the "Add item" field (@p index: the
    /// row, rows.count for "Add item"). Returns whether it handled @p event.
    function navigate(event, field: Item, index: int): bool {
        if (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) {
            return false;
        }
        const count = root.rows.count;
        const pos = field.cursorPosition;
        const noSelection = field.selectedText.length === 0;
        switch (event.key) {
        case Qt.Key_Up:
            if (index > 0) {
                root.flush();
                root.focusItem(index - 1, pos);
            } else {
                root.flush();
                CommandManager.moveToPreviousBlock(root.block, field.text, pos);
            }
            return true;
        case Qt.Key_Down:
            root.flush();
            if (index < count - 1) {
                root.focusItem(index + 1, pos);
            } else if (index === count - 1) {
                root.focusAddField(pos);
            } else {
                CommandManager.moveToNextBlock(root.block, field.text, pos);
            }
            return true;
        case Qt.Key_Left:
            if (pos !== 0 || !noSelection) {
                return false;
            }
            root.flush();
            if (index > 0) {
                root.focusItem(index - 1, -1);
            } else {
                CommandManager.moveToPreviousBlock(root.block, "", 1000000); // the end of its last line
            }
            return true;
        case Qt.Key_Right:
            if (pos !== field.length || !noSelection) {
                return false;
            }
            root.flush();
            if (index < count - 1) {
                root.focusItem(index + 1, 0);
            } else if (index === count - 1) {
                root.focusAddField(0);
            } else {
                CommandManager.moveToNextBlock(root.block, "", 0);
            }
            return true;
        }
        return false;
    }

    TodoDueDialog {
        id: dueDialog
        property int line: -1
        onPicked: (date) => root.commit(TodoHelper.setDue(root.base(), line, date))
    }

    // (Made when first opened.)
    Loader {
        id: sortMenu
        active: false
        sourceComponent: QQC2.Menu {
            QQC2.MenuItem {
                text: i18nc("@action:inmenu to-do order", "Manual Order")
                checkable: true
                autoExclusive: true
                checked: todo.sort !== "due"
                onTriggered: root.commit(TodoHelper.setSort(root.base(), "manual"))
            }
            QQC2.MenuItem {
                text: i18nc("@action:inmenu to-do order", "By Due Date")
                checkable: true
                autoExclusive: true
                checked: todo.sort === "due"
                onTriggered: root.commit(TodoHelper.setSort(root.base(), "due"))
            }
        }
    }

    component DueChip: QQC2.AbstractButton {
        id: chip

        required property string due
        property bool muted: false
        readonly property string state_: muted ? "" : TodoHelper.dueState(due)
        readonly property color tint: state_ === "overdue" ? Kirigami.Theme.negativeTextColor
                                    : state_ === "today" ? Kirigami.Theme.neutralTextColor
                                    : Kirigami.Theme.disabledTextColor

        leftPadding: Kirigami.Units.smallSpacing * 1.5
        rightPadding: Kirigami.Units.smallSpacing * 1.5
        topPadding: Kirigami.Units.smallSpacing / 2
        bottomPadding: Kirigami.Units.smallSpacing / 2
        hoverEnabled: true

        QQC2.ToolTip.visible: hovered && !muted
        QQC2.ToolTip.text: i18nc("@info:tooltip %1 is a date such as Tomorrow or Mar 4", "Due %1", TodoHelper.dateLabel(chip.due))
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

        contentItem: QQC2.Label {
            text: "📅 " + TodoHelper.dateLabel(chip.due)
            color: chip.state_ === "" ? Kirigami.Theme.textColor : chip.tint
            opacity: chip.muted ? 0.6 : 1
            font: Kirigami.Theme.smallFont
        }

        background: Rectangle {
            radius: height / 2
            color: Qt.alpha(chip.tint, chip.hovered && !chip.muted ? 0.25 : 0.12)
            border.width: chip.state_ === "" ? 0 : 1
            border.color: Qt.alpha(chip.tint, 0.4)
        }
    }

    blockComponent: Item {
        implicitHeight: content.implicitHeight

        Component.onCompleted: {
            root.rows = openRepeater;
            root.adder = addField;
            if (root.cppModel?.focusedBlock() === root.block) { // asked for before it was here (undo brought it back)
                root.takeCaret(root.cppModel.focusedBlockCursorPos());
            }
        }

        ColumnLayout {
            id: content

            // Lined up with the note's text; the row grips sit where list bullets do.
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: 0

            // Header: what this is, and how the open items are ordered.
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Icon {
                    source: "checkbox"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                    opacity: 0.6
                }

                QQC2.Label {
                    text: i18nc("@title to-do block", "To-do")
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }

                Item {
                    Layout.fillWidth: true
                }

                QQC2.ToolButton {
                    id: sortButton
                    text: todo.sort === "due" ? i18nc("@action:button to-do order", "By Due Date") : i18nc("@action:button to-do order", "Manual Order")
                    icon.name: "view-sort"
                    font: Kirigami.Theme.smallFont
                    display: QQC2.AbstractButton.TextBesideIcon
                    flat: true
                    onClicked: {
                        sortMenu.active = true;
                        sortMenu.item.popup(sortButton, 0, sortButton.height);
                    }

                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.text: i18nc("@info:tooltip", "Order of the open items")
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
            }

            // Open items. Each row has a grip to drag it to another place.
            Item {
                Layout.fillWidth: true
                implicitHeight: openList.implicitHeight

                NearbyRows {
                    id: openList
                    anchors.left: parent.left
                    anchors.right: parent.right
                    view: root.ListView.view
                    rows: openRepeater
                    plainHeight: root.plainRowHeight

                    property int dragFrom: -1 // row being dragged
                    property int slot: -1 // gap it would land in: 0 = above the first row
                    property bool foreign: false // the row being dragged here is from another block

                    function slotAt(y: real): int {
                        let n = 0;
                        for (let i = 0; i < openRepeater.count; ++i) {
                            const it = openRepeater.itemAt(i);
                            if (it && y > it.y + it.height / 2) {
                                n = i + 1;
                            }
                        }
                        return n;
                    }
                    function finishDrag(line: int): void {
                        const from = dragFrom;
                        const to = slot > from ? slot - 1 : slot;
                        dragFrom = -1;
                        slot = -1;
                        if (from >= 0 && to >= 0 && to !== from) {
                            root.commit(TodoHelper.moveItem(root.base(), line, to));
                        }
                    }

                    // Rows dragged from another to-do block land here too.
                    DropArea {
                        parent: openList.parent
                        anchors.fill: parent
                        anchors.bottomMargin: -Kirigami.Units.gridUnit // the gap before "Add item"
                        keys: ["application/x-marknote-todo-item"]
                        // (Moves inside this block are tracked by the grip itself.)
                        onPositionChanged: (drag) => {
                            if (drag.source.todoBlock !== root) {
                                openList.slot = openList.slotAt(drag.y);
                                openList.foreign = true;
                            }
                        }
                        onEntered: (drag) => {
                            if (drag.source.todoBlock !== root) {
                                openList.slot = openList.slotAt(drag.y);
                                openList.foreign = true;
                            }
                        }
                        onExited: {
                            if (openList.foreign) {
                                openList.slot = -1;
                                openList.foreign = false;
                            }
                        }
                        onDropped: (drop) => {
                            const src = drop.source.todoBlock;
                            const slot = openList.slot;
                            openList.foreign = false;
                            if (src === root) {
                                // A move inside this block: the grip finishes it on release.
                                drop.accepted = false;
                                return;
                            } else {
                                openList.slot = -1;
                                // After the drag has ended in the source block (its rows change).
                                const line = drop.source.line;
                                Qt.callLater(() => src.giveTo(root, line, slot));
                            }
                            drop.accept(Qt.MoveAction);
                        }
                    }

                    Repeater {
                        id: openRepeater
                        // Rows (and the field being typed in) stay when others come, go or change.
                        model: todo.open

                        delegate: NearbyRow {
                            id: openRow

                            required property int line
                            required property string itemText
                            required property string due
                            required property string notes

                            list: openList
                            extraHeight: (notes.length > 0 ? notes.split("\n").length * noteMetrics.height + Kirigami.Units.smallSpacing : 0)
                                         - (due.length > 0 ? root.plainRowHeight - root.plainFieldHeight : 0)
                            opacity: openList.dragFrom === openRow.index ? 0.35 : 1

                            function focusText(position: int): void {
                                openRow.held = true;
                                openRow.item.focusText(position);
                            }
                            /// The field shows the item's text (again).
                            function showItem(): void {
                                openRow.item?.showItem();
                            }

                            content: ColumnLayout {
                                id: rowContent
                                spacing: 0

                                function focusText(position: int): void {
                                    itemField.forceActiveFocus();
                                    itemField.cursorPosition = position < 0 ? itemField.length : Math.min(position, itemField.length);
                                }
                                function showItem(): void {
                                    itemField.text = openRow.itemText;
                                }

                                // The grip and the calendar button are made when the row is first pointed at or edited.
                                readonly property bool inUse: rowHover.hovered || itemField.activeFocus || root.byTouch
                                property bool used: false
                                onInUseChanged: if (inUse) used = true
                                Component.onCompleted: if (inUse) used = true

                                readonly property bool busy: itemField.activeFocus || (grip.item?.pressed ?? false)
                                onBusyChanged: openRow.held = busy

                                // Another text in this row (or another item: sorted). Not a binding: the
                                // field being typed in keeps what is typed, spaces at its end too.
                                Connections {
                                    target: openRow
                                    function onItemTextChanged(): void {
                                        if (itemField.activeFocus) {
                                            if (root.savingTyped || root.pendingEdit) {
                                                return;
                                            }
                                            const position = itemField.cursorPosition; // (undone, or changed by a sync)
                                            rowContent.showItem();
                                            itemField.cursorPosition = Math.min(position, itemField.length);
                                        } else {
                                            rowContent.showItem();
                                        }
                                    }
                                }

                                HoverHandler {
                                    id: rowHover
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: Kirigami.Units.smallSpacing

                                    // Drag to reorder (the block switches to manual order).
                                    Loader {
                                        id: grip
                                        Layout.preferredWidth: Kirigami.Units.gridUnit
                                        Layout.fillHeight: true
                                        active: rowContent.used

                                        sourceComponent: Item {
                                            readonly property alias pressed: gripArea.pressed
                                            property bool made: false // (fades in, also the first time)
                                            Component.onCompleted: made = true
                                            opacity: !made ? 0 : gripArea.containsMouse || gripArea.pressed ? 0.9 : (rowHover.hovered || itemField.activeFocus ? 0.35 : 0)
                                            Behavior on opacity { NumberAnimation { duration: Kirigami.Units.shortDuration } }

                                            Text {
                                                text: "\u205D\u205D"
                                                color: Kirigami.Theme.textColor
                                                anchors.centerIn: parent
                                            }

                                            // What is dragged: an invisible point under the cursor, found
                                            // by the drop areas of this and other to-do blocks.
                                            Item {
                                                id: dragPoint
                                                width: 1
                                                height: 1
                                                // At the grip's corner; the hot spot is where it was pressed.
                                                Drag.hotSpot.x: gripArea.pressX
                                                Drag.hotSpot.y: gripArea.pressY
                                                readonly property Item todoBlock: root
                                                readonly property int line: openRow.line
                                                Drag.active: gripArea.drag.active
                                                Drag.keys: ["application/x-marknote-todo-item"]
                                            }

                                            MouseArea {
                                                id: gripArea
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                preventStealing: true
                                                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                                property real pressX: 0
                                                property real pressY: 0
                                                drag.target: dragPoint
                                                drag.threshold: 2
                                                drag.smoothed: false // follow the cursor exactly (the drop point is the cursor)
                                                onPressed: (mouse) => {
                                                    pressX = mouse.x;
                                                    pressY = mouse.y;
                                                    openList.dragFrom = openRow.index;
                                                    openList.slot = openRow.index;
                                                }
                                                onPositionChanged: (mouse) => {
                                                    if (pressed) {
                                                        const p = mapToItem(openList, mouse.x, mouse.y);
                                                        const inside = p.x >= -Kirigami.Units.gridUnit && p.x <= openList.width && p.y >= 0 && p.y <= openList.height + Kirigami.Units.gridUnit;
                                                        openList.slot = inside ? openList.slotAt(p.y) : -1;
                                                    }
                                                }
                                                onReleased: {
                                                    // Another block's drop area takes the item; else it moves in this block.
                                                    const taken = dragPoint.Drag.active && dragPoint.Drag.drop() !== Qt.IgnoreAction;
                                                    if (!taken) {
                                                        openList.finishDrag(openRow.line);
                                                    }
                                                    openList.dragFrom = -1;
                                                    openList.slot = -1;
                                                    dragPoint.x = 0;
                                                    dragPoint.y = 0;
                                                }
                                                onCanceled: {
                                                    dragPoint.Drag.cancel();
                                                    openList.dragFrom = -1;
                                                    openList.slot = -1;
                                                }

                                                QQC2.ToolTip.visible: containsMouse && !pressed
                                                QQC2.ToolTip.text: i18nc("@info:tooltip", "Drag to reorder, or onto another to-do list")
                                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                            }
                                        }
                                    }

                                    TaskCheckBox {
                                        id: openCheck
                                        Layout.alignment: Qt.AlignVCenter
                                        checked: false
                                        onClicked: {
                                            checked = false; // (the row can stay, for another item)
                                            root.commit(TodoHelper.toggle(root.base(), openRow.line));
                                        }

                                        QQC2.ToolTip.visible: hovered
                                        QQC2.ToolTip.text: i18nc("@info:tooltip", "Mark as done")
                                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                    }

                                    QQC2.TextField {
                                        id: itemField

                                        DragOutOfText {}
                                        Layout.fillWidth: true
                                        Component.onCompleted: text = openRow.itemText
                                        placeholderText: i18nc("@info:placeholder", "To-do")
                                        placeholderTextColor: Kirigami.Theme.disabledTextColor
                                        background: null
                                        leftPadding: 0
                                        // Compact rows, as in Notion.
                                        topPadding: Math.round(Kirigami.Units.smallSpacing * 0.75)
                                        bottomPadding: Math.round(Kirigami.Units.smallSpacing * 0.75)
                                        font.pointSize: root.fontSize
                                        font.family: Config.editorFont.family
                                        // Hidden behind the rendered text until it is edited.
                                        color: itemRendered.active ? "transparent" : Kirigami.Theme.textColor

                                        // Markdown in the item (links, emphasis…): rendered, page links as chips.
                                        Loader {
                                            id: itemRendered
                                            anchors.fill: parent
                                            active: !itemField.activeFocus && EditorActions.hasMarkup(itemField.text)
                                            sourceComponent: InlineMarkdownView {
                                                markdown: itemField.text
                                                font.pointSize: root.fontSize
                                                font.family: Config.editorFont.family
                                                verticalAlignment: TextEdit.AlignVCenter
                                                leftPadding: itemField.leftPadding
                                                onClicked: (index) => {
                                                    itemField.forceActiveFocus();
                                                    itemField.cursorPosition = Math.max(0, Math.min(index, itemField.length));
                                                }
                                            }
                                        }

                                        onTextEdited: {
                                            root.pendingEdit = { line: openRow.line, text: text };
                                            pendingTimer.restart();
                                        }
                                        onEditingFinished: {
                                            if (root.pendingEdit) {
                                                root.commit(root.base());
                                            }
                                        }
                                        // The keys for blocks, for this item (BlockView).
                                        function deleteRow(): void {
                                            if (openRepeater.count === 1) {
                                                CommandManager.deleteBlocks([root.block], true); // the last one: the block too
                                                return;
                                            }
                                            const index = openRow.index;
                                            root.commitItems(TodoHelper.removeItem(root.base(), openRow.line), Math.min(index, openRepeater.count - 2), 0);
                                        }
                                        function duplicateRow(): void {
                                            const at = cursorPosition;
                                            const out = TodoHelper.duplicateItem(root.base(), openRow.line);
                                            if (out.index >= 0) {
                                                root.commitItems(out.markdown, out.index, at);
                                            }
                                        }
                                        function moveRow(delta: int): void {
                                            const to = openRow.index + delta;
                                            const at = cursorPosition;
                                            if (to >= 0 && to < openRepeater.count) {
                                                root.commitItems(TodoHelper.moveItem(root.base(), openRow.line, to), to, at);
                                            }
                                        }
                                        function changeCase(how: int): void {
                                            const r = CommandManager.changedCase(text, selectionStart, selectionEnd, how, true);
                                            if (r.text !== text) {
                                                root.commit(TodoHelper.setText(root.base(), openRow.line, r.text));
                                                text = r.text;
                                                select(r.from, r.to);
                                            }
                                        }
                                        function colorText(look: var): void {
                                            const r = ColorHelper.paint(text, selectionStart, selectionEnd, ColorHelper.choose(look, lookNow()));
                                            if (r.text !== text) {
                                                root.commit(TodoHelper.setText(root.base(), openRow.line, r.text));
                                                text = r.text;
                                                select(r.from, r.to);
                                            }
                                        }
                                        function lookNow(): var {
                                            return ColorHelper.lookOf(text, selectionStart, selectionEnd);
                                        }
                                        Keys.onPressed: (event) => {
                                            const plain = !(event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier));
                                            const line = openRow.line;
                                            // The note's undo, as in any block (the field has one of its own, for what is typed in it).
                                            if (event.key === Qt.Key_Z && (event.modifiers & Qt.ControlModifier)) {
                                                if (root.pendingEdit) {
                                                    root.commit(root.base());
                                                }
                                                if (event.modifiers & Qt.ShiftModifier) {
                                                    CommandManager.redo();
                                                } else {
                                                    CommandManager.undo();
                                                }
                                                event.accepted = true;
                                                return;
                                            }
                                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && plain) {
                                                event.accepted = true;
                                                if (text.length === 0) {
                                                    root.leaveBlock(line); // an empty item ends the list
                                                    return;
                                                }
                                                // Split at the caret: the rest becomes the next item (one undo step).
                                                // (What is selected goes first.)
                                                const a = selectionStart;
                                                const rest = selectedText.length > 0 ? TodoHelper.setText(root.base(), line, text.slice(0, a) + text.slice(selectionEnd)) : root.base();
                                                const out = TodoHelper.splitItem(rest, line, a);
                                                if (out.index >= 0) {
                                                    root.commitItems(out.markdown, out.index, 0);
                                                }
                                                return;
                                            }
                                            if (event.key === Qt.Key_Backspace && plain && text.length === 0) {
                                                const index = openRow.index;
                                                root.commitItems(TodoHelper.removeItem(root.base(), line), Math.max(0, index - 1), -1);
                                                event.accepted = true;
                                                return;
                                            }
                                            // Backspace at the start joins the item to the one above.
                                            if (event.key === Qt.Key_Backspace && plain && cursorPosition === 0 && selectedText.length === 0 && openRow.index > 0) {
                                                const out = TodoHelper.mergeItem(root.base(), line);
                                                if (out.index >= 0) {
                                                    root.commitItems(out.markdown, out.index, out.position);
                                                }
                                                event.accepted = true;
                                                return;
                                            }
                                            if (root.navigate(event, itemField, openRow.index)) {
                                                event.accepted = true;
                                            }
                                        }
                                    }

                                    Loader {
                                        id: dueLoader
                                        active: openRow.due.length > 0
                                        visible: active
                                        sourceComponent: DueChip {
                                            id: dueChip
                                            due: openRow.due
                                            onClicked: {
                                                dueDialog.line = openRow.line;
                                                dueDialog.openAt(dueChip, openRow.due);
                                            }
                                        }
                                    }

                                    // No date yet: a faint calendar, a button once the mouse or the caret is here.
                                    Item {
                                        visible: !dueLoader.active
                                        implicitWidth: Kirigami.Units.iconSizes.small + Kirigami.Units.smallSpacing * 2
                                        implicitHeight: implicitWidth

                                        Kirigami.Icon {
                                            anchors.centerIn: parent
                                            implicitWidth: Kirigami.Units.iconSizes.smallMedium
                                            implicitHeight: Kirigami.Units.iconSizes.smallMedium
                                            visible: !addDueLoader.active
                                            source: "view-calendar"
                                            opacity: 0.25
                                        }
                                        Loader {
                                            id: addDueLoader
                                            anchors.fill: parent
                                            active: rowContent.used
                                            sourceComponent: QQC2.ToolButton {
                                                id: addDueButton
                                                icon.name: "view-calendar"
                                                display: QQC2.AbstractButton.IconOnly
                                                text: i18nc("@action:button", "Set due date")
                                                flat: true
                                                opacity: hovered || itemField.activeFocus ? 0.8 : 0.25
                                                onClicked: {
                                                    dueDialog.line = openRow.line;
                                                    dueDialog.openAt(addDueButton, "");
                                                }

                                                QQC2.ToolTip.visible: hovered
                                                QQC2.ToolTip.text: text
                                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                            }
                                        }
                                    }
                                }

                                // Indented lines under the item (notes, sub-items), shown as written.
                                Loader {
                                    active: openRow.notes.length > 0
                                    visible: active
                                    Layout.fillWidth: true
                                    Layout.leftMargin: grip.width + openCheck.width + Kirigami.Units.smallSpacing * 2
                                    Layout.bottomMargin: Kirigami.Units.smallSpacing
                                    sourceComponent: QQC2.Label {
                                        text: openRow.notes.split("\n").map(l => l.trim()).join("\n")
                                        wrapMode: Text.Wrap
                                        font: Kirigami.Theme.smallFont
                                        color: Kirigami.Theme.disabledTextColor
                                    }
                                }
                            }
                        }
                    }
                }

                // Where the dragged row would land.
                Rectangle {
                    visible: openList.slot >= 0 && (openList.foreign || (openList.dragFrom >= 0 && openList.slot !== openList.dragFrom && openList.slot !== openList.dragFrom + 1))
                    x: Kirigami.Units.gridUnit
                    width: parent.width - x
                    height: 2
                    radius: 1
                    color: Kirigami.Theme.highlightColor
                    y: {
                        if (openList.slot < 0 || openRepeater.count === 0) {
                            return 0;
                        }
                        const it = openRepeater.itemAt(Math.min(openList.slot, openRepeater.count - 1));
                        return (openList.slot < openRepeater.count ? it.y : it.y + it.height) - 1;
                    }
                }
            }

            // Add item.
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.gridUnit + Kirigami.Units.smallSpacing // under the checkboxes, past the grips
                spacing: Kirigami.Units.smallSpacing

                // A muted "+", where the checkboxes are (Notion's "New").
                Kirigami.Icon {
                    source: "list-add"
                    Layout.preferredWidth: openCheckWidth.implicitWidth
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                    isMask: true
                    color: Kirigami.Theme.disabledTextColor

                    TaskCheckBox {
                        id: openCheckWidth // only measures
                        visible: false
                    }
                }

                QQC2.TextField {
                    id: addField
                    Layout.fillWidth: true
                    placeholderText: i18nc("@info:placeholder", "Add item")
                    placeholderTextColor: Kirigami.Theme.disabledTextColor
                    background: null
                    leftPadding: 0
                    topPadding: Math.round(Kirigami.Units.smallSpacing * 0.75)
                    bottomPadding: Math.round(Kirigami.Units.smallSpacing * 0.75)
                    font.pointSize: root.fontSize
                    font.family: Config.editorFont.family

                    onAccepted: {
                        if (text.trim().length > 0) {
                            root.commit(TodoHelper.addItem(root.base(), text));
                            text = "";
                            forceActiveFocus(); // keep adding
                        } else {
                            root.leaveBlock(-1); // nothing typed: leave the list
                        }
                    }
                    Keys.onPressed: (event) => {
                        if (root.navigate(event, addField, openRepeater.count)) {
                            event.accepted = true;
                        }
                    }
                }
            }

            // Done section, collapsed by default.
            QQC2.AbstractButton {
                id: doneHeader
                visible: todo.done.count > 0
                Layout.leftMargin: Kirigami.Units.gridUnit + Kirigami.Units.smallSpacing
                Layout.topMargin: Kirigami.Units.smallSpacing
                hoverEnabled: true
                onClicked: root.doneExpanded = !root.doneExpanded

                contentItem: RowLayout {
                    spacing: Kirigami.Units.smallSpacing
                    Kirigami.Icon {
                        source: root.doneExpanded ? "arrow-down" : "arrow-right"
                        implicitWidth: Kirigami.Units.iconSizes.small
                        implicitHeight: Kirigami.Units.iconSizes.small
                        opacity: 0.7
                    }
                    QQC2.Label {
                        text: i18ncp("@action:button number of done items", "Done (%1)", "Done (%1)", todo.done.count)
                        color: doneHeader.hovered ? Kirigami.Theme.textColor : Kirigami.Theme.disabledTextColor
                        font.pointSize: root.fontSize * 0.9
                    }
                }
            }

            NearbyRows {
                id: doneList
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.gridUnit + Kirigami.Units.smallSpacing
                visible: root.doneExpanded
                view: root.ListView.view
                rows: doneRepeater
                plainHeight: root.plainRowHeight

                Repeater {
                    id: doneRepeater
                    model: root.doneExpanded ? todo.done : null

                    delegate: NearbyRow {
                        id: doneRow

                        required property int line
                        required property string itemText
                        required property string due
                        required property string done

                        list: doneList

                        content: RowLayout {
                            spacing: Kirigami.Units.smallSpacing

                            TaskCheckBox {
                                checked: true
                                onClicked: {
                                    checked = true; // (the row can stay, for another item)
                                    root.commit(TodoHelper.toggle(root.base(), doneRow.line));
                                }

                                QQC2.ToolTip.visible: hovered
                                QQC2.ToolTip.text: i18nc("@info:tooltip", "Mark as not done")
                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                            }

                            QQC2.Label {
                                Layout.fillWidth: true
                                text: doneRow.itemText
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                font.strikeout: true
                                font.pointSize: root.fontSize
                                font.family: Config.editorFont.family
                                color: Kirigami.Theme.disabledTextColor
                            }

                            Loader {
                                active: doneRow.due.length > 0
                                visible: active
                                sourceComponent: DueChip {
                                    due: doneRow.due
                                    muted: true
                                    enabled: false
                                }
                            }

                            QQC2.Label {
                                // No completion date (written by another app): no lone "✓".
                                visible: doneRow.done.length > 0
                                text: "✓ " + TodoHelper.dateLabel(doneRow.done)
                                font: Kirigami.Theme.smallFont
                                color: Kirigami.Theme.disabledTextColor
                            }
                        }
                    }
                }
            }
        }
    }
}
