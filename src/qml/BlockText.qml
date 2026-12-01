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

    implicitHeight: editing ? textEdit.implicitHeight : textView.implicitHeight
    implicitWidth: editing ? textEdit.implicitWidth : textView.implicitWidth

    required property var block
    required property var html
    required property var md
    required property var blockType
    required property var delegateModel
    required property var index

    onMdChanged: {
        if (textEdit) {
            if (textEdit.text !== root.md) {
                textEdit.text = root.md;
            }
            textEdit.lastSavedText = root.md;
        }
    }

    readonly property var model: delegateModel.model
    readonly property var modelIndex: delegateModel.modelIndex(index)

    property var color: Kirigami.Theme.textColor
    property int padding: 0
    property int fontBold: Kirigami.Theme.defaultFont.bold
    property int fontSize: Math.max(4, Math.round(Config.editorFont.pointSize * Config.editorZoom / 100)) // View › Zoom
    property string fontFamily: Config.editorFont.family

    property bool editing: false
    property int wrapMode: TextEdit.Wrap

    function headingLevel(): int {
        let t = root.md;
        if (!t) return 0;
        let match = t.match(/^\s*(#{1,6}) /);
        return match ? match[1].length : 0;
    }

    function isHeading(): bool {
        return headingLevel() > 0;
    }

    function getFontPointSize(arg): real {
        let level = headingLevel(arg);
        switch (level) {
        case 1: return root.fontSize * 2.0;
        case 2: return root.fontSize * 1.5;
        case 3: return root.fontSize * 1.2;
        case 4: return root.fontSize * 1.0;
        case 5: return root.fontSize * 0.8;
        case 6: return root.fontSize * 1.0;
        default: return root.fontSize;
        }
    }

    // Inline code: the fixed-width font on a light tint (Qt's own <code> style
    // asks for "Courier New", which often falls back to a proportional font).
    readonly property string codeStyle: "font-family:'" + Kirigami.Theme.fixedWidthFont.family + "','Hack','DejaVu Sans Mono',monospace; background-color:"
        + Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.09)) + ";"
    // Comments and suggested edits (docs/review.md): markers drawn as styled text.
    readonly property string reviewedHtml: {
        const h = root.html ?? "";
        if (!ReviewHelper.hasMarkers(h)) {
            return h;
        }
        return ReviewHelper.renderHtml(h, root.model ? (root.model.resolvedComments ?? []) : [],
                                       Kirigami.Theme.positiveTextColor.toString(),
                                       Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.neutralTextColor.r, Kirigami.Theme.neutralTextColor.g, Kirigami.Theme.neutralTextColor.b, 0.35)).toString());
    }
    readonly property string styledHtml: root.reviewedHtml.replace(/<code>/g, "<code style=\"" + codeStyle + "\">")

    function getFontWeight(arg): int {
        let level = headingLevel(arg);
        switch (level) {
        case 1:
        case 2:
        case 3:
        case 4:
        case 5:
            return Font.Bold;
        case 6:
            return Font.Normal;
        default:
            return root.fontBold ? Font.Bold : Font.Normal;
        }
    }

    TextEdit {
        id: textView

        anchors.fill: parent
        text: root.styledHtml
        textFormat: Text.RichText
        color: root.color
        wrapMode: root.wrapMode
        visible: !root.editing
        readOnly: true
        selectByMouse: false
        padding: root.padding
        font.pointSize: root.fontSize
        font.bold: root.fontBold
        font.family: root.fontFamily

    }

    MouseArea {
        anchors.fill: textView
        enabled: !root.editing
        hoverEnabled: true
        cursorShape: hoveringLink ? Qt.PointingHandCursor : Qt.IBeamCursor

        property bool hoveringLink: false

        onPositionChanged: (mouse) => {
            let link = textView.linkAt(mouse.x, mouse.y);
            hoveringLink = (link.length > 0) && (mouse.modifiers & Qt.ControlModifier);
        }

        onExited: {
            hoveringLink = false;
        }

        onClicked: (mouse) => {
            let link = textView.linkAt(mouse.x, mouse.y);
            if (link.length > 0 && (mouse.modifiers & Qt.ControlModifier)) {
                CommandManager.handleLink(link);
                return;
            }

            let clickIndex = textView.positionAt(mouse.x, mouse.y);
            const cursorPosition = CommandManager.getCursorInMdString(textView.getText(0, textView.text.length), root.md, clickIndex);

            model.requestFocus(root.block, cursorPosition);
        }
    }

    TextArea {
        id: textEdit

        text: root.md
        anchors.fill: parent
        visible: root.editing
        wrapMode: root.wrapMode
        background: null
        padding: root.padding
        font.pointSize: root.editing ? root.getFontPointSize() : root.fontSize
        font.bold: root.editing ? (root.isHeading() ? (root.getFontWeight() >= Font.Bold) : Boolean(root.fontBold)) : Boolean(root.fontBold)
        font.weight: root.editing ? root.getFontWeight() : (root.fontBold ? Font.Bold : Font.Normal)
        font.family: root.fontFamily
        color: root.color
        selectionColor: if (NavigationController.notebookColor) {
                            Kirigami.ColorUtils.tintWithAlpha(NavigationController.notebookColor, Kirigami.Theme.backgroundColor, 0.4)
                        } else {
                            Kirigami.Theme.highlightColor
                        }


        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.RightButton
            cursorShape: Qt.IBeamCursor
            onClicked: (mouse) => {
                textEdit.reportReviewSelection(); // for Add Comment / Suggest Edit in the menu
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

        placeholderText: {
            if (!root.block) {
                return "";
            }

            let currentType = root.block.data.type;
            let parentType = root.block.parent ? root.block.parent.data.type : -1;

            if (currentType === MDOptions.ElementType.Heading) {
                return "Heading";
            } else if (parentType === MDOptions.ElementType.ListItem) {
                return "List item";
            } else if (parentType === MDOptions.ElementType.Blockquote) {
                return "Quote";
            } else {
                return "Start typing or press '/' for commands";
            }
        }

        // Review markers styled in the raw text; their syntax all but hidden while suggesting.
        ReviewHighlighter {
            textDocument: textEdit.textDocument
            hideSyntax: EditorActions.suggesting
            insertColor: Kirigami.Theme.positiveTextColor
            deleteColor: Kirigami.Theme.negativeTextColor
            anchorColor: Qt.rgba(0.96, 0.75, 0.15, 0.28)
            syntaxColor: Kirigami.Theme.disabledTextColor
        }

        // Suggesting mode: the edit "replace [from, to) with insert" becomes
        // suggestions (Review::suggestEdit); typing then coalesces as usual.
        function suggestReplace(from: int, to: int, insert: string, forward: bool): void {
            const r = ReviewHelper.suggestInBlock(textEdit.text, root.model.reviewData(), from, to, insert, forward);
            if (!r.ok) {
                return;
            }
            textEdit.text = r.text;
            textEdit.cursorPosition = Math.min(r.cursor, textEdit.length);
            if (r.newId.length > 0) {
                // Who made it: in the note's data from now on (rebuilding the
                // review block now would end this block's editing).
                root.model.addPendingSuggestion(r.newId, r.author, r.time);
            }
        }

        // The keys suggesting mode takes over; true when handled.
        function handleSuggesting(event): bool {
            if (!EditorActions.suggesting) {
                return false;
            }
            const ctrl = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
            const sel = textEdit.selectionStart !== textEdit.selectionEnd;
            const a = textEdit.selectionStart;
            const b = textEdit.selectionEnd;
            const pos = textEdit.cursorPosition;
            if (event.key === Qt.Key_Backspace) {
                if (sel) suggestReplace(a, b, "", false);
                else if (pos > 0) suggestReplace(pos - 1, pos, "", false);
                return true; // never merges blocks while suggesting
            }
            if (event.key === Qt.Key_Delete) {
                if (sel) suggestReplace(a, b, "", true);
                else if (pos < textEdit.length) suggestReplace(pos, pos + 1, "", true);
                return true;
            }
            if (event.matches(StandardKey.Cut)) {
                if (sel) {
                    textEdit.copy();
                    suggestReplace(a, b, "", false);
                }
                return true;
            }
            if (event.matches(StandardKey.Paste)) {
                const t = ReviewHelper.clipboardText();
                if (t.length > 0) suggestReplace(a, b, t, false);
                return true;
            }
            // The caret steps over hidden marker syntax.
            if ((event.key === Qt.Key_Left || event.key === Qt.Key_Right) && !ctrl && !(event.modifiers & Qt.ShiftModifier) && !sel) {
                const fwd = event.key === Qt.Key_Right;
                const next = fwd ? Math.min(pos + 1, textEdit.length) : Math.max(pos - 1, 0);
                textEdit.cursorPosition = ReviewHelper.skipSyntax(textEdit.text, next, fwd);
                return true;
            }
            if (!ctrl && !(event.modifiers & Qt.AltModifier) && event.text.length > 0 && event.text.charCodeAt(0) >= 32 && event.text.charCodeAt(0) !== 127) {
                suggestReplace(a, b, event.text, false);
                return true;
            }
            return false;
        }

        property string lastSavedText: root.md
        property int lastSavedCursorPos: 0
        property bool lastSavedTextParsed: true

        Timer {
            id: editTimer
            interval: 500
            repeat: false
            onTriggered: {
                if (textEdit.lastSavedText !== textEdit.text) {
                    CommandManager.editText(root.block, textEdit.lastSavedText, textEdit.text, textEdit.lastSavedCursorPos, textEdit.cursorPosition);
                    textEdit.lastSavedText = textEdit.text;
                    textEdit.lastSavedCursorPos = textEdit.cursorPosition;
                    textEdit.lastSavedTextParsed = false
                }
            }
        }

        function flushTimer() {
            if (editTimer.running) {
                editTimer.stop();
                editTimer.triggered();
            }
        }

        onTextChanged: {
            if (root.editing && textEdit.text !== textEdit.lastSavedText) {
                editTimer.restart();
            }
        }

        // Comments and suggested edits act on the last selection (or cursor)
        // in the block being edited: remember it as offsets into the note.
        Timer {
            id: reviewSelectionTimer
            interval: 150
            onTriggered: textEdit.reportReviewSelection()
        }
        function reportReviewSelection(): void {
            reviewSelectionTimer.stop();
            if (root.editing && root.model && root.block) {
                root.model.setReviewSelection(root.block, textEdit.text, textEdit.selectionStart, textEdit.selectionEnd);
            }
        }
        onSelectionStartChanged: if (root.editing) reviewSelectionTimer.restart()
        onSelectionEndChanged: if (root.editing) reviewSelectionTimer.restart()
        onCursorPositionChanged: if (root.editing) reviewSelectionTimer.restart()

        Keys.onShortcutOverride: (event) => {
            if (event.key === Qt.Key_Escape) {
                event.accepted = true;
            }
        }

        Keys.onReturnPressed: event => {
            if (EditorActions.handleKeyEvent(event)) {
                return;
            }

            if (event.modifiers & Qt.ShiftModifier) {
                event.accepted = false;
                return;
            }

            flushTimer();
            const cursorPos = textEdit.cursorPosition;

            if (root.block.parent.data.type === MDOptions.ElementType.ListItem) {
                if (textEdit.text == "") {
                    if (!CommandManager.deIndentListItem(root.block, cursorPos)) {
                        CommandManager.convertToParagraph(root.block, cursorPos);
                    }
                } else {
                    textEdit.lastSavedTextParsed = true;
                    CommandManager.splitListItem(root.block, textEdit.text, cursorPos);
                }
            } else if (root.block.parent.data.type === MDOptions.ElementType.Blockquote) {
                if (!textEdit.text == "" || !CommandManager.moveOutsideBlockquote(root.block, cursorPos)) {
                    textEdit.lastSavedTextParsed = true;
                    CommandManager.splitBlock(root.block, textEdit.text, cursorPos);
                }
            } else {
                textEdit.lastSavedTextParsed = true;
                CommandManager.splitBlock(root.block, textEdit.text, textEdit.cursorPosition);
            }

            root.editing = false;
            event.accepted = true
        }

        Keys.onPressed: (event) => {
            if (EditorActions.handleKeyEvent(event)) {
                return;
            }

            if (event.key === Qt.Key_Escape) {
                model.clearFocus();
                model.clearSelection();
                textEdit.focus = false;
                event.accepted = true;
                return;
            }

            // Ctrl+V with an image on the clipboard (a screenshot, an image copied
            // in a browser, image files): saved/linked like Insert › Image and
            // inserted at the cursor, one undo step. Anything else pastes as text.
            if (event.matches(StandardKey.Paste) && NavigationController.noteFullPath.toString().length > 0) {
                const images = NoteMetadata.pastedImages(NavigationController.noteFullPath, NavigationController.notebookPath);
                if (images.length > 0) {
                    if (textEdit.selectedText.length > 0) {
                        textEdit.remove(textEdit.selectionStart, textEdit.selectionEnd);
                    }
                    const at = textEdit.cursorPosition;
                    const before = at > 0 && !/\s/.test(textEdit.text.charAt(at - 1)) ? " " : "";
                    textEdit.insert(at, before + images);
                    flushTimer();
                    event.accepted = true;
                    return;
                }
            }

            // Suggesting mode: text edits become suggestions (images pasted above are inserted as usual).
            if (textEdit.handleSuggesting(event)) {
                event.accepted = true;
                return;
            }

            if (event.matches(StandardKey.SelectAll)) {
                if (textEdit.text.length === 0 || textEdit.selectedText.length === textEdit.text.length) {
                    model.clearFocus();
                    model.selectAll();
                    textEdit.focus = false;
                    event.accepted = true;
                    return;
                }
            }

            if (event.key === Qt.Key_Space) {
                if (CommandManager.autoTransform(root.block, textEdit.text, textEdit.cursorPosition, index)) {
                    textEdit.text = root.md;
                    event.accepted = true;
                    flushTimer();
                    return;
                }
            }

            if (event.key === Qt.Key_Z && (event.modifiers & Qt.ControlModifier)) {
                flushTimer();
                textEdit.lastSavedTextParsed = true;
                if (event.modifiers & Qt.ShiftModifier) {
                    CommandManager.redo();
                } else {
                    CommandManager.undo();
                }
                event.accepted = true;
            }

            if (event.key === Qt.Key_Backspace && textEdit.cursorPosition === 0) {
                flushTimer();
                if (CommandManager.convertToParagraph(root.block, 0)) {
                    event.accepted = true;
                    return;
                }

                CommandManager.mergeWithPreviousBlock(root.block, textEdit.text);
            }

            // Delete at the end pulls the next block's text up (a list item: its sub-items too).
            if (event.key === Qt.Key_Delete && !(event.modifiers & Qt.ControlModifier) && textEdit.selectedText.length === 0
                    && textEdit.cursorPosition === textEdit.length) {
                flushTimer();
                if (CommandManager.mergeWithNextBlock(root.block, textEdit.text)) {
                    textEdit.lastSavedTextParsed = true;
                    event.accepted = true;
                    return;
                }
            }

            if (event.key === Qt.Key_Backtab) {
                if (root.block.parent.data.type === MDOptions.ElementType.ListItem) {
                    flushTimer();
                    CommandManager.deIndentListItem(root.block, textEdit.cursorPosition)
                    event.accepted = true
                }
            }

            if (event.key === Qt.Key_Tab) {
                if (root.block.parent.data.type === MDOptions.ElementType.ListItem) {
                    flushTimer();
                    CommandManager.indentListItem(root.block, textEdit.cursorPosition)
                    event.accepted = true
                }
            }

            if (event.key === Qt.Key_Up) {
                let textBeforeCursor = textEdit.text.substring(0, textEdit.cursorPosition);
                if (textBeforeCursor.indexOf('\n') === -1) {
                    CommandManager.moveToPreviousBlock(root.block, textEdit.text, textEdit.cursorPosition);
                    flushTimer();
                    event.accepted = true;
                }
            }

            if (event.key === Qt.Key_Down) {
                let textAfterCursor = textEdit.text.substring(textEdit.cursorPosition);
                if (textAfterCursor.indexOf('\n') === -1) {
                    CommandManager.moveToNextBlock(root.block, textEdit.text, textEdit.cursorPosition);
                    flushTimer();
                    event.accepted = true;
                }
            }
        }

        onActiveFocusChanged: {
            if (!activeFocus) {
                if (model.focusedBlock() === root.block) {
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
                        // Focus lost due to some unknown reason
                        // We need to bring it back
                        Qt.callLater(() => {
                            model.requestFocus(root.block, model.focusedBlockCursorPos());
                        })
                        return;
                    }
                }

                root.editing = false;
                
                flushTimer();
                
                if (!lastSavedTextParsed) {
                    CommandManager.parseBlock(root.block, textEdit.text);
                    lastSavedTextParsed = true;
                }
            } else {
                textEdit.lastSavedCursorPos = textEdit.cursorPosition;
                model.setFocusedBlock(root.block, textEdit.cursorPosition);
            }
        }
    }

    Connections {
        target: model

        function onReviewSelectionFlushRequested() {
            if (root.editing && textEdit.activeFocus) {
                textEdit.reportReviewSelection();
            }
        }

        function onFocusRequested(requestedBlock, cursorPosition) {
            if (requestedBlock === root.block) {
                root.editing = true;

                if (cursorPosition >= 0) {
                    textEdit.cursorPosition = cursorPosition;
                }

                textEdit.forceActiveFocus();
            }
        }
    }

    Component.onCompleted: {
        Qt.callLater(() => {
            if (root && root.block === model.focusedBlock()) {
                root.editing = true;

                textEdit.cursorPosition = model.focusedBlockCursorPos();

                textEdit.forceActiveFocus();
            }
        })
    }
}
