// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Window

import org.kde.kirigami as Kirigami
import org.kde.marknote

Item {
    id: root

    implicitHeight: editing && field ? field.implicitHeight : textView.implicitHeight
    implicitWidth: editing && field ? field.implicitWidth : textView.implicitWidth

    required property var block
    required property var html
    required property var md
    required property var model
    required property int rowIndex
    required property int columnIndex

    property var color: Kirigami.Theme.textColor
    property int padding: 0
    property int fontSize: Math.max(4, Math.round(Config.editorFont.pointSize * Config.editorZoom / 100)) // View › Zoom
    property string fontFamily: Config.editorFont.family

    property bool editing: false
    /// The field to edit it in: made when it is first edited (a table has many cells, and one is edited at a time).
    readonly property var field: fieldLoader.item
    property bool fieldMade: false
    onEditingChanged: if (editing) fieldMade = true
    property bool bold: false // the header row
    property int wrapMode: TextEdit.Wrap

    property string lastSavedText: ""
    property int lastSavedCursorPos: 0
    property bool lastSavedTextParsed: false

    /// Whether the table has left the note: this cell goes too, and what still happens in it is no edit.
    function gone(): bool {
        return !root.block || !CommandManager.isInNote(root.block);
    }
    /// Whether the note's caret is in this cell.
    function focused(): bool {
        return root.model?.focusedBlock() === root.block && root.model.focusedTableRow() === root.rowIndex && root.model.focusedTableColumn() === root.columnIndex;
    }

    function flushTimer() {
        if (editTimer.running && field) {
            editTimer.stop();
            if (lastSavedText !== field.text) {
                CommandManager.editTableCellText(root.block, root.rowIndex, root.columnIndex, lastSavedText, field.text, lastSavedCursorPos, field.cursorPosition);
            }
            lastSavedText = field.text;
            lastSavedCursorPos = field.cursorPosition;
        }
    }

    Timer {
        id: editTimer

        interval: 500
        onTriggered: {
            if (lastSavedText !== field.text) {
                CommandManager.editTableCellText(root.block, root.rowIndex, root.columnIndex, lastSavedText, field.text, lastSavedCursorPos, field.cursorPosition);
            }

            lastSavedText = field.text;
            lastSavedCursorPos = field.cursorPosition;
        }
    }

    readonly property string coloredHtml: ColorHelper.renderHtml(root.html ?? "", Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor) === Kirigami.ColorUtils.Dark)
    readonly property string reviewedHtml: ReviewHelper.hasMarkers(root.coloredHtml)
              ? ReviewHelper.renderHtml(root.coloredHtml, root.model ? (root.model.resolvedComments ?? []) : [],
                                        Kirigami.Theme.positiveTextColor.toString(),
                                        Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.neutralTextColor.r, Kirigami.Theme.neutralTextColor.g, Kirigami.Theme.neutralTextColor.b, 0.35)).toString(),
                                       Kirigami.Theme.negativeTextColor.toString()) // deletions red, insertions green
              : root.coloredHtml
    // Links to notes as page chips (docs/pages.md), as in text blocks.
    readonly property string notePath: NavigationController.noteFullPath.toString()
    readonly property string chippedHtml: root.reviewedHtml.indexOf(".md") === -1 ? root.reviewedHtml
        : PageLinkHelper.renderHtml(root.reviewedHtml, root.notePath, Kirigami.Theme.textColor.toString(), Kirigami.Theme.disabledTextColor.toString())

    PageChips {
        id: pageChips
        textDocument: textView.textDocument
        notePath: root.notePath
    }

    PageChipLayer {
        id: chipLayer
        anchors.fill: textView
        z: -1
        view: textView
        chips: root.editing ? [] : pageChips.chips
    }

    TextEdit {
        id: textView

        anchors.fill: parent
        text: MathHelper.hasMath(root.chippedHtml) && MathHelper.revision >= 0
            ? MathHelper.renderHtml(root.chippedHtml, Config.editorFont.family, root.fontSize, root.color, Screen.devicePixelRatio) : root.chippedHtml
        textFormat: Text.RichText
        color: root.color
        wrapMode: root.wrapMode
        visible: !root.editing
        readOnly: true
        selectByMouse: false
        padding: root.padding
        font.pointSize: root.fontSize
        font.family: root.fontFamily
        font.bold: root.bold
    }

    MouseArea {
        anchors.fill: textView
        enabled: !root.editing
        hoverEnabled: true
        cursorShape: hoveringLink ? Qt.PointingHandCursor : Qt.IBeamCursor

        property bool hoveringLink: false
        // A page chip under the mouse: a click opens its note (no Ctrl needed).
        property string hoveredPage: ""
        property bool hoveredPageMissing: false

        onPositionChanged: (mouse) => {
            let link = chipLayer.linkAt(mouse.x, mouse.y);
            const page = link.length > 0 && PageLinkHelper.isPageLink(link);
            hoveredPage = page ? link : "";
            hoveredPageMissing = page && !PageLinkHelper.exists(link, root.notePath);
            hoveringLink = (link.length > 0) && ((mouse.modifiers & Qt.ControlModifier) || (page && !hoveredPageMissing));
        }

        onExited: {
            hoveringLink = false;
            hoveredPage = "";
        }

        ToolTip.visible: hoveredPage.length > 0 && hoveredPageMissing
        ToolTip.text: i18nc("@info:tooltip a link to a note that does not exist", "Note not found")
        ToolTip.delay: Kirigami.Units.toolTipDelay

        onClicked: (mouse) => {
            let link = chipLayer.linkAt(mouse.x, mouse.y);
            if (link.length > 0 && PageLinkHelper.isPageLink(link) && EditorActions.openPageLink(link)) {
                return;
            }
            if (link.length > 0 && (mouse.modifiers & Qt.ControlModifier)) {
                CommandManager.handleLink(link);
                return;
            }

            // The chips' icons are not in the Markdown.
            const shown = pageChips.withoutIcons(textView.getText(0, textView.text.length), textView.positionAt(mouse.x, mouse.y));
            const cursorPosition = CommandManager.getCursorInMdString(shown.text, root.md, shown.index);

            model.requestFocusOnTable(root.block, root.rowIndex, root.columnIndex, cursorPosition);
        }
    }

    Loader {
        id: fieldLoader
        anchors.fill: parent
        active: root.fieldMade
        sourceComponent: TextArea {
            id: textEdit

            DragOutOfText {}
            text: root.md
            readOnly: EditorActions.viewing
            anchors.fill: parent
            visible: root.editing
            wrapMode: root.wrapMode
            background: null
            padding: root.padding
            font.pointSize: root.fontSize
            font.family: root.fontFamily
            color: root.color
            selectionColor: Kirigami.ColorUtils.tintWithAlpha(EditorActions.accent, Kirigami.Theme.backgroundColor, 0.4)
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                cursorShape: Qt.IBeamCursor
                onClicked: (mouse) => {
                    // A misspelled word there: Add to Dictionary / Ignore in the menu.
                    EditorActions.spellTarget = null;
                    if (Config.checkSpelling) {
                        const w = SpellChecker.wordAt(textEdit.text, textEdit.positionAt(mouse.x, mouse.y));
                        if (w.word && w.misspelled) {
                            EditorActions.spellTarget = { block: root.block, start: w.start, end: w.end, word: w.word, suggestions: [], noReplace: true };
                        }
                    }
                    let p = root;
                    while (p) {
                        if (p.openContextMenu) {
                            p.openContextMenu(textEdit, mouse.x, mouse.y);
                            break;
                        }
                        p = p.parent;
                    }
                }
            }

            // Misspelled words underlined (the "Check spelling" setting). Only
            // in the block being edited: a Shape in every block makes each move
            // of a block notify everything inside it, which made long lists
            // take minutes to show.
            Loader {
                active: Config.checkSpelling && root.editing
                sourceComponent: SpellUnderlines {
                    target: textEdit
                    active: true
                }
            }

            // Review markers and the tags of colors are hidden here too.
            HiddenSyntax {
                id: hiddenSyntax
                field: textEdit
            }
            /// Colors what is selected, or the word at the caret (BlockView.colorText).
            function colorText(look: var): void {
                const now = ColorHelper.lookOf(textEdit.text, textEdit.selectionStart, textEdit.selectionEnd);
                const r = ColorHelper.paint(textEdit.text, textEdit.selectionStart, textEdit.selectionEnd, ColorHelper.choose(look, now));
                if (r.text !== textEdit.text) {
                    flushTimer();
                    textEdit.text = r.text;
                    textEdit.select(r.from, r.to);
                    flushTimer();
                }
            }
            function lookNow(): var {
                return ColorHelper.lookOf(textEdit.text, textEdit.selectionStart, textEdit.selectionEnd);
            }

            property bool isProgrammaticUpdate: false

            function flushTimer() {
                root.flushTimer();
            }

            onTextChanged: {
                if (isProgrammaticUpdate) return;
                if (textEdit.activeFocus && textEdit.text !== lastSavedText && !lastSavedTextParsed) {
                    editTimer.restart();
                }
                lastSavedTextParsed = false;
            }

            Keys.onShortcutOverride: (event) => {
                if (event.key === Qt.Key_Escape) {
                    event.accepted = true;
                }
            }

            onPressed: EditorActions.caretX = -1
            onCursorPositionChanged: {
                if (textEdit.activeFocus && root.focused()) {
                    root.model.setFocusedBlockToTable(root.block, root.rowIndex, root.columnIndex, textEdit.cursorPosition);
                }
            }
            /// The focus went to nothing in particular (the window lost it, or an item around took it): back here.
            function regainFocus(): void {
                if (typeof root === "undefined" || !root) {
                    return; // (this field is going)
                }
                if (root.editing && !root.gone() && textEdit.Window.active && !textEdit.activeFocus && root.focused()) {
                    textEdit.forceActiveFocus();
                }
            }

            /// Suggesting mode: the edit "replace [from, to) with insert" becomes suggestions, as in text (BlockText.suggestReplace).
            function suggestReplace(from: int, to: int, insert: string, forward: bool): void {
                const r = ReviewHelper.suggestInBlock(textEdit.text, root.model.reviewData(), from, to, insert, forward);
                if (!r.ok) {
                    return;
                }
                textEdit.text = r.text;
                textEdit.cursorPosition = Math.min(r.cursor, textEdit.length);
                if (r.newId.length > 0) {
                    root.model.addPendingSuggestion(r.newId, r.author, r.time);
                }
            }
            /// The keys suggesting mode takes over; true when handled.
            function handleSuggesting(event): bool {
                if (!EditorActions.suggesting) {
                    return false;
                }
                const ctrl = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
                const a = textEdit.selectionStart;
                const b = textEdit.selectionEnd;
                const pos = textEdit.cursorPosition;
                if (event.matches(StandardKey.Paste)) {
                    const text = ReviewHelper.clipboardText().replace(/\s*\n\s*/g, " ");
                    if (text.length > 0) suggestReplace(a, b, text, false);
                    return true;
                }
                if (event.matches(StandardKey.Cut)) {
                    textEdit.copy();
                    if (a !== b) suggestReplace(a, b, "", false);
                    return true;
                }
                if (event.key === Qt.Key_Backspace) {
                    const word = /\S*\s*$/.exec(textEdit.text.slice(0, pos))[0].length;
                    if (a !== b) suggestReplace(a, b, "", false);
                    else if (pos > 0) suggestReplace(ctrl ? pos - Math.max(1, word) : pos - 1, pos, "", false);
                    return true;
                }
                if (event.key === Qt.Key_Delete) {
                    const word = /^\s*\S*/.exec(textEdit.text.slice(pos))[0].length;
                    if (a !== b) suggestReplace(a, b, "", true);
                    else if (pos < textEdit.length) suggestReplace(pos, ctrl ? pos + Math.max(1, word) : pos + 1, "", true);
                    return true;
                }
                if (!ctrl && !(event.modifiers & Qt.AltModifier) && event.text.length > 0 && event.text.charCodeAt(0) >= 32 && event.text.charCodeAt(0) !== 127) {
                    suggestReplace(a, b, event.text, false);
                    return true;
                }
                return false;
            }

            Keys.onPressed: (event) => {
                EditorActions.noteKey(event);
                if (EditorActions.handleKeyEvent(event)) {
                    return;
                }
                if (!editTimer.running) {
                    root.lastSavedCursorPos = textEdit.cursorPosition; // where undoing the next edit puts the caret
                }

                if (event.key === Qt.Key_Escape) {
                    model.clearFocus();
                    model.clearSelection();
                    textEdit.focus = false;
                    event.accepted = true;
                    return;
                }

                if (textEdit.handleSuggesting(event) || hiddenSyntax.handle(event, !EditorActions.suggesting && !EditorActions.viewing)) {
                    event.accepted = true;
                    return;
                }

                if (event.matches(StandardKey.SelectAll)) {
                    if (textEdit.text.length === 0 || textEdit.selectedText.length === textEdit.text.length) {
                        event.accepted = true;
                        EditorActions.viewOf(root)?.selectAllBlocks(false);
                        return;
                    }
                }

                if (event.key === Qt.Key_Z && (event.modifiers & Qt.ControlModifier)) {
                    flushTimer();
                    if (event.modifiers & Qt.ShiftModifier) {
                        CommandManager.redo();
                    } else {
                        CommandManager.undo();
                    }
                    event.accepted = true;
                    return;
                }

                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    if (event.modifiers & Qt.ShiftModifier) {
                        event.accepted = true; // (a cell is one line in Markdown)
                        return;
                    }

                    flushTimer();
                    CommandManager.moveToBottomTableCell(root.block, root.rowIndex, root.columnIndex, textEdit.cursorPosition, true);
                    event.accepted = true;
                    return;
                }

                // Tab and Shift+Tab: the next cell and the one before.
                if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                    flushTimer();
                    if (event.key === Qt.Key_Tab) {
                        CommandManager.moveToRightTableCell(root.block, root.rowIndex, root.columnIndex);
                    } else {
                        CommandManager.moveToLeftTableCell(root.block, root.rowIndex, root.columnIndex);
                    }
                    event.accepted = true;
                    return;
                }

                // Shift+Up from the first line of a cell, Shift+Down from the last: whole blocks (BlockView.extendBlockSelection).
                if ((event.modifiers & Qt.ShiftModifier) && !(event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier))
                        && ((event.key === Qt.Key_Up && EditorActions.onFirstLine(textEdit)) || (event.key === Qt.Key_Down && EditorActions.onLastLine(textEdit)))) {
                    for (let p = root; p; p = p.parent) {
                        if (p.extendBlockSelection) {
                            flushTimer();
                            p.extendBlockSelection(root.block, textEdit.cursorPosition, event.key === Qt.Key_Up ? -1 : 1);
                            event.accepted = true;
                            return;
                        }
                    }
                }

                // (With Shift or Ctrl the caret moves, or selects, in the cell.)
                if (textEdit.selectedText || (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier))) {
                    return;
                }

                if (event.key === Qt.Key_Left && (textEdit.cursorPosition === 0 || (hiddenSyntax.any && hiddenSyntax.atEdge(false)))) {
                    CommandManager.moveToLeftTableCell(root.block, root.rowIndex, root.columnIndex);
                    event.accepted = true;
                } else if (event.key === Qt.Key_Right && (textEdit.cursorPosition === textEdit.text.length || (hiddenSyntax.any && hiddenSyntax.atEdge(true)))) {
                    CommandManager.moveToRightTableCell(root.block, root.rowIndex, root.columnIndex);
                    event.accepted = true;
                } else if (event.key === Qt.Key_Up) {
                    if (EditorActions.onFirstLine(textEdit)) {
                        CommandManager.moveToTopTableCell(root.block, root.rowIndex, root.columnIndex, textEdit.cursorPosition);
                        event.accepted = true;
                    }
                } else if (event.key === Qt.Key_Down) {
                    if (EditorActions.onLastLine(textEdit)) {
                        CommandManager.moveToBottomTableCell(root.block, root.rowIndex, root.columnIndex, textEdit.cursorPosition);
                        event.accepted = true;
                    }
                }
            }

            onActiveFocusChanged: {
                if (!activeFocus) {
                    if (model.focusedBlock() === root.block && model.focusedTableRow() === root.rowIndex && model.focusedTableColumn() === root.columnIndex) {
                        let activeItem = textEdit.Window.activeFocusItem;
                        let isFallback = !activeItem;
                        let p = root.parent;
                        while (p && !isFallback) {
                            if (activeItem === p) isFallback = true;
                            p = p.parent;
                        }

                        if (!isFallback) {
                            model.setFocusedBlock(null, -1);
                        } else {
                            // (A function of the field: not called when it is gone by then.)
                            Qt.callLater(textEdit.regainFocus);
                            return;
                        }
                    }

                    flushTimer();
                    root.editing = false;
                } else {
                    lastSavedText = textEdit.text;
                    lastSavedCursorPos = textEdit.cursorPosition;
                    model.setFocusedBlockToTable(root.block, root.rowIndex, root.columnIndex, textEdit.cursorPosition);
                }
            }
        }
    }

    Connections {
        target: root.model

        function onEditsFlushRequested() {
            root.flushTimer();
        }

        function onFocusRequestedOnTable(requestedBlock, row, column, cursorPosition) {
            if (requestedBlock === root.block && row === root.rowIndex && column === root.columnIndex) {
                root.editing = true;

                if (cursorPosition >= 0) {
                    root.field.cursorPosition = Math.min(cursorPosition, root.field.length);
                }

                root.field.forceActiveFocus();
            }
        }
    }

    Component.onCompleted: {
        Qt.callLater(() => {
            if (typeof root === "undefined" || typeof root?.focused !== "function") {
                return; // (the cell went meanwhile)
            }
            if (root.focused()) {
                root.editing = true;
                root.field.cursorPosition = Math.min(model.focusedBlockCursorPos(), root.field.length);
                root.field.forceActiveFocus();
            }
        })
    }

    Connections {
        target: root

        function onMdChanged() {
            root.lastSavedText = root.md;
            if (root.field && root.field.text !== root.md) {
                root.field.isProgrammaticUpdate = true;
                root.field.text = root.md;
                root.field.isProgrammaticUpdate = false;
            }
        }
    }
}
