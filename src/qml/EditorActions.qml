// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

pragma Singleton
import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.marknote // For CommandManager
import org.kde.kquickcontrolsaddons as KQuickControlsAddons

Item {
    id: root

    KQuickControlsAddons.Clipboard {
        id: clipboard
    }

    /// The notebook's colour, for what is ticked, selected or dragged in its notes; the
    /// theme's in a notebook without one (it is transparent then, and so was all of that).
    readonly property color accent: Qt.color(NavigationController.notebookColor).a > 0 ? NavigationController.notebookColor : Kirigami.Theme.highlightColor

    /// The note's text font as shown (View › Zoom) and the height of a line of
    /// it, measured once for every bullet and checkbox lined up with it.
    readonly property alias textFont: textMetrics.font
    readonly property alias textLineHeight: textMetrics.height
    FontMetrics {
        id: textMetrics
        font.family: Config.editorFont.family
        font.pointSize: Math.max(4, Math.round(Config.editorFont.pointSize * Config.editorZoom / 100))
    }
    /// The lines of a paragraph are 1.5 times its text size high, as in the web app (and in
    /// Notion): this many percent of what the font asks for.
    readonly property int lineSpacing: Math.max(100, Math.round(150 * textInfo.pixelSize / textMetrics.height))
    FontInfo {
        id: textInfo
        font: textMetrics.font
    }
    /// The room above and under the text of a list item: its lines have most of it already.
    readonly property int itemPadding: Math.round(Kirigami.Units.smallSpacing * 0.25)

    property Kirigami.Action deleteBlockAction: Kirigami.Action {
        text: i18n("Delete")
        icon.name: "edit-delete"
        enabled: CommandManager.model !== null && CommandManager.model.hasSelection
        
        onTriggered: {
            if (CommandManager.model && CommandManager.model.hasSelection) {
                if (root.suggesting) {
                    // Whole blocks cannot be suggested for deletion: say so rather than delete them.
                    if (root.reviewPage) {
                        root.reviewPage.suggestingHint("");
                    }
                    return;
                }
                var blocks = CommandManager.model.selectedBlocks();
                CommandManager.deleteBlocks(blocks);
            }
        }
    }

    property Kirigami.Action undoAction: Kirigami.Action {
        text: i18n("Undo")
        icon.name: "edit-undo"
        enabled: CommandManager.canUndo
        onTriggered: CommandManager.undo()
    }

    property Kirigami.Action redoAction: Kirigami.Action {
        text: i18n("Redo")
        icon.name: "edit-redo"
        enabled: CommandManager.canRedo
        onTriggered: CommandManager.redo()
    }

    property Kirigami.Action copyAction: Kirigami.Action {
        text: i18n("Copy")
        icon.name: "edit-copy"
        enabled: CommandManager.model !== null && CommandManager.model.hasSelection
        
        onTriggered: {
            if (CommandManager.model && CommandManager.model.hasSelection) {
                var blocks = CommandManager.model.selectedBlocks();
                clipboard.content = CommandManager.copyBlocks(blocks);
            }
        }
    }

    property var activePopup: null

    /// The rich editor page, for comments and suggested edits (docs/review.md).
    property var reviewPage: null
    // Edit › Cut/Copy/Paste and text blocks: the block being edited ends its
    // editing when a menu takes the focus, so the menu remembers where the
    // caret/selection was ({block, start, end}) and asks the block to take the
    // focus back and run the action (pendingClipboard: "cut", "copy", "paste").
    property var clipboardTarget: null
    property string pendingClipboard: ""
    // The misspelled word right-clicked in a text block ({block, start, end,
    // word, suggestions}) and the correction chosen (pendingClipboard "spell").
    property var spellTarget: null
    property string pendingSpelling: ""
    /// The editor's mode, like Google Docs: "editing" (the default on every
    /// launch), "suggesting" (docs/review.md: edits in text blocks become
    /// suggestions) or "viewing" (read-only; comments can still be added).
    property string mode: "editing"
    readonly property bool suggesting: mode === "suggesting"
    readonly property bool viewing: mode === "viewing"
    // (From the mode itself: "viewing" may not have followed yet.)
    onModeChanged: CommandManager.readOnly = root.mode === "viewing"
    // While a list item's handle is dragged sideways: levels to indent (+) or outdent (−) it by on drop.
    property int dragLevelDelta: 0
    // Set while a press starts dragging the selected rows (the selection stays).
    property bool keepSelection: false
    // A note to publish as a Google Doc once it is open (from the note list's menu): its path.
    property string pendingGoogleShare: ""
    /// Starts a comment ("comment") or a suggested edit ("suggest") on the last selection.
    function startReview(kind: string): void {
        if (reviewPage) {
            reviewPage.startReview(kind);
        }
    }

    /// Opens the note a page link (docs/pages.md) in the open note points to.
    /// Returns false when there is no such note.
    function openPageLink(href: string): bool {
        const path = PageLinkHelper.resolve(href, NavigationController.noteFullPath.toString());
        if (path.length === 0 || !PageLinkHelper.exists(href, NavigationController.noteFullPath.toString())) {
            return false;
        }
        let notebook = NavigationController.notebookPath;
        if (notebook.endsWith("/")) notebook = notebook.slice(0, -1);
        if (!path.startsWith(notebook + "/")) {
            // Another notebook: the top folder of the storage it is in.
            let storage = Config.storage.toString().replace(/^file:\/\//, "");
            if (storage.endsWith("/")) storage = storage.slice(0, -1);
            if (!path.startsWith(storage + "/")) {
                return false;
            }
            const rest = path.substring(storage.length + 1);
            notebook = storage + "/" + rest.substring(0, rest.indexOf("/"));
            NavigationController.notebookPath = notebook;
        }
        NavigationController.notePath = path.substring(notebook.length + 1);
        return true;
    }

    /// Whether @p text has inline Markdown to render (else a plain text field shows it as well).
    function hasMarkup(text: string): bool {
        return /[\[*_`~<&\\]/.test(text);
    }

    /// The BlockView a block is in.
    function viewOf(item: Item): Item {
        let at = item;
        while (at && !at.extendBlockSelection) {
            at = at.parent;
        }
        return at;
    }

    // Up and Down from block to block: the caret goes to the line right above or
    // below, and stays in its place across the page, also past shorter lines.
    property real caretX: -1 ///< that place, in the window, while only Up and Down are pressed
    property var arriving: null ///< set while the caret moves: { x, fromBelow }

    function onFirstLine(field: Item): bool {
        return field.cursorRectangle.y <= field.positionToRectangle(0).y + 1;
    }
    function onLastLine(field: Item): bool {
        return field.cursorRectangle.y >= field.positionToRectangle(field.length).y - 1;
    }
    /// From @p field's first line up to the block above, or from its last line down to the one below.
    function leaveLine(block, field: Item, up: bool): void {
        const x = root.caretX >= 0 ? root.caretX : field.mapToItem(null, field.cursorRectangle.x, 0).x;
        root.caretX = x;
        root.arriving = { x: x, fromBelow: up };
        if (up) {
            CommandManager.moveToPreviousBlock(block, field.text, field.cursorPosition);
        } else {
            CommandManager.moveToNextBlock(block, field.text, field.cursorPosition);
        }
        root.arriving = null;
    }
    /// The focus came to @p field: places its caret when it came with Up or Down.
    function arrive(field: Item): void {
        if (!root.arriving) {
            root.caretX = -1;
            return;
        }
        const line = field.positionToRectangle(root.arriving.fromBelow ? field.length : 0);
        const x = field.mapFromItem(null, root.arriving.x, 0).x;
        field.cursorPosition = field.positionAt(x, line.y + line.height / 2);
    }
    /// Another key than Up or Down: the next of those starts from where the caret is then.
    function noteKey(event): void {
        if (event.key !== Qt.Key_Up && event.key !== Qt.Key_Down) {
            root.caretX = -1;
        }
    }

    function handleKeyEvent(event): bool {
        if (!activePopup || !activePopup.opened) {
            return false;
        }

        if (event.key === Qt.Key_Up) {
            if (activePopup.moveSelectionUp) {
                activePopup.moveSelectionUp();
            }
            event.accepted = true;
            return true;
        } else if (event.key === Qt.Key_Down) {
            if (activePopup.moveSelectionDown) {
                activePopup.moveSelectionDown();
            }
            event.accepted = true;
            return true;
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Tab) {
            if (activePopup.selectCurrent) {
                activePopup.selectCurrent();
            }
            event.accepted = true;
            return true;
        } else if (event.key === Qt.Key_Escape) {
            activePopup.close();
            event.accepted = true;
            return true;
        }

        return false;
    }
}
