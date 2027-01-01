// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.kirigami as Kirigami
import org.kde.marknote

/// A database block (docs/database.md): a table with typed columns and a saved
/// view (nested filters, sorts, group-bys). Every change rewrites the block's
/// markdown through DatabaseHelper and is applied as one undoable edit.
BlockTemplate {
    id: root

    isFinalBlock: true

    topMargin: Kirigami.Units.mediumSpacing
    bottomMargin: Kirigami.Units.mediumSpacing

    readonly property string dbMd: root.block.data.database ?? ""
    readonly property var db: DatabaseHelper.parse(dbMd)
    // (The same ones after an edit that did not change them: the cells stay then, too.)
    readonly property string columnsKey: JSON.stringify((db.columns ?? []).map(c => ({ name: c.name, type: c.type, options: c.options })))
    readonly property var columns: JSON.parse(columnsKey)
    /// The widths columns were given (docs/database.md), by name. Not among the above: the cells stay when they change.
    readonly property var widths: {
        const out = {};
        for (const c of root.db.columns ?? []) {
            if (c.width > 0) {
                out[c.name] = c.width;
            }
        }
        return out;
    }
    /// The column whose edge is being dragged, and how wide it is meanwhile.
    property string sizingColumn: ""
    property real sizingWidth: 0
    readonly property var rows: db.rows ?? []
    readonly property var view: db.view ?? ({ filter: { and: [] }, sort: [], group: [] })
    readonly property var result: DatabaseHelper.query(dbMd)

    readonly property int fontSize: Math.max(4, Math.round(Config.editorFont.pointSize * Config.editorZoom / 100))
    // Comfortable rows (Notion: about 33px).
    readonly property real rowHeight: Math.max(Math.round(fontSize * 3.3), Math.round(Kirigami.Units.gridUnit * 1.85))
    // Light 1px grid lines, between cells only: no outer frame on the sides.
    readonly property color gridColor: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.09)

    component GridLines: Item {
        property bool withTop: false
        Rectangle { visible: parent.withTop; anchors.top: parent.top; width: parent.width; height: 1; color: root.gridColor }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: root.gridColor }
        Rectangle { anchors.right: parent.right; height: parent.height; width: 1; color: root.gridColor }
    }

    /// Group headers the user folded, by path ("Status=Doing/Urgent=[x]").
    property var collapsed: ({})

    function commit(markdown: string): void {
        if (markdown !== root.dbMd) {
            CommandManager.editDatabase(root.block, markdown);
        }
    }

    /// Opens @p popup below @p anchor, shifted by @p dx.
    function openPopup(popup: var, anchor: Item, dx: real): void {
        popup.parent = anchor;
        popup.x = Math.min(0, anchor.width - popup.implicitWidth);
        popup.y = anchor.height;
        popup.open();
    }

    function column(name: string): var {
        return root.columns.find(c => c.name === name) ?? null;
    }

    /// How much larger the text is than normal: so much wider are the columns, too.
    readonly property real sizeFactor: root.fontSize / Math.max(1, Kirigami.Theme.defaultFont.pointSize)
    function givenWidth(name: string): real {
        return root.sizingColumn === name ? root.sizingWidth : root.widths[name] ?? 0;
    }
    function columnWidth(column: var): real {
        const given = root.givenWidth(column.name);
        if (given > 0) {
            return Math.round(given * root.sizeFactor);
        }
        const u = Kirigami.Units.gridUnit * root.sizeFactor;
        switch (column.type) {
        case "number": return u * 5;
        case "select": return u * 7;
        case "date": return u * 7;
        case "checkbox": return u * 5.5;
        default: return u * 11;
        }
    }
    readonly property real tableWidth: {
        let w = 0;
        for (const c of root.columns) {
            w += root.columnWidth(c);
        }
        return w;
    }

    function displayValue(col: var, value: string): string {
        if (!col) {
            return value;
        }
        if (col.type === "checkbox") {
            return DatabaseHelper.isChecked(value) ? i18nc("@item database checkbox value", "Checked") : i18nc("@item database checkbox value", "Unchecked");
        }
        if (value === "") {
            return i18nc("@item database group with no value", "No %1", col.name);
        }
        if (col.type === "date") {
            return TodoHelper.dateLabel(value);
        }
        return value;
    }

    /// The view as rows to show: group headers, table rows, "new row" lines.
    readonly property var linesNow: {
        const out = [];
        const walk = (node, depth, path, prefill) => {
            if (node.groups) {
                for (const g of node.groups) {
                    const key = path + "/" + g.col + "=" + g.value;
                    out.push({ kind: "group", depth: depth, key: key, col: g.col, value: g.value, count: g.count });
                    if (!root.collapsed[key]) {
                        const next = Object.assign({}, prefill);
                        next[g.col] = g.value;
                        walk(g, depth + 1, key, next);
                    }
                }
                return;
            }
            for (const r of node.rows ?? []) {
                out.push({ kind: "row", depth: depth, row: r, prefill: prefill });
            }
            if (depth > 0) {
                out.push({ kind: "add", depth: depth, prefill: prefill });
            }
        };
        walk(root.result, 0, "", {});
        return out;
    }
    /// The rows shown. Another order comes a moment later: a value is often taken over because the caret goes to
    /// another cell, and that one must not be in another row by then.
    property var lines: []
    onLinesNowChanged: {
        if (root.lines.length === root.linesNow.length) {
            Qt.callLater(root.showLines);
        } else {
            root.showLines();
        }
    }
    function showLines(): void {
        root.lines = root.linesNow;
    }

    // --- Moving between cells, copy and paste ----------------------------

    /// Row numbers (file order) in the order they are shown.
    readonly property var displayRows: root.linesNow.filter(l => l.kind === "row").map(l => l.row)
    /// The values a new row in @p row's group starts with.
    function rowPrefill(row: int): var {
        const l = root.linesNow.find(x => x.kind === "row" && x.row === row);
        return l ? l.prefill : ({});
    }

    // Cells by "row:column", and the one to focus once it exists (edits rebuild the rows).
    property var cellMap: ({})
    property var pendingFocus: null
    /// The row with the caret: it stays when the note is scrolled away from it.
    property int heldRow: -1
    function focusCell(row: int, col: string): void {
        root.pendingFocus = { row: row, col: col };
        Qt.callLater(root.applyFocus);
    }
    function applyFocus(): void {
        const p = root.pendingFocus;
        const c = p ? root.cellMap[p.row + ":" + p.col] : null;
        if (c) {
            root.pendingFocus = null;
            c.takeFocus();
        }
    }

    /// Enter: the same column one row down; on the last row, a new row (in the same group). @p edit keeps what is
    /// typed in the row, which can put it in another place, or out of sight.
    function moveDown(row: int, col: string, edit: var): void {
        const i = root.displayRows.indexOf(row);
        const below = i >= 0 && i + 1 < root.displayRows.length ? root.displayRows[i + 1] : -1;
        const prefill = root.rowPrefill(row);
        edit?.();
        if (below >= 0) {
            root.focusCell(below, col);
            return;
        }
        const added = root.rows.length;
        const more = DatabaseHelper.addRow(root.dbMd, prefill);
        if (!DatabaseHelper.shows(more, added)) {
            return; // (the filter would hide it)
        }
        root.commit(more);
        root.focusCell(added, col);
    }

    /// Pastes clipboard @p text at @p cell: one value, or a block of rows and columns.
    function pasteAt(row: int, col: string, text: string): void {
        root.commit(DatabaseHelper.pasteRange(root.dbMd, root.displayRows, root.displayRows.indexOf(row), col, text, root.rowPrefill(row)));
        root.focusCell(row, col);
    }

    /// Key handling shared by every cell editor; @p field is the text field, if the cell has one.
    function cellShortcut(event: var): void {
        event.accepted = event.matches(StandardKey.Copy) || event.matches(StandardKey.Paste) || event.matches(StandardKey.Undo) || event.matches(StandardKey.Redo);
    }
    function cellKey(cell: var, event: var, field: var): void {
        if (event.matches(StandardKey.Copy)) {
            if (field && field.selectedText.length > 0) {
                return; // the selected text, as usual
            }
            DatabaseHelper.copyText(cell.value);
            event.accepted = true;
        } else if (event.matches(StandardKey.Paste)) {
            const text = DatabaseHelper.clipboardText();
            if (field && !DatabaseHelper.isMultiCell(text)) {
                return; // into the text, as usual
            }
            event.accepted = true;
            root.pasteAt(cell.row, cell.col.name, text);
        } else if (event.matches(StandardKey.Undo) || event.matches(StandardKey.Redo)) {
            const undoes = event.matches(StandardKey.Undo);
            if (field && (undoes ? field.canUndo && field.text !== cell.value : field.canRedo && !CommandManager.canRedo)) {
                return; // what is typed here and not in the note yet
            }
            event.accepted = true;
            if (undoes) {
                CommandManager.undo();
            } else {
                CommandManager.redo();
            }
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            // Keep the text, then the next row (a new one at the end). (Not in onAccepted: that comes after
            // onEditingFinished, when the row can be in another place already.)
            event.accepted = true;
            const typed = field ? field.text : cell.value;
            root.moveDown(cell.row, cell.col.name, () => {
                if (typed !== cell.value) {
                    cell.set(typed);
                }
            });
        } else if (field && (event.key === Qt.Key_Up || event.key === Qt.Key_Down)
                   && !(event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))) {
            // Up/Down: the cell above or below; past the first or last row, the block around.
            event.accepted = true;
            const row = cell.row;
            const col = cell.col.name;
            const pos = field.cursorPosition;
            const next = root.displayRows[root.displayRows.indexOf(row) + (event.key === Qt.Key_Up ? -1 : 1)] ?? -1;
            if (field.text !== cell.value) {
                cell.set(field.text); // (it can go to another place then)
            }
            if (next >= 0) {
                root.focusCell(next, col);
            } else if (event.key === Qt.Key_Up) {
                CommandManager.moveToPreviousBlock(root.block, "", pos);
            } else {
                CommandManager.moveToNextBlock(root.block, "", pos);
            }
        }
    }

    // --- The view --------------------------------------------------------

    function copyView(): var {
        const v = JSON.parse(JSON.stringify(root.view));
        if (!v.filter || !(v.filter.and || v.filter.or)) {
            v.filter = { and: [] };
        }
        v.sort = v.sort ?? [];
        v.group = v.group ?? [];
        return v;
    }
    function saveView(v: var): void {
        root.commit(DatabaseHelper.setView(root.dbMd, v));
    }

    function itemsOf(node: var): var {
        return node.and ?? node.or;
    }
    function nodeAt(tree: var, path: var): var {
        let node = tree;
        for (const i of path) {
            node = root.itemsOf(node)[i];
        }
        return node;
    }
    function newCondition(): var {
        const c = root.columns[0];
        return { col: c.name, op: DatabaseHelper.operators(c.type)[0].value, value: c.type === "checkbox" ? "true" : "" };
    }
    function editFilter(fn: var): void {
        const v = root.copyView();
        fn(v.filter);
        root.saveView(v);
    }

    /// The filter tree as rows: {kind: "group"|"cond"|"add", depth, path, ...}.
    readonly property var filterLines: {
        const out = [];
        const f = root.view.filter && (root.view.filter.and || root.view.filter.or) ? root.view.filter : { and: [] };
        const walk = (node, depth, path) => {
            const conj = node.and ? "and" : "or";
            out.push({ kind: "group", depth: depth, path: path, conj: conj });
            const items = root.itemsOf(node);
            items.forEach((c, i) => {
                const p = path.concat([i]);
                if (c.and || c.or) {
                    walk(c, depth + 1, p);
                } else {
                    out.push({ kind: "cond", depth: depth + 1, path: p, cond: c, conj: conj, first: i === 0 });
                }
            });
            out.push({ kind: "add", depth: depth + 1, path: path, conj: conj });
        };
        walk(f, 0, []);
        return out;
    }

    readonly property int filterCount: DatabaseHelper.conditionCount(root.view.filter)

    TodoDueDialog {
        id: dateDialog
        property var onDate: null
        onPicked: (date) => {
            if (dateDialog.onDate) {
                dateDialog.onDate(date);
            }
        }
    }

    // --- Column menu -----------------------------------------------------

    QQC2.Menu {
        id: columnMenu
        property string col: ""
        readonly property var info: root.column(col)
        readonly property int index: root.columns.findIndex(c => c.name === columnMenu.col)

        QQC2.MenuItem {
            text: i18nc("@action:inmenu database column", "Rename…")
            icon.name: "edit-rename"
            onTriggered: renameDialog.openFor(columnMenu.col)
        }
        QQC2.Menu {
            title: i18nc("@title:menu database column", "Type")
            Repeater {
                model: DatabaseHelper.types()
                delegate: QQC2.MenuItem {
                    required property string modelData
                    text: DatabaseHelper.typeLabel(modelData)
                    icon.name: DatabaseHelper.typeIcon(modelData)
                    checkable: true
                    checked: columnMenu.info && columnMenu.info.type === modelData
                    onTriggered: root.commit(DatabaseHelper.setColumnType(root.dbMd, columnMenu.col, modelData))
                }
            }
        }
        QQC2.MenuItem {
            text: i18nc("@action:inmenu database column", "Edit Choices…")
            icon.name: "view-list-details"
            visible: columnMenu.info !== null && columnMenu.info.type === "select"
            height: visible ? implicitHeight : 0
            onTriggered: choicesDialog.openFor(columnMenu.col)
        }
        QQC2.MenuItem {
            text: i18nc("@action:inmenu database column", "Default Width")
            icon.name: "zoom-original"
            enabled: root.givenWidth(columnMenu.col) > 0
            onTriggered: root.commit(DatabaseHelper.setColumnWidth(root.dbMd, columnMenu.col, 0))
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: i18nc("@action:inmenu database column", "Move Left")
            icon.name: "go-previous"
            enabled: columnMenu.index > 0
            onTriggered: root.commit(DatabaseHelper.moveColumn(root.dbMd, columnMenu.col, columnMenu.index - 1))
        }
        QQC2.MenuItem {
            text: i18nc("@action:inmenu database column", "Move Right")
            icon.name: "go-next"
            enabled: columnMenu.index >= 0 && columnMenu.index < root.columns.length - 1
            onTriggered: root.commit(DatabaseHelper.moveColumn(root.dbMd, columnMenu.col, columnMenu.index + 1))
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: i18nc("@action:inmenu database column", "Delete Column")
            icon.name: "edit-delete"
            enabled: root.columns.length > 1
            onTriggered: root.commit(DatabaseHelper.deleteColumn(root.dbMd, columnMenu.col))
        }
    }

    /// Opens the row menu for @p row; @p field is the text field right-clicked in, if any
    /// (its Cut, Copy and Paste then come first). At the mouse unless @p anchor is given.
    function openRowMenu(row: int, field: var, anchor: Item): void {
        rowMenu.row = row;
        rowMenu.field = field && field.activeFocus ? field : null;
        if (anchor) {
            rowMenu.popup(anchor, 0, anchor.height);
        } else {
            rowMenu.popup();
        }
    }

    /// A row edit, then the new row (if any) in @p row's group: one undo step.
    function rowEdit(markdown: string, added: int, row: int): void {
        let md = markdown;
        if (added >= 0) {
            const prefill = root.rowPrefill(row);
            for (const col in prefill) {
                md = DatabaseHelper.setCell(md, added, col, prefill[col]);
            }
        }
        root.commit(md);
        if (added >= 0 && root.columns.length > 0) {
            root.focusCell(added, root.columns[0].name);
        }
    }

    QQC2.Menu {
        id: rowMenu
        property int row: -1
        property var field: null
        readonly property bool editing: rowMenu.field !== null

        QQC2.MenuItem {
            visible: rowMenu.editing
            height: visible ? implicitHeight : 0
            text: i18nc("@action:inmenu", "Cut")
            icon.name: "edit-cut"
            enabled: rowMenu.editing && rowMenu.field.selectedText.length > 0
            onTriggered: { rowMenu.field.forceActiveFocus(); rowMenu.field.cut(); } // committed when editing ends
        }
        QQC2.MenuItem {
            visible: rowMenu.editing
            height: visible ? implicitHeight : 0
            text: i18nc("@action:inmenu", "Copy")
            icon.name: "edit-copy"
            enabled: rowMenu.editing && rowMenu.field.selectedText.length > 0
            onTriggered: rowMenu.field.copy()
        }
        QQC2.MenuItem {
            visible: rowMenu.editing
            height: visible ? implicitHeight : 0
            text: i18nc("@action:inmenu", "Paste")
            icon.name: "edit-paste"
            enabled: rowMenu.editing && rowMenu.field.canPaste
            onTriggered: { rowMenu.field.forceActiveFocus(); rowMenu.field.paste(); } // committed when editing ends
        }
        QQC2.MenuSeparator {
            visible: rowMenu.editing
            height: visible ? implicitHeight : 0
        }
        QQC2.MenuItem {
            text: i18nc("@action:inmenu database row", "Insert Row Above")
            icon.name: "edit-table-insert-row-above"
            onTriggered: root.rowEdit(DatabaseHelper.insertRow(root.dbMd, rowMenu.row, false), rowMenu.row, rowMenu.row)
        }
        QQC2.MenuItem {
            text: i18nc("@action:inmenu database row", "Insert Row Below")
            icon.name: "edit-table-insert-row-below"
            onTriggered: root.rowEdit(DatabaseHelper.insertRow(root.dbMd, rowMenu.row, true), rowMenu.row + 1, rowMenu.row)
        }
        QQC2.MenuItem {
            text: i18nc("@action:inmenu database row", "Duplicate Row")
            icon.name: "edit-copy"
            onTriggered: root.rowEdit(DatabaseHelper.duplicateRow(root.dbMd, rowMenu.row), -1, rowMenu.row)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: i18nc("@action:inmenu database row", "Delete Row")
            icon.name: "edit-table-delete-row"
            onTriggered: root.commit(DatabaseHelper.deleteRow(root.dbMd, rowMenu.row))
        }
    }

    Kirigami.PromptDialog {
        id: renameDialog
        property string col: ""
        function openFor(col: string): void {
            renameDialog.col = col;
            renameField.text = col;
            renameDialog.open();
            renameField.forceActiveFocus();
            renameField.selectAll();
        }
        title: i18nc("@title:dialog", "Rename Column")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: root.commit(DatabaseHelper.renameColumn(root.dbMd, renameDialog.col, renameField.text))
        QQC2.TextField {
            id: renameField
            onAccepted: renameDialog.accept()
        }
    }

    Kirigami.PromptDialog {
        id: choicesDialog
        property string col: ""
        function openFor(col: string): void {
            choicesDialog.col = col;
            choicesField.text = (root.column(col)?.options ?? []).join("\n");
            choicesDialog.open();
            choicesField.forceActiveFocus();
        }
        title: i18nc("@title:dialog", "Choices")
        subtitle: i18nc("@info", "One choice per line, in the order they sort and group.")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: root.commit(DatabaseHelper.setOptions(root.dbMd, choicesDialog.col, choicesField.text.split("\n")))
        QQC2.TextArea {
            id: choicesField
            implicitHeight: Kirigami.Units.gridUnit * 8
        }
    }

    // --- View popups -----------------------------------------------------

    component ColumnBox: QQC2.ComboBox {
        id: columnBox
        property string current: ""
        signal picked(string name)
        model: root.columns.map(c => c.name)
        currentIndex: root.columns.findIndex(c => c.name === columnBox.current)
        onActivated: (index) => columnBox.picked(root.columns[index].name)
        implicitWidth: Kirigami.Units.gridUnit * 8
    }

    QQC2.Popup {
        id: filterPopup
        padding: Kirigami.Units.largeSpacing
        margins: Kirigami.Units.smallSpacing // stays inside the window
        implicitWidth: Math.min(Kirigami.Units.gridUnit * 36, Math.max(implicitContentWidth + leftPadding + rightPadding, Kirigami.Units.gridUnit * 20))

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing

            QQC2.Label {
                text: i18nc("@title database filter", "Show rows where")
                font.bold: true
            }

            Repeater {
                model: root.filterLines
                delegate: RowLayout {
                    id: fl
                    required property var modelData
                    readonly property var col: fl.modelData.kind === "cond" ? root.column(fl.modelData.cond.col) : null
                    Layout.fillWidth: true
                    Layout.leftMargin: fl.modelData.depth * Kirigami.Units.gridUnit
                    spacing: Kirigami.Units.smallSpacing

                    // A group: all or any of its conditions.
                    QQC2.ComboBox {
                        visible: fl.modelData.kind === "group"
                        model: [i18nc("@item database filter group", "All of these"), i18nc("@item database filter group", "Any of these")]
                        currentIndex: fl.modelData.conj === "or" ? 1 : 0
                        onActivated: (index) => root.editFilter(tree => {
                            const node = root.nodeAt(tree, fl.modelData.path);
                            const items = root.itemsOf(node);
                            delete node.and;
                            delete node.or;
                            node[index === 1 ? "or" : "and"] = items;
                        })
                    }
                    QQC2.ToolButton {
                        visible: fl.modelData.kind === "group" && fl.modelData.path.length > 0
                        icon.name: "edit-delete-remove"
                        display: QQC2.AbstractButton.IconOnly
                        text: i18nc("@action:button", "Remove Group")
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.text: text
                        onClicked: root.editFilter(tree => {
                            const p = fl.modelData.path;
                            root.itemsOf(root.nodeAt(tree, p.slice(0, -1))).splice(p[p.length - 1], 1);
                        })
                    }

                    // A condition.
                    QQC2.Label {
                        visible: fl.modelData.kind === "cond"
                        text: fl.modelData.first ? i18nc("@label database filter", "Where") : (fl.modelData.conj === "or" ? i18nc("@label database filter", "or") : i18nc("@label database filter", "and"))
                        color: Kirigami.Theme.disabledTextColor
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 2.5
                    }
                    ColumnBox {
                        visible: fl.modelData.kind === "cond"
                        current: fl.modelData.cond?.col ?? ""
                        onPicked: (name) => root.editFilter(tree => {
                            const c = root.nodeAt(tree, fl.modelData.path);
                            const type = root.column(name).type;
                            c.col = name;
                            c.op = DatabaseHelper.operators(type)[0].value;
                            c.value = type === "checkbox" ? "true" : "";
                        })
                    }
                    QQC2.ComboBox {
                        id: opBox
                        visible: fl.modelData.kind === "cond" && fl.col !== null
                        readonly property var ops: fl.col ? DatabaseHelper.operators(fl.col.type) : []
                        model: opBox.ops.map(o => o.label)
                        currentIndex: opBox.ops.findIndex(o => o.value === fl.modelData.cond?.op)
                        implicitWidth: Kirigami.Units.gridUnit * 7
                        onActivated: (index) => root.editFilter(tree => {
                            root.nodeAt(tree, fl.modelData.path).op = opBox.ops[index].value;
                        })
                    }
                    Loader {
                        id: valueLoader
                        visible: fl.modelData.kind === "cond" && fl.col !== null && DatabaseHelper.takesValue(fl.modelData.cond?.op ?? "")
                        Layout.fillWidth: true
                        readonly property string type: fl.col ? fl.col.type : ""
                        readonly property string value: fl.modelData.cond?.value ?? ""
                        function setValue(v: string): void {
                            root.editFilter(tree => {
                                root.nodeAt(tree, fl.modelData.path).value = v;
                            });
                        }
                        sourceComponent: !valueLoader.visible ? null
                            : type === "select" ? selectValue
                            : type === "checkbox" ? checkValue
                            : type === "date" ? dateValue
                            : textValue

                        Component {
                            id: textValue
                            QQC2.TextField {
                                text: valueLoader.value
                                placeholderText: valueLoader.type === "number" ? i18nc("@info:placeholder", "Number") : i18nc("@info:placeholder", "Value")
                                inputMethodHints: valueLoader.type === "number" ? Qt.ImhFormattedNumbersOnly : Qt.ImhNone
                                onEditingFinished: if (text !== valueLoader.value) valueLoader.setValue(text)
                            }
                        }
                        Component {
                            id: selectValue
                            QQC2.ComboBox {
                                readonly property var choices: fl.col.options
                                model: choices
                                currentIndex: choices.indexOf(valueLoader.value)
                                displayText: currentIndex < 0 ? i18nc("@item:inlistbox", "Choose…") : currentText
                                onActivated: (index) => valueLoader.setValue(choices[index])
                            }
                        }
                        Component {
                            id: checkValue
                            QQC2.ComboBox {
                                model: [i18nc("@item database checkbox value", "Checked"), i18nc("@item database checkbox value", "Unchecked")]
                                currentIndex: DatabaseHelper.isChecked(valueLoader.value) ? 0 : 1
                                onActivated: (index) => valueLoader.setValue(index === 0 ? "true" : "false")
                            }
                        }
                        Component {
                            id: dateValue
                            QQC2.Button {
                                text: valueLoader.value ? TodoHelper.dateLabel(valueLoader.value) : i18nc("@action:button", "Pick a date")
                                icon.name: "view-calendar"
                                onClicked: {
                                    dateDialog.onDate = (d) => valueLoader.setValue(d);
                                    dateDialog.openAt(this, valueLoader.value);
                                }
                            }
                        }
                    }
                    Item {
                        visible: fl.modelData.kind === "cond" && !valueLoader.visible
                        Layout.fillWidth: true
                    }
                    QQC2.ToolButton {
                        visible: fl.modelData.kind === "cond"
                        icon.name: "edit-delete-remove"
                        display: QQC2.AbstractButton.IconOnly
                        text: i18nc("@action:button", "Remove Condition")
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.text: text
                        onClicked: root.editFilter(tree => {
                            const p = fl.modelData.path;
                            root.itemsOf(root.nodeAt(tree, p.slice(0, -1))).splice(p[p.length - 1], 1);
                        })
                    }

                    // Adding to a group.
                    QQC2.ToolButton {
                        visible: fl.modelData.kind === "add"
                        text: i18nc("@action:button database filter", "Add Condition")
                        icon.name: "list-add"
                        onClicked: root.editFilter(tree => root.itemsOf(root.nodeAt(tree, fl.modelData.path)).push(root.newCondition()))
                    }
                    QQC2.ToolButton {
                        visible: fl.modelData.kind === "add"
                        text: i18nc("@action:button database filter", "Add Group")
                        icon.name: "list-add"
                        onClicked: root.editFilter(tree => {
                            const group = {};
                            group[fl.modelData.conj === "and" ? "or" : "and"] = [root.newCondition()];
                            root.itemsOf(root.nodeAt(tree, fl.modelData.path)).push(group);
                        })
                    }
                    Item {
                        visible: fl.modelData.kind !== "cond"
                        Layout.fillWidth: true
                    }
                }
            }
        }
    }

    QQC2.Popup {
        id: sortPopup
        padding: Kirigami.Units.largeSpacing
        margins: Kirigami.Units.smallSpacing // stays inside the window

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing

            QQC2.Label {
                text: root.view.sort.length ? i18nc("@title database sort", "Sort by") : i18nc("@info database sort", "Rows are shown in the order of the table.")
                font.bold: root.view.sort.length > 0
            }
            Repeater {
                model: root.view.sort
                delegate: RowLayout {
                    id: sl
                    required property var modelData
                    required property int index
                    spacing: Kirigami.Units.smallSpacing
                    QQC2.Label {
                        text: sl.index === 0 ? "" : i18nc("@label database sort", "then")
                        color: Kirigami.Theme.disabledTextColor
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 2
                    }
                    ColumnBox {
                        current: sl.modelData.col
                        onPicked: (name) => { const v = root.copyView(); v.sort[sl.index].col = name; root.saveView(v); }
                    }
                    QQC2.ComboBox {
                        model: [i18nc("@item sort direction", "Ascending"), i18nc("@item sort direction", "Descending")]
                        currentIndex: sl.modelData.dir === "desc" ? 1 : 0
                        onActivated: (index) => { const v = root.copyView(); v.sort[sl.index].dir = index === 1 ? "desc" : "asc"; root.saveView(v); }
                    }
                    QQC2.ToolButton {
                        icon.name: "go-up"
                        enabled: sl.index > 0
                        onClicked: { const v = root.copyView(); v.sort.splice(sl.index - 1, 0, v.sort.splice(sl.index, 1)[0]); root.saveView(v); }
                    }
                    QQC2.ToolButton {
                        icon.name: "go-down"
                        enabled: sl.index < root.view.sort.length - 1
                        onClicked: { const v = root.copyView(); v.sort.splice(sl.index + 1, 0, v.sort.splice(sl.index, 1)[0]); root.saveView(v); }
                    }
                    QQC2.ToolButton {
                        icon.name: "edit-delete-remove"
                        onClicked: { const v = root.copyView(); v.sort.splice(sl.index, 1); root.saveView(v); }
                    }
                }
            }
            QQC2.ToolButton {
                text: i18nc("@action:button", "Add Sort")
                icon.name: "list-add"
                onClicked: {
                    const v = root.copyView();
                    const used = v.sort.map(s => s.col);
                    const free = root.columns.find(c => !used.includes(c.name)) ?? root.columns[0];
                    v.sort.push({ col: free.name, dir: "asc" });
                    root.saveView(v);
                }
            }
        }
    }

    QQC2.Popup {
        id: groupPopup
        padding: Kirigami.Units.largeSpacing
        margins: Kirigami.Units.smallSpacing // stays inside the window

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing

            QQC2.Label {
                text: root.view.group.length ? i18nc("@title database group", "Group by") : i18nc("@info database group", "Rows are not grouped.")
                font.bold: root.view.group.length > 0
            }
            Repeater {
                model: root.view.group
                delegate: RowLayout {
                    id: gl
                    required property string modelData
                    required property int index
                    spacing: Kirigami.Units.smallSpacing
                    QQC2.Label {
                        text: gl.index === 0 ? "" : i18nc("@label database group", "then")
                        color: Kirigami.Theme.disabledTextColor
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 2
                    }
                    ColumnBox {
                        current: gl.modelData
                        onPicked: (name) => { const v = root.copyView(); v.group[gl.index] = name; root.saveView(v); }
                    }
                    QQC2.ToolButton {
                        icon.name: "go-up"
                        enabled: gl.index > 0
                        onClicked: { const v = root.copyView(); v.group.splice(gl.index - 1, 0, v.group.splice(gl.index, 1)[0]); root.saveView(v); }
                    }
                    QQC2.ToolButton {
                        icon.name: "go-down"
                        enabled: gl.index < root.view.group.length - 1
                        onClicked: { const v = root.copyView(); v.group.splice(gl.index + 1, 0, v.group.splice(gl.index, 1)[0]); root.saveView(v); }
                    }
                    QQC2.ToolButton {
                        icon.name: "edit-delete-remove"
                        onClicked: { const v = root.copyView(); v.group.splice(gl.index, 1); root.saveView(v); }
                    }
                }
            }
            QQC2.ToolButton {
                text: i18nc("@action:button", "Add Grouping")
                icon.name: "list-add"
                enabled: root.view.group.length < root.columns.length
                onClicked: {
                    const v = root.copyView();
                    const free = root.columns.find(c => !v.group.includes(c.name) && c.type === "select")
                        ?? root.columns.find(c => !v.group.includes(c.name));
                    v.group.push(free.name);
                    root.saveView(v);
                }
            }
        }
    }

    // --- Cells -----------------------------------------------------------

    component Cell: Item {
        id: cell
        required property int row
        required property var col
        readonly property string value: root.rows[cell.row] ? (root.rows[cell.row][root.columns.findIndex(c => c.name === cell.col.name)] ?? "") : ""
        function set(v: var): void {
            root.commit(DatabaseHelper.setCell(root.dbMd, cell.row, cell.col.name, v));
        }
        function takeFocus(): void {
            (editor.item?.focusTarget ?? editor.item)?.forceActiveFocus();
            if (cell.textField) {
                cell.textField.cursorPosition = cell.textField.length;
            }
        }
        readonly property bool active: (editor.item?.focusTarget ?? editor.item)?.activeFocus ?? false
        onActiveChanged: if (active) root.heldRow = cell.row
        /// The text field, for text and number cells.
        readonly property var textField: editor.item?.field ?? null
        readonly property string key: cell.row + ":" + cell.col.name
        property string knownAs: ""
        property int knownRow: -1
        // (Its row can become another one: when they are sorted, or one above goes. The caret stays with its row.)
        function enlist(): void {
            if (cell.active && cell.knownRow >= 0 && !root.pendingFocus) {
                root.pendingFocus = { row: cell.knownRow, col: cell.col.name };
            }
            cell.unlist();
            cell.knownRow = cell.row;
            cell.knownAs = cell.key;
            root.cellMap[cell.key] = cell;
            if (root.pendingFocus) {
                Qt.callLater(root.applyFocus);
            }
        }
        function unlist(): void {
            if (root.cellMap[cell.knownAs] === cell) {
                delete root.cellMap[cell.knownAs];
            }
        }
        onKeyChanged: cell.enlist()
        Component.onDestruction: cell.unlist()

        implicitWidth: root.columnWidth(cell.col)
        implicitHeight: root.rowHeight

        GridLines {
            anchors.fill: parent
        }

        Loader {
            id: editor
            anchors.fill: parent
            anchors.margins: 1
            clip: root.givenWidth(cell.col.name) > 0 // (it may be too narrow for a date, say)
            sourceComponent: cell.col.type === "checkbox" ? checkCell
                : cell.col.type === "select" ? selectCell
                : cell.col.type === "date" ? dateCell
                : textCell
        }

        Component {
            id: textCell
            Item {
                readonly property Item focusTarget: field
                readonly property alias field: field

                QQC2.TextField {
                    id: field
                    anchors.fill: parent
                    text: cell.value
                    font.pointSize: root.fontSize
                    horizontalAlignment: cell.col.type === "number" ? Text.AlignRight : Text.AlignLeft
                    verticalAlignment: TextInput.AlignVCenter
                    topPadding: 0
                    bottomPadding: 0
                    leftPadding: Kirigami.Units.smallSpacing
                    rightPadding: Kirigami.Units.smallSpacing
                    inputMethodHints: cell.col.type === "number" ? Qt.ImhFormattedNumbersOnly : Qt.ImhNone
                    persistentSelection: true // for Cut and Copy in the row menu
                    // Hidden behind the rendered text until it is edited.
                    opacity: rendered.visible ? 0 : 1
                    background: Rectangle {
                        color: field.activeFocus ? Kirigami.Theme.backgroundColor : "transparent"
                        border.width: field.activeFocus ? 1 : 0
                        border.color: Kirigami.Theme.highlightColor
                    }
                    // A text the column is too narrow for shows its beginning, except while it is edited
                    // (also from the row menu, which pastes at the caret).
                    function showStart(): void {
                        if (!activeFocus && !(rowMenu.visible && rowMenu.field === field)) {
                            cursorPosition = 0;
                        }
                    }
                    onTextChanged: showStart()
                    onActiveFocusChanged: {
                        if (activeFocus && (focusReason === Qt.TabFocusReason || focusReason === Qt.BacktabFocusReason)) {
                            selectAll();
                        } else {
                            showStart();
                        }
                    }
                    Component.onCompleted: showStart()
                    onEditingFinished: if (text !== cell.value) cell.set(text)
                    Keys.onShortcutOverride: (event) => root.cellShortcut(event)
                    Keys.onPressed: (event) => root.cellKey(cell, event, this)
                }

                // Text cells with Markdown (links, emphasis…): rendered, page links as chips.
                InlineMarkdownView {
                    id: rendered
                    anchors.fill: parent
                    visible: cell.col.type === "text" && !field.activeFocus && rendered.hasMarkup(cell.value)
                    markdown: visible ? cell.value : ""
                    font.pointSize: root.fontSize
                    verticalAlignment: TextEdit.AlignVCenter
                    leftPadding: Kirigami.Units.smallSpacing
                    rightPadding: Kirigami.Units.smallSpacing
                    onClicked: (index) => {
                        field.forceActiveFocus();
                        field.cursorPosition = Math.max(0, Math.min(index, field.length));
                    }
                }
            }
        }
        Component {
            id: checkCell
            Item {
                readonly property Item focusTarget: box
                QQC2.CheckBox {
                    id: box
                    anchors.centerIn: parent
                    checked: DatabaseHelper.isChecked(cell.value)
                    onToggled: cell.set(checked)
                    Keys.onShortcutOverride: (event) => root.cellShortcut(event)
                    Keys.onPressed: (event) => root.cellKey(cell, event, null)
                }
            }
        }
        Component {
            id: selectCell
            QQC2.ComboBox {
                id: selectBox
                flat: true
                font.pointSize: root.fontSize
                readonly property var choices: {
                    const o = [""].concat(cell.col.options);
                    if (cell.value !== "" && !o.includes(cell.value)) {
                        o.push(cell.value);
                    }
                    return o;
                }
                model: choices.map(c => c === "" ? "—" : c)
                currentIndex: choices.indexOf(cell.value)
                onActivated: (index) => cell.set(choices[index])
                Keys.onShortcutOverride: (event) => root.cellShortcut(event)
                Keys.onPressed: (event) => root.cellKey(cell, event, null)
            }
        }
        Component {
            id: dateCell
            QQC2.ToolButton {
                id: dateButton
                flat: true
                font.pointSize: root.fontSize
                text: cell.value ? TodoHelper.dateLabel(cell.value) : ""
                icon.name: cell.value ? "" : "view-calendar"
                opacity: cell.value || hovered ? 1 : 0.4
                onClicked: {
                    dateDialog.onDate = (d) => cell.set(d);
                    dateDialog.openAt(dateButton, cell.value);
                }
                Keys.onShortcutOverride: (event) => root.cellShortcut(event)
                Keys.onPressed: (event) => root.cellKey(cell, event, null)
            }
        }
    }

    component ViewButton: QQC2.ToolButton {
        property int count: 0
        font: Kirigami.Theme.smallFont
        display: QQC2.AbstractButton.TextBesideIcon
        checked: count > 0
    }

    blockComponent: Item {
        implicitHeight: content.implicitHeight

        // Just made from the "/" menu: typing goes on in its first cell.
        Component.onCompleted: {
            if (root.columns.length > 0 && root.displayRows.length > 0 && CommandManager.takesCaret(root.block)) {
                root.focusCell(root.displayRows[0], root.columns[0].name);
            }
        }

        ColumnLayout {
            id: content
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: Kirigami.Units.smallSpacing

            // Header: what this is, and the view's filter, sort and grouping.
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Icon {
                    source: "view-table-of-contents-ltr"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                    opacity: 0.6
                }
                QQC2.Label {
                    text: i18nc("@title database block", "Database")
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
                Item {
                    Layout.fillWidth: true
                }
                ViewButton {
                    id: filterButton
                    count: root.filterCount
                    text: count ? i18nc("@action:button %1 is a count", "Filter (%1)", count) : i18nc("@action:button", "Filter")
                    icon.name: "view-filter"
                    onClicked: root.openPopup(filterPopup, filterButton, filterButton.width - filterPopup.width)
                }
                ViewButton {
                    id: sortButton
                    count: root.view.sort.length
                    text: count ? i18nc("@action:button %1 is a count", "Sort (%1)", count) : i18nc("@action:button", "Sort")
                    icon.name: "view-sort"
                    onClicked: root.openPopup(sortPopup, sortButton, 0)
                }
                ViewButton {
                    id: groupButton
                    count: root.view.group.length
                    text: count ? i18nc("@action:button %1 is a count", "Group (%1)", count) : i18nc("@action:button", "Group")
                    icon.name: "view-group"
                    onClicked: root.openPopup(groupPopup, groupButton, 0)
                }
            }

            Flickable {
                id: tableFlick
                Layout.fillWidth: true
                implicitHeight: table.implicitHeight + (hbar.visible ? hbar.height : 0)
                contentWidth: table.implicitWidth
                contentHeight: table.implicitHeight
                flickableDirection: Flickable.HorizontalFlick
                interactive: contentWidth > width
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                QQC2.ScrollBar.horizontal: QQC2.ScrollBar {
                    id: hbar
                    policy: tableFlick.contentWidth > tableFlick.width ? QQC2.ScrollBar.AlwaysOn : QQC2.ScrollBar.AlwaysOff
                }

                Column {
                    id: table
                    // The rows' handles (and room for the group arrows).
                    readonly property real gutter: Kirigami.Units.gridUnit * 1.5

                    // Dragging a row by its handle: only when rows are shown in the table's order.
                    readonly property bool canDrag: root.view.sort.length === 0 && root.view.group.length === 0 && root.rows.length > 1
                    property int dragRow: -1
                    property int dropSlot: -1 // the row it goes before; rows.length: the end
                    readonly property real rowsTop: root.rowHeight // below the column headers
                    function slotAt(y: real): int {
                        return Math.max(0, Math.min(root.rows.length, Math.round((y - table.rowsTop) / root.rowHeight)));
                    }
                    function finishDrag(): void {
                        const from = table.dragRow;
                        const slot = table.dropSlot;
                        table.dragRow = -1;
                        table.dropSlot = -1;
                        if (from < 0 || slot < 0) {
                            return;
                        }
                        const to = slot > from ? slot - 1 : slot;
                        if (to !== from) {
                            root.commit(DatabaseHelper.moveRow(root.dbMd, from, to));
                        }
                    }

                    // Column headers, and over them the edges to resize the columns with.
                    Item {
                        width: headRow.width
                        height: headRow.height
                        z: 1 // the line at an edge being dragged goes over the rows

                        Row {
                            id: headRow
                            Item {
                                width: table.gutter
                                height: 1
                            }
                            Repeater {
                                model: root.columns
                                delegate: Rectangle {
                                    id: head
                                    required property var modelData
                                    width: root.columnWidth(head.modelData)
                                    height: root.rowHeight
                                    color: headHover.hovered ? Qt.alpha(Kirigami.Theme.textColor, 0.06) : "transparent"

                                    GridLines {
                                        anchors.fill: parent
                                        withTop: true
                                    }

                                    HoverHandler {
                                        id: headHover
                                        cursorShape: Qt.PointingHandCursor
                                    }
                                    TapHandler {
                                        onTapped: {
                                            columnMenu.col = head.modelData.name;
                                            columnMenu.popup(head, 0, head.height);
                                        }
                                    }
                                    QQC2.ToolTip.visible: headHover.hovered
                                    QQC2.ToolTip.text: i18nc("@info:tooltip %1 is a column type", "%1 column — click for options", DatabaseHelper.typeLabel(head.modelData.type))
                                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: Kirigami.Units.smallSpacing
                                        anchors.rightMargin: Kirigami.Units.smallSpacing
                                        spacing: Kirigami.Units.smallSpacing
                                        Kirigami.Icon {
                                            source: DatabaseHelper.typeIcon(head.modelData.type)
                                            implicitWidth: Kirigami.Units.iconSizes.small
                                            implicitHeight: Kirigami.Units.iconSizes.small
                                            opacity: 0.6
                                        }
                                        // Muted, as in Notion.
                                        QQC2.Label {
                                            text: head.modelData.name
                                            textFormat: Text.PlainText
                                            font.pointSize: root.fontSize
                                            color: Kirigami.Theme.disabledTextColor
                                            elide: Text.ElideRight
                                            horizontalAlignment: head.modelData.type === "number" ? Text.AlignRight : Text.AlignLeft
                                            Layout.fillWidth: true
                                        }
                                    }
                                }
                            }
                            QQC2.ToolButton {
                                height: root.rowHeight
                                icon.name: "list-add"
                                display: QQC2.AbstractButton.IconOnly
                                text: i18nc("@action:button", "Add Column")
                                QQC2.ToolTip.visible: hovered
                                QQC2.ToolTip.text: text
                                onClicked: root.commit(DatabaseHelper.addColumn(root.dbMd, i18nc("@item default column name", "Column"), "text"))
                            }
                        }

                        Repeater {
                            model: root.columns
                            delegate: MouseArea {
                                id: edge
                                objectName: "columnEdge"
                                required property int index
                                required property var modelData

                                readonly property bool sizing: root.sizingColumn === edge.modelData.name
                                property real pressAt: 0
                                property real pressWidth: 0
                                function at(mouse: var): real { // (the column's edge goes along with the mouse, and the table can be scrolled)
                                    return mapToItem(root, mouse.x, 0).x + tableFlick.contentX;
                                }

                                x: {
                                    let end = table.gutter;
                                    for (let k = 0; k <= edge.index && k < root.columns.length; ++k) {
                                        end += root.columnWidth(root.columns[k]);
                                    }
                                    return end - Math.round(width / 2);
                                }
                                width: Math.round(Kirigami.Units.gridUnit * 0.6)
                                height: root.rowHeight
                                hoverEnabled: true
                                preventStealing: true
                                cursorShape: Qt.SplitHCursor

                                onPressed: (mouse) => {
                                    pressAt = at(mouse);
                                    pressWidth = root.columnWidth(edge.modelData);
                                }
                                onPositionChanged: (mouse) => {
                                    const by = at(mouse) - pressAt;
                                    if (pressed && (edge.sizing || Math.abs(by) > 2)) {
                                        root.sizingWidth = Math.max(DatabaseHelper.minColumnWidth, Math.min(DatabaseHelper.maxColumnWidth, Math.round((pressWidth + by) / root.sizeFactor)));
                                        root.sizingColumn = edge.modelData.name;
                                    }
                                }
                                onReleased: {
                                    if (edge.sizing) {
                                        root.commit(DatabaseHelper.setColumnWidth(root.dbMd, edge.modelData.name, root.sizingWidth));
                                        root.sizingColumn = "";
                                        tableFlick.returnToBounds();
                                    }
                                }
                                onCanceled: root.sizingColumn = ""
                                onDoubleClicked: root.commit(DatabaseHelper.setColumnWidth(root.dbMd, edge.modelData.name, 0))

                                QQC2.ToolTip.text: i18nc("@info:tooltip", "Drag to resize, double-click for the default width")
                                QQC2.ToolTip.visible: containsMouse && !pressed
                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

                                Rectangle {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    width: 2
                                    height: edge.sizing ? table.height : parent.height
                                    color: Kirigami.Theme.highlightColor
                                    visible: edge.containsMouse || edge.sizing
                                }
                            }
                        }
                    }

                    // Group headers, rows and "new row" lines, as the view says. What is in the
                    // ones near the window is made; they stay when the values change.
                    NearbyRows {
                        id: lineList
                        width: table.gutter + root.tableWidth
                        view: root.ListView.view
                        rows: lineRepeater
                        plainHeight: root.rowHeight

                        Repeater {
                            id: lineRepeater
                            model: ListModel {
                                id: lineModel
                            }
                            readonly property int wanted: root.lines.length
                            onWantedChanged: {
                                if (lineModel.count > wanted) {
                                    lineModel.remove(wanted, lineModel.count - wanted);
                                } else if (lineModel.count < wanted) {
                                    lineModel.append(Array.from({ length: wanted - lineModel.count }, () => ({ made: true })));
                                }
                            }
                            delegate: NearbyRow {
                                id: line
                                readonly property var modelData: root.lines[line.index] ?? ({ kind: "", depth: 0, row: -1 })
                                list: lineList
                                held: line.modelData.kind === "row" && (line.modelData.row === table.dragRow || line.modelData.row === root.heldRow)
                                content: line.modelData.kind === "group" ? groupLine : line.modelData.kind === "row" ? rowLine : line.modelData.kind === "add" ? addLine : null

                                Component {
                                    id: groupLine
                                    Item {
                                        implicitHeight: root.rowHeight
                                        QQC2.ToolButton {
                                            readonly property var col: root.column(line.modelData.col)
                                            readonly property bool folded: !!root.collapsed[line.modelData.key]
                                            x: line.modelData.depth * Kirigami.Units.gridUnit
                                            height: root.rowHeight
                                            flat: true
                                            icon.name: folded ? "go-next" : "go-down"
                                            font.pointSize: root.fontSize
                                            text: i18nc("@title database group: %1 column, %2 value, %3 row count", "%1: %2 (%3)", line.modelData.col, root.displayValue(col, line.modelData.value), line.modelData.count)
                                            onClicked: {
                                                const c = Object.assign({}, root.collapsed);
                                                c[line.modelData.key] = !folded;
                                                root.collapsed = c;
                                            }
                                        }
                                    }
                                }
                                Component {
                                    id: rowLine
                                    Row {
                                        id: rowItem
                                        readonly property int row: line.modelData.row ?? -1
                                        opacity: table.dragRow === rowItem.row ? 0.4 : 1
                                        HoverHandler {
                                            id: rowHover
                                        }
                                        // The row's handle: click for the row's actions, drag to reorder
                                        // (when the rows are shown in the order of the table).
                                        Item {
                                            id: handle
                                            width: table.gutter
                                            height: root.rowHeight
                                            Rectangle {
                                                anchors.centerIn: parent
                                                width: Math.min(parent.width, root.rowHeight) - 2
                                                height: width
                                                radius: Kirigami.Units.cornerRadius
                                                color: handleArea.pressed || rowMenu.visible && rowMenu.row === rowItem.row ? Qt.alpha(Kirigami.Theme.textColor, 0.15)
                                                    : handleArea.containsMouse ? Qt.alpha(Kirigami.Theme.textColor, 0.08) : "transparent"
                                            }
                                            Kirigami.Icon {
                                                anchors.centerIn: parent
                                                source: "drag-handle-symbolic"
                                                implicitWidth: Kirigami.Units.iconSizes.small
                                                implicitHeight: Kirigami.Units.iconSizes.small
                                                opacity: rowHover.hovered || handleArea.containsMouse || rowMenu.visible && rowMenu.row === rowItem.row ? 0.9 : 0.35
                                            }
                                            MouseArea {
                                                id: handleArea
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                preventStealing: true
                                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                                cursorShape: table.dragRow >= 0 ? Qt.ClosedHandCursor : (table.canDrag ? Qt.OpenHandCursor : Qt.PointingHandCursor)
                                                property real pressY: 0
                                                onPressed: (mouse) => {
                                                    pressY = mouse.y;
                                                    if (mouse.button === Qt.RightButton) {
                                                        root.openRowMenu(rowItem.row, null, null);
                                                    }
                                                }
                                                onPositionChanged: (mouse) => {
                                                    if (!pressed || !(pressedButtons & Qt.LeftButton) || !table.canDrag) {
                                                        return;
                                                    }
                                                    if (table.dragRow < 0 && Math.abs(mouse.y - pressY) > Qt.styleHints.startDragDistance) {
                                                        table.dragRow = rowItem.row;
                                                    }
                                                    if (table.dragRow >= 0) {
                                                        table.dropSlot = table.slotAt(mapToItem(table, mouse.x, mouse.y).y);
                                                    }
                                                }
                                                onReleased: (mouse) => {
                                                    if (mouse.button !== Qt.LeftButton) {
                                                        return;
                                                    }
                                                    if (table.dragRow >= 0) {
                                                        table.finishDrag();
                                                    } else {
                                                        root.openRowMenu(rowItem.row, null, handle);
                                                    }
                                                }
                                                onCanceled: {
                                                    table.dragRow = -1;
                                                    table.dropSlot = -1;
                                                }
                                                QQC2.ToolTip.visible: containsMouse && !pressed && !rowMenu.visible
                                                QQC2.ToolTip.text: table.canDrag ? i18nc("@info:tooltip", "Click for row actions, drag to move the row") : i18nc("@info:tooltip", "Row actions")
                                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                            }
                                        }
                                        Item {
                                            width: cells.width
                                            height: cells.height
                                            // The hovered row: a light tint.
                                            Rectangle {
                                                anchors.fill: parent
                                                color: rowHover.hovered ? Qt.alpha(Kirigami.Theme.textColor, 0.03) : "transparent"
                                            }
                                            Row {
                                                id: cells
                                                Repeater {
                                                    model: root.columns
                                                    delegate: Cell {
                                                        required property var modelData
                                                        row: line.modelData.row ?? -1
                                                        col: modelData
                                                    }
                                                }
                                            }
                                            // A right click anywhere on the row: the row's actions (with
                                            // Cut, Copy and Paste when in a text field being edited).
                                            MouseArea {
                                                anchors.fill: parent
                                                acceptedButtons: Qt.RightButton
                                                onClicked: (mouse) => {
                                                    const c = cells.childAt(mouse.x, mouse.y);
                                                    root.openRowMenu(rowItem.row, c && c.textField ? c.textField : null, null);
                                                }
                                            }
                                        }
                                    }
                                }
                                Component {
                                    id: addLine
                                    Item {
                                        implicitHeight: root.rowHeight * 0.9
                                        QQC2.ToolButton {
                                            x: table.gutter + Math.max(0, line.modelData.depth - 1) * Kirigami.Units.gridUnit
                                            height: root.rowHeight * 0.9
                                            flat: true
                                            icon.name: "list-add"
                                            font: Kirigami.Theme.smallFont
                                            opacity: hovered ? 1 : 0.6
                                            text: i18nc("@action:button", "New Row")
                                            onClicked: root.commit(DatabaseHelper.addRow(root.dbMd, line.modelData.prefill))
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // Where the dragged row would land.
                Rectangle {
                    visible: table.dragRow >= 0 && table.dropSlot >= 0 && table.dropSlot !== table.dragRow && table.dropSlot !== table.dragRow + 1
                    x: table.gutter
                    y: table.rowsTop + table.dropSlot * root.rowHeight - 1
                    width: root.tableWidth
                    height: 2
                    radius: 1
                    color: Kirigami.Theme.highlightColor
                }
            }

            QQC2.ToolButton {
                visible: root.view.group.length === 0 || root.rows.length === 0
                text: i18nc("@action:button", "New Row")
                icon.name: "list-add"
                font: Kirigami.Theme.smallFont
                opacity: hovered ? 1 : 0.6
                Layout.leftMargin: table.gutter
                onClicked: root.commit(DatabaseHelper.addRow(root.dbMd, {}))
            }
        }
    }
}
