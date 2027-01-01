// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

pragma Singleton
import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.marknote // For CommandManager
import org.kde.ki18n
import org.kde.kquickcontrolsaddons as KQuickControlsAddons

Item {
    id: root

    KQuickControlsAddons.Clipboard {
        id: clipboard
    }

    /// The notebook's colour, for what is ticked, selected or dragged in its notes; the
    /// theme's in a notebook without one (it is transparent then, and so was all of that).
    readonly property color accent: NavigationController.notebookColor.length > 0 && Qt.color(NavigationController.notebookColor).a > 0 ? NavigationController.notebookColor : Kirigami.Theme.highlightColor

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

    /// The "/" or ":" menu, from when it starts to show (not when it is drawn in full: Enter may come before) until it closes.
    property var activePopup: null

    /// The rich editor page, for comments and suggested edits (docs/review.md).
    property var reviewPage: null
    // Edit › Cut/Copy/Paste and text blocks: the block being edited ends its
    // editing when a menu takes the focus, so the menu remembers where the
    // caret/selection was ({block, start, end}) and asks the block to take the
    // focus back and run the action (pendingClipboard: "cut", "copy", "paste").
    property var clipboardTarget: null
    property string pendingClipboard: ""
    /// Where the caret or selection was in the text when a menu opened over it (menuOpens), or null.
    property var menuTarget: null
    property var pendingRun: null
    function menuOpens(): void {
        const t = root.clipboardTarget;
        const model = CommandManager.model;
        root.menuTarget = t && model && !model.hasSelection && model.focusedBlock() === t.block ? t : null;
    }
    /// Runs something that works in the text being edited: at once with its keys, and from a menu (which took
    /// the focus from it) when the text has its focus and its selection again.
    function inText(run: var, focused: Item): void {
        const t = root.menuTarget;
        root.menuTarget = null;
        if (focused instanceof TextEdit || focused instanceof TextInput || !t || !CommandManager.isInNote(t.block)) {
            run();
            return;
        }
        root.clipboardTarget = t;
        root.pendingRun = run;
        root.pendingClipboard = "run";
        CommandManager.model.requestFocus(t.block, t.start);
    }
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

    /// A link to a block, as it was copied: {text, note (its path), slug, label}.
    property var copiedLink: null
    /// Copies a link to a block: a page link (docs/pages.md) as it is from the notebook's top folder. Pasted into a note, it is right there.
    function copyBlockLink(block): void {
        const slug = CommandManager.blockSlug(block);
        const heading = CommandManager.headingText(block);
        const name = NavigationController.noteName.replace(/\.md$/, "");
        const label = heading.length > 0 && heading !== name ? name + " › " + heading : name;
        const link = { note: NavigationController.absoluteNotePath, slug: slug, label: label, text: "" };
        link.text = root.linkFrom(link, NavigationController.notebookPath + "/x.md");
        clipboard.content = link.text;
        root.copiedLink = link;
        root.reviewPage?.notify(KI18n.i18nc("@info", "Link copied. Paste it into a note."));
    }
    function linkFrom(link: var, note: string): string {
        return PageLinkHelper.blockLink(note, link.note, link.label, link.slug);
    }
    /// What the copied link is in the open note; empty when the text is anything else.
    function pastedLink(text: string): string {
        return root.copiedLink !== null && text === root.copiedLink.text ? root.linkFrom(root.copiedLink, NavigationController.noteFullPath.toString()) : "";
    }
    /// The block to show once the note that is being opened is there (its slug).
    property string goTo: ""

    /// Opens the note a page link (docs/pages.md) in the open note points to.
    /// Returns false when there is no such note.
    function openPageLink(href: string): bool {
        const path = PageLinkHelper.resolve(href, NavigationController.noteFullPath.toString());
        if (path.length === 0 || !PageLinkHelper.exists(href, NavigationController.noteFullPath.toString())) {
            return false;
        }
        if (path === NavigationController.absoluteNotePath) {
            root.openBlockLink(href);
            return true;
        }
        root.goTo = root.slugIn(href);
        return root.openNoteAt(path);
    }
    /// What a link says after its "#".
    function slugIn(href: string): string {
        const at = href.indexOf("#");
        try {
            return at < 0 ? "" : decodeURIComponent(href.slice(at + 1));
        } catch (e) {
            return "";
        }
    }
    /// Shows the block of the open note a link leads to.
    function openBlockLink(href: string): void {
        root.goTo = root.slugIn(href);
        root.reviewPage?.goToLinkedBlock();
    }

    /// Opens the note at an absolute path, in its notebook. Returns false when it is in none.
    function openNoteAt(path: string): bool {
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
    /// A key pressed in a text field. Another one than Up or Down: the next of those starts from where the caret is then.
    function noteKey(event): void {
        if (event.key !== Qt.Key_Up && event.key !== Qt.Key_Down) {
            root.caretX = -1;
        }
        // What Backspace or Delete selected next to the text (a line, a table …) is for the next one of these, not for
        // one after something else was typed.
        const model = CommandManager.model;
        if (model?.hasSelection && ![Qt.Key_Backspace, Qt.Key_Delete, Qt.Key_Shift, Qt.Key_Control, Qt.Key_Meta, Qt.Key_Alt, Qt.Key_AltGr].includes(event.key)
                && !event.matches(StandardKey.Copy) && !event.matches(StandardKey.Cut)) {
            model.clearSelection();
        }
    }

    function handleKeyEvent(event): bool {
        if (!activePopup) {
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
