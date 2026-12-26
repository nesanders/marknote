// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Window
import org.kde.kquickcontrolsaddons as KQuickControlsAddons

import org.kde.kirigami as Kirigami
import org.kde.syntaxhighlighting
import org.kde.marknote

BlockTemplate {
    id: root

    isFinalBlock: true
    topMargin: Kirigami.Units.smallSpacing
    bottomMargin: Kirigami.Units.smallSpacing

    readonly property var blockData: root.block.data

    readonly property var text: blockData.text
    property var language: blockData.lang

    property int fontSize: Math.max(4, Math.round(Config.editorFont.pointSize * Config.editorZoom / 100)) // View › Zoom

    readonly property bool isMermaid: MermaidHelper.isMermaid(String(root.language || ""), String(root.text || ""))
    readonly property bool hasCode: String(root.text || "").trim().length > 0
    property bool sourceVisible: false
    readonly property bool showDiagram: root.isMermaid && !root.sourceVisible && root.hasCode
    property string diagramId: root.showDiagram ? MermaidHelper.diagramId(String(root.text || ""), Kirigami.Theme.backgroundColor.hslLightness < 0.5) : ""

    onIsMermaidChanged: {
        if (root.isMermaid && !root.hasCode) {
            root.sourceVisible = true;
        }
    }

    blockComponent: Item {
        implicitWidth: parent.width
        implicitHeight: root.showDiagram
                        ? Math.max(diagramContainer.implicitHeight, buttonRow.implicitHeight + buttonRow.anchors.topMargin * 2)
                        : scrollView.implicitHeight

        Item {
            id: diagramContainer
            visible: root.showDiagram
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
            }
            implicitHeight: Math.max(Kirigami.Units.gridUnit * 6, diagramColumn.implicitHeight + Kirigami.Units.largeSpacing * 2)

            Rectangle {
                anchors.fill: parent
                color: Qt.alpha(Kirigami.Theme.textColor, 0.05) // subtle, as in Notion
                radius: Kirigami.Units.cornerRadius
            }

            ColumnLayout {
                id: diagramColumn
                anchors {
                    left: parent.left
                    right: parent.right
                    top: parent.top
                    margins: Kirigami.Units.largeSpacing
                }
                spacing: Kirigami.Units.smallSpacing

                Image {
                    id: diagramImage
                    Layout.alignment: Qt.AlignHCenter
                    Layout.maximumWidth: parent.width - Kirigami.Units.largeSpacing * 2
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    source: root.showDiagram && root.diagramId.length > 0 ? ("image://mermaid/" + root.diagramId) : ""

                    BusyIndicator {
                        anchors.centerIn: parent
                        running: diagramImage.status === Image.Loading
                        visible: running
                    }
                }

                Kirigami.InlineMessage {
                    id: errorMessage
                    Layout.fillWidth: true
                    type: Kirigami.MessageType.Error
                    visible: diagramImage.status === Image.Error
                    text: i18n("Diagram rendering failed. Check Mermaid syntax.")
                }
            }

            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    root.sourceVisible = true;
                    if (root.cppModel) {
                        root.cppModel.requestFocus(root.block, codeText.text.length);
                    }
                    codeText.forceActiveFocus();
                }
            }
        }

        Flickable {
            id: scrollView

            visible: !root.showDiagram

            implicitWidth: parent.width
            implicitHeight: codeText.implicitHeight + (ScrollBar.horizontal.visible ? ScrollBar.horizontal.height : 0)

            contentWidth: codeText.width
            contentHeight: codeText.implicitHeight
            
            flickableDirection: Flickable.HorizontalFlick
            clip: true
            
            ScrollBar.horizontal: ScrollBar {
                policy: ScrollBar.AsNeeded
            }

            NestedView {
                view: scrollView
            }

            TextArea {
                id: codeText
                /// (No Markdown is looked for in it.)
                readonly property bool isCode: true
                text: blockData.text
                DragOutOfText {}
                // (Suggesting: there are no suggestions in code, and it is not changed without one.)
                readOnly: EditorActions.viewing || EditorActions.suggesting
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: root.fontSize
                color: Kirigami.Theme.textColor
                padding: Kirigami.Units.largeSpacing

                width: Math.max(implicitWidth, scrollView.width)
                implicitHeight: Math.max(buttonRow.implicitHeight + buttonRow.anchors.topMargin * 2, contentHeight + topPadding + bottomPadding)

                background: Rectangle {
                    color: Qt.alpha(Kirigami.Theme.textColor, 0.05) // subtle, as in Notion
                    radius: Kirigami.Units.cornerRadius
                }
                selectionColor: Kirigami.ColorUtils.tintWithAlpha(EditorActions.accent, Kirigami.Theme.backgroundColor, 0.4)
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.RightButton
                    cursorShape: Qt.IBeamCursor
                    onClicked: (mouse) => {
                        root.openContextMenu(codeText, mouse.x, mouse.y);
                    }
                }

                // Lines as high as those of the text around it.
                LineSpacing {
                    textDocument: codeText.textDocument
                    percent: Math.max(100, Math.round(150 * codeInfo.pixelSize / codeMetrics.height))
                }
                FontMetrics {
                    id: codeMetrics
                    font: codeText.font
                }
                FontInfo {
                    id: codeInfo
                    font: codeText.font
                }

                property string lastSavedText: root.blockData.text
                property int lastSavedCursorPos: 0
                property bool isProgrammaticUpdate: false

                Timer {
                    id: editTimer
                    interval: 500
                    repeat: false
                    onTriggered: {
                        if (codeText.gone()) {
                            return;
                        }
                        if (codeText.lastSavedText !== codeText.text || languageTextField.lastSavedLanguage !== languageTextField.text) {
                            CommandManager.editCode(root.block, codeText.lastSavedText, codeText.text, codeText.lastSavedCursorPos, codeText.cursorPosition, languageTextField.lastSavedLanguage, languageTextField.text);
                            codeText.lastSavedText = codeText.text;
                            codeText.lastSavedCursorPos = codeText.cursorPosition;
                            languageTextField.lastSavedLanguage = languageTextField.text;
                        }
                    }
                }

                /// Whether the block has left the note: this field goes too, and what still happens in it is no edit.
                function gone(): bool {
                    return !root.block || !CommandManager.isInNote(root.block);
                }
                /// The focus went to nothing in particular (the window lost it, or an item around took it): back here.
                function regainFocus(): void {
                    if (typeof root === "undefined" || !root) {
                        return; // (this field is going)
                    }
                    if (!codeText.gone() && codeText.Window.active && !codeText.activeFocus && !languageTextField.activeFocus && root.cppModel?.focusedBlock() === root.block) {
                        codeText.forceActiveFocus();
                    }
                }
                onPressed: EditorActions.caretX = -1
                onCursorPositionChanged: {
                    if (codeText.activeFocus && root.cppModel?.focusedBlock() === root.block) {
                        root.cppModel.setFocusedBlock(root.block, codeText.cursorPosition);
                    }
                }
                /// Shift+Up/Down/Left/Right out of the code: selects whole blocks (BlockView.extendBlockSelection).
                function extendAcrossBlocks(event): bool {
                    if (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier)) {
                        return false;
                    }
                    const pos = codeText.cursorPosition;
                    const delta = (event.key === Qt.Key_Up && EditorActions.onFirstLine(codeText)) || (event.key === Qt.Key_Left && pos === 0) ? -1
                        : (event.key === Qt.Key_Down && EditorActions.onLastLine(codeText)) || (event.key === Qt.Key_Right && pos === codeText.length) ? 1 : 0;
                    for (let p = delta === 0 ? null : root; p; p = p.parent) {
                        if (p.extendBlockSelection) {
                            flushTimer();
                            return p.extendBlockSelection(root.block, pos, delta);
                        }
                    }
                    return false;
                }

                function indentLines(more: bool): void {
                    if (codeText.readOnly) {
                        return;
                    }
                    const text = codeText.text;
                    const start = codeText.selectionStart;
                    const end = codeText.selectionEnd;
                    const from = text.lastIndexOf("\n", start - 1) + 1;
                    // (A line only the end of the selection touches is not selected.)
                    const last = end > start && text[end - 1] === "\n" ? end - 1 : end;
                    const to = text.indexOf("\n", last) < 0 ? text.length : text.indexOf("\n", last);
                    const lines = text.slice(from, to).split("\n");
                    const out = lines.map(line => more ? (line.length > 0 ? "\t" + line : line) : line.replace(/^(\t| {1,4})/, "")).join("\n");
                    if (out === lines.join("\n")) {
                        return;
                    }
                    codeText.remove(from, to);
                    codeText.insert(from, out);
                    if (end > start) {
                        codeText.select(from, from + out.length);
                    } else {
                        codeText.cursorPosition = Math.max(from, start - (to - from - out.length));
                    }
                }

                function flushTimer() {
                    if (editTimer.running) {
                        editTimer.stop();
                        editTimer.triggered();
                    }
                }

                onTextChanged: {
                    if (isProgrammaticUpdate) return;
                    if (codeText.activeFocus && codeText.text !== codeText.lastSavedText) {
                        editTimer.restart();
                    }
                }

                Keys.onReturnPressed: event => {
                    if (EditorActions.handleKeyEvent(event)) {
                        return;
                    }
                    EditorActions.caretX = -1;
                    if (codeText.readOnly || codeText.gone()) {
                        event.accepted = true;
                        return;
                    }

                    if (event.modifiers & Qt.ShiftModifier) {
                        if (codeText.selectedText.length > 0) {
                            codeText.remove(codeText.selectionStart, codeText.selectionEnd);
                        }
                        editTimer.stop();
                        CommandManager.splitCode(root.block, codeText.lastSavedText, codeText.text, codeText.cursorPosition, languageTextField.lastSavedLanguage, languageTextField.text);
                        codeText.lastSavedText = codeText.text.substring(0, codeText.cursorPosition);
                        event.accepted = true;
                    } else {
                        flushTimer();
                        event.accepted = false;
                    }
                }

                Keys.onShortcutOverride: (event) => {
                    if (event.key === Qt.Key_Escape) {
                        event.accepted = true;
                    }
                }

                Keys.onPressed: (event) => {
                    EditorActions.noteKey(event);
                    if (EditorActions.handleKeyEvent(event)) {
                        return;
                    }
                    if (!editTimer.running) {
                        codeText.lastSavedCursorPos = codeText.cursorPosition; // where undoing the next edit puts the caret
                    }

                    if (event.key === Qt.Key_Escape) {
                        if (root.isMermaid && root.hasCode) {
                            flushTimer();
                            root.sourceVisible = false;
                            event.accepted = true;
                            return;
                        }
                        if (root.cppModel) {
                            root.cppModel.clearFocus();
                            root.cppModel.clearSelection();
                        }
                        codeText.focus = false;
                        event.accepted = true;
                        return;
                    }

                    if (event.matches(StandardKey.SelectAll)) {
                        if (codeText.text.length === 0 || codeText.selectedText.length === codeText.text.length) {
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

                    if (EditorActions.suggesting && !(event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier))
                            && (event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete || (event.text.length > 0 && event.text.charCodeAt(0) >= 32))) {
                        EditorActions.reviewPage?.suggestingHint(KI18n.i18nc("@info", "Suggesting mode: code is not changed, as there are no suggestions in code. Switch to Editing to change it."));
                        event.accepted = true;
                        return;
                    }

                    // Tab with lines selected indents them; Shift+Tab takes a step off the selected lines, or this one.
                    if (event.key === Qt.Key_Backtab || (event.key === Qt.Key_Tab && codeText.selectedText.length > 0)) {
                        codeText.indentLines(event.key === Qt.Key_Tab);
                        event.accepted = true;
                        return;
                    }

                    // Backspace in an empty code block: a line of text again.
                    if (event.key === Qt.Key_Backspace && codeText.length === 0 && !codeText.readOnly) {
                        flushTimer();
                        CommandManager.replaceWithParagraph(root.block);
                        event.accepted = true;
                        return;
                    }

                    if ((event.modifiers & Qt.ShiftModifier) && codeText.extendAcrossBlocks(event)) {
                        event.accepted = true;
                        return;
                    }

                    if (!(event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier)) && codeText.selectedText.length === 0) {
                        if (event.key === Qt.Key_Left && codeText.cursorPosition === 0) {
                            flushTimer();
                            CommandManager.moveToPreviousBlock(root.block, "", 1000000);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Right && codeText.cursorPosition === codeText.length) {
                            flushTimer();
                            CommandManager.moveToNextBlock(root.block, "", 0);
                            event.accepted = true;
                        }
                    }

                    if ((event.key === Qt.Key_Up || event.key === Qt.Key_Down) && !(event.modifiers & (Qt.ShiftModifier | Qt.AltModifier))) {
                        const up = event.key === Qt.Key_Up;
                        if (up ? EditorActions.onFirstLine(codeText) : EditorActions.onLastLine(codeText)) {
                            flushTimer();
                            EditorActions.leaveLine(root.block, codeText, up);
                            event.accepted = true;
                        }
                    }
                }

                onActiveFocusChanged: {
                    if (!activeFocus) {
                        if (root.cppModel && root.cppModel.focusedBlock() === root.block) {
                            let activeItem = codeText.Window.activeFocusItem;
                            let isFallback = !activeItem;
                            let p = root.parent;
                            while (p && !isFallback) {
                                if (activeItem === p) isFallback = true;
                                p = p.parent;
                            }

                            if (!isFallback) {
                                root.cppModel.setFocusedBlock(null, -1);
                            } else {
                                // (A function of the field: not called when it is gone by then.)
                                Qt.callLater(codeText.regainFocus);
                                return;
                            }
                        }
                        flushTimer();
                        if (root.isMermaid && root.hasCode) {
                            Qt.callLater(() => {
                                if (typeof root === "undefined" || !root) return; // (gone meanwhile)
                                if (!codeText.activeFocus && !languageTextField.activeFocus) {
                                    root.sourceVisible = false;
                                }
                            });
                        }
                    } else {
                        codeText.lastSavedCursorPos = codeText.cursorPosition;
                        if (root.cppModel) {
                            root.cppModel.setFocusedBlock(root.block, codeText.cursorPosition);
                        }
                    }
                }

                Connections {
                    target: root.cppModel

                    function onEditsFlushRequested() {
                        codeText.flushTimer();
                    }

                    function onFocusRequested(requestedBlock, cursorPosition) {
                        if (requestedBlock === root.block) {
                            if (root.showDiagram) {
                                root.sourceVisible = true;
                            }
                            if (cursorPosition >= 0) {
                                codeText.cursorPosition = Math.min(cursorPosition, codeText.length);
                            }
                            EditorActions.arrive(codeText);
                            codeText.forceActiveFocus();
                        } else {
                            if (root.isMermaid && root.hasCode) {
                                codeText.flushTimer();
                                root.sourceVisible = false;
                            }
                        }
                    }
                }

                Connections {
                    target: root

                    function onTextChanged() {
                        codeText.lastSavedText = root.text
                        if (codeText.text !== root.text) {
                            codeText.isProgrammaticUpdate = true;
                            codeText.text = root.text;
                            codeText.isProgrammaticUpdate = false;
                        }
                    }
                }

                Component.onCompleted: {
                    Qt.callLater(() => {
                        if (typeof root === "undefined" || !root) // (gone meanwhile)
                            return;

                        if (root.cppModel && root.block === root.cppModel.focusedBlock()) {
                            codeText.cursorPosition = Math.min(root.cppModel.focusedBlockCursorPos(), codeText.length);
                            codeText.forceActiveFocus();
                        }
                    })
                }
            }

            SyntaxHighlighter {
                textEdit: (root.language.length > 0
                           && (Repository.definitionForName(root.language).isValid ?? (Repository.definitionForName(root.language).section.length > 0)))
                          ? codeText
                          : null
                definition: root.language
            }


            MouseArea {
                anchors.fill: codeText
                enabled: !codeText.activeFocus
                cursorShape: Qt.IBeamCursor
                hoverEnabled: true

                onClicked: (mouse) => {
                    if (root.cppModel) {
                        let clickIndex = codeText.positionAt(mouse.x, mouse.y);
                        root.cppModel.requestFocus(root.block, clickIndex);
                    }
                }
            }
        }

        RowLayout {
            id: buttonRow

            anchors {
                right: parent.right
                top: parent.top
                rightMargin: Kirigami.Units.mediumSpacing
                topMargin: Kirigami.Units.mediumSpacing
            }

            KQuickControlsAddons.Clipboard { id: clipboard }

            TextField {
                id: languageTextField

                text: root.blockData.lang
                placeholderText: "</>"
                color: Kirigami.Theme.disabledTextColor
                horizontalAlignment: Text.AlignHCenter

                TextMetrics {
                    id: textMetrics
                    font: languageTextField.font
                    text: languageTextField.text.length > 0
                          ? languageTextField.text
                          : languageTextField.placeholderText
                }

                Layout.maximumWidth: textMetrics.width + leftPadding + rightPadding + Kirigami.Units.smallSpacing

                background: Rectangle {
                    color: Kirigami.Theme.backgroundColor
                    radius: Kirigami.Units.cornerRadius
                    opacity: languageTextField.hovered || languageTextField.activeFocus ? 0.5 : 0

                    Behavior on opacity {
                        NumberAnimation {
                            duration: Kirigami.Units.longDuration
                            easing.type: Easing.InOutQuart
                        }
                    }
                }

                onTextChanged: {
                    root.language = text
                    if (codeText.isProgrammaticUpdate) return;
                    if (languageTextField.activeFocus && languageTextField.text !== languageTextField.lastSavedLanguage) {
                        editTimer.restart();
                    }
                }
                onActiveFocusChanged: {
                    if (!activeFocus && root.isMermaid && root.hasCode) {
                        Qt.callLater(() => {
                            if (typeof root === "undefined" || !root) return; // (gone meanwhile)
                            if (!codeText.activeFocus && !languageTextField.activeFocus) {
                                root.sourceVisible = false;
                            }
                        });
                    }
                }
                property string lastSavedLanguage: root.blockData.lang
            }

            Button {
                icon.source: "edit-copy-symbolic"
                onClicked: {
                    clipboard.content = codeText.text
                    showPassiveNotification(i18n("Copied to clipboard!"))
                }
            }
        }
    }
}
