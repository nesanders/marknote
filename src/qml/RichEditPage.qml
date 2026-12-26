// SPDX-FileCopyrightText: 2023 Mathis Brüchert <mbb@kaidan.im>
// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

pragma ComponentBehavior: Bound

import QtQuick
import QtCore
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import QtQuick.Dialogs
import "components"

import org.kde.kirigami as Kirigami
import org.kde.marknote
import org.kde.ki18n
import org.kde.kirigamiaddons.components as Components

EditPage {
    id: root
    Kirigami.Theme.highlightColor: EditorActions.accent
    canFitToolbar: width >= toolBar.width + Kirigami.Units.largeSpacing * 2

    mobileToolBarHidden: mobileToolBarContainer.hidden || EditorActions.viewing
    mobileToolBarHeight: mobileToolBarContainer.height

    supportsToc: true
    isTocOpened: tocDrawer.opened
    tocDrawer: tocDrawer

    objectName: "RichEditPage"

    contentComponent: BlockView {
        id: blockView
        anchors.fill: parent
        richDocumentHandler: richdochandler
        tocPinned: tocDrawer.pinned
        docLink: googleDocLink
        // (In a narrow window the toolbar is as wide as the page, and higher.)
        covered: EditorActions.viewing ? 0 : root.canFitToolbar ? Kirigami.Units.gridUnit * 3 : mobileToolBar.height
    }

    // The note's Google Docs link (docs/gdocs.md): live sync while it is open.
    GoogleDocLink {
        id: googleDocLink
        model: richdochandler.treeModel
        commandManager: CommandManager
        notePath: root.noteFullPath
        title: root.noteName
        active: !root.noteLocked && root.noteFullPath.toString().length > 0
        // Just published: its link, and how to share it.
        onPublished: (url) => applicationWindow().openGoogleDocShare(url)
    }
    readonly property alias googleDocLink: googleDocLink

    // "Share as Google Doc…" from the note list: publish once this note has loaded.
    function takeGoogleShare(): void {
        const want = EditorActions.pendingGoogleShare;
        if (!want) return;
        if (root.noteFullPath.toString() !== notesSearchModel.urlOf(want).toString()) return;
        EditorActions.pendingGoogleShare = "";
        if (!Config.showReview) {
            Config.showReview = true;
            Config.save();
        }
        googleDocLink.publishWhenLoaded();
    }
    onNoteFullPathChanged: Qt.callLater(root.takeGoogleShare)
    Connections {
        target: EditorActions
        function onPendingGoogleShareChanged() { Qt.callLater(root.takeGoogleShare) }
    }

    replacesInPlace: !EditorActions.viewing
    document: RichDocumentHandler {
        id: richdochandler
        commandManager: CommandManager

        onError: message => {
            console.error("Error message from document handler", message);
        }


        Component.onCompleted: {
            CommandManager.setModel(richdochandler.treeModel);
        }

        onTreeModelChanged: {
            CommandManager.setModel(richdochandler.treeModel);
        }

        // Find › Replace in a text block, as the editor's mode wants: a
        // suggestion while suggesting, else a direct edit that never cuts
        // review marker syntax (Review::directEdit). One undo step each.
        onReplaceRequested: (block, md, ranges, text) => {
            if (EditorActions.viewing || !block) {
                return;
            }
            const m = richdochandler.treeModel;
            let out = md;
            // Last first: the earlier ranges keep their offsets.
            for (let i = ranges.length - 2; i >= 0; i -= 2) {
                if (EditorActions.suggesting) {
                    const r = ReviewHelper.suggestInBlock(out, m.reviewData(), ranges[i], ranges[i + 1], text, false);
                    if (r.ok) {
                        out = r.text;
                        if (r.newId.length > 0) {
                            m.addPendingSuggestion(r.newId, r.author, r.time);
                        }
                    }
                } else {
                    out = ReviewHelper.replaceVisible(out, ranges[i], ranges[i + 1], text).text;
                }
            }
            if (out !== md) {
                CommandManager.parseBlock(block, out); // one undo step, the block shown anew
            }
        }
    }

    // Comments and suggested edits (docs/review.md): the review panel lives
    // in the block view; its actions start here.
    onVisibleChanged: if (visible) EditorActions.reviewPage = root
    Component.onCompleted: if (visible) EditorActions.reviewPage = root
    readonly property var reviewPanel: root.mainContentItem ? root.mainContentItem.reviewPanel : null

    function suggestingHint(text: string): void {
        applicationWindow().showPassiveNotification(text || KI18n.i18nc("@info", "Suggesting mode: whole blocks are not deleted. Select their text and press Delete to suggest deleting it."));
    }

    function startReview(kind: string): void {
        const m = richdochandler.treeModel;
        if (!m || root.noteLocked) {
            return;
        }
        m.flushReviewSelection();
        const sel = m.reviewSelection;
        if (!sel || !sel.valid || sel.from === sel.to) {
            applicationWindow().showPassiveNotification(kind === "comment"
                ? KI18n.i18nc("@info", "Select the text you want to comment on, then choose Comment.")
                : KI18n.i18nc("@info", "Select the text you want to change, then choose Suggest Edit."));
            return;
        }
        if (root.width <= Kirigami.Units.gridUnit * 30) {
            // The Comments panel (where you type) needs a wider window.
            applicationWindow().showPassiveNotification(KI18n.i18nc("@info", "Make the window wider to show the Comments panel."));
        }
        if (!Config.showReview) {
            Config.showReview = true;
            Config.save();
        }
        Qt.callLater(() => {
            if (root.reviewPanel) {
                root.reviewPanel.compose(kind, sel.quote);
            }
        });
    }

    Connections {
        target: CommandManager
        function onCanUndoChanged() {
            root.edited();
        }
        // Every edit, not only the first one, schedules a save.
        function onContentChanged() {
            root.edited();
        }
        function onInternalLinkActivated(noteName) {
            root.openNoteByName(noteName);
        }
    }
    // Component.onCompleted: {
    //     applicationWindow().contextDrawer = tocDrawer
    // }
    Component.onDestruction: {
        if (EditorActions.reviewPage === root) {
            EditorActions.reviewPage = null;
        }
        if (!root.saved) {
            root.leaveNote();
        }
    }

    // For opening a note by its name, and for new sub-pages: read when that
    // happens (their paths are set then), not kept up with the disk all the time.
    NoteBooksModel {
        id: allNotebooksModel
    }

    NotesModel {
        id: notesSearchModel
        path: ""
    }

    function normalizeNoteName(name: string): string {
        if (!name) {
            return "";
        }
        let normalized = name;
        if (normalized.endsWith(".md")) {
            normalized = normalized.slice(0, -3);
        }
        return normalized.trim();
    }

    function ensureNotebookPath(): string {
        if (NavigationController.notebookPath.length > 0) {
            return NavigationController.notebookPath;
        }
        allNotebooksModel.storagePath = Config.storage;
        if (allNotebooksModel.rowCount() === 0) {
            return "";
        }
        const firstIndex = allNotebooksModel.index(0, 0);
        return allNotebooksModel.data(firstIndex, NoteBooksModel.Path);
    }

    function findNoteNotebookPath(noteName: string): string {
        const normalized = normalizeNoteName(noteName);
        if (!normalized) {
            return "";
        }
        allNotebooksModel.storagePath = Config.storage;
        const total = allNotebooksModel.rowCount();
        for (let i = 0; i < total; i++) {
            const idx = allNotebooksModel.index(i, 0);
            const notebookPath = allNotebooksModel.data(idx, NoteBooksModel.Path);
            if (!notebookPath) {
                continue;
            }
            if (notesSearchModel.existsIn(notesSearchModel.urlOf(notebookPath), normalized, false)) {
                return notebookPath;
            }
        }
        return "";
    }

    function openNoteByName(name: string): void {
        const normalized = normalizeNoteName(name);
        if (!normalized) {
            return;
        }

        const foundNotebookPath = findNoteNotebookPath(normalized);
        if (foundNotebookPath.length > 0) {
            if (NavigationController.notebookPath !== foundNotebookPath) {
                NavigationController.notebookPath = foundNotebookPath;
            }
            NavigationController.notePath = normalized + ".md";
            return;
        }

        const targetNotebookPath = ensureNotebookPath();
        if (!targetNotebookPath.length) {
            return;
        }
        if (NavigationController.notebookPath !== targetNotebookPath) {
            NavigationController.notebookPath = targetNotebookPath;
        }
        if (!notesSearchModel.existsIn(notesSearchModel.urlOf(targetNotebookPath), normalized, false)) {
            notesSearchModel.path = targetNotebookPath;
            notesSearchModel.addNote(normalized);
        }
        NavigationController.notePath = normalized + ".md";
    }

    property var insertTargetBlock: null
    property int insertTargetCursorPos: -1
    property int insertTargetSelectionStart: -1
    property int insertTargetSelectionEnd: -1
    property string insertTargetSelectedText: ""

    function saveInsertTarget() {
        insertTargetBlock = richdochandler.treeModel ? richdochandler.treeModel.focusedBlock() : null;
        if (activeTextArea) {
            insertTargetCursorPos = activeTextArea.cursorPosition;
            insertTargetSelectionStart = activeTextArea.selectionStart;
            insertTargetSelectionEnd = activeTextArea.selectionEnd;
            insertTargetSelectedText = activeTextArea.selectedText;
        } else {
            insertTargetCursorPos = -1;
            insertTargetSelectionStart = -1;
            insertTargetSelectionEnd = -1;
            insertTargetSelectedText = "";
        }
    }

    function restoreInsertTargetAndInsert(markdownText) {
        if (insertTargetBlock && richdochandler.treeModel) {
            richdochandler.treeModel.requestFocus(insertTargetBlock, insertTargetCursorPos);
            Qt.callLater(() => {
                if (activeTextArea) {
                    if (insertTargetSelectionStart !== insertTargetSelectionEnd) {
                        activeTextArea.remove(insertTargetSelectionStart, insertTargetSelectionEnd);
                    }
                    activeTextArea.insert(activeTextArea.cursorPosition, markdownText);
                }
            });
        }
    }

    LinkDialog {
        id: linkDialog
        implicitWidth: Kirigami.Units.gridUnit * 20

        parent: root.overlay
        onAccepted: {
            let markdownLink = `[${linkText}](${linkUrl})`;
            restoreInsertTargetAndInsert(markdownLink);
        }
    }

    // Insert note link and "/page" (docs/pages.md): a relative link to a
    // note, or to a new sub-page of this one.
    NoteLinkDialog {
        id: noteLinkDialog
        parent: root.overlay
        notePath: root.noteFullPath.toString()
        notebookPath: NavigationController.notebookPath
        /// The "/page" line was empty: the link becomes that paragraph.
        property bool replaceTarget: false
        /// The selected text, as the link's text (else the note's title).
        property string linkText: ""
        /// Where the target block is (its parent and row), as it is replaced when parsed.
        property var targetParent: null
        property int targetRow: -1
        onNotePicked: (path) => root.insertPageLink(path)
        onCreateRequested: (title) => root.createSubPageAndLink(title)
    }

    function openPageLinkDialog(replaceTarget: bool, linkText: string): void {
        noteLinkDialog.replaceTarget = replaceTarget;
        noteLinkDialog.linkText = linkText;
        const block = root.insertTargetBlock;
        noteLinkDialog.targetParent = block ? block.parent : null;
        noteLinkDialog.targetRow = block && block.parent ? block.parent.children.indexOf(block) : -1;
        noteLinkDialog.open();
    }

    // "/action" (docs/todo.md, "Actions"): capture a task into the Inbox or any to-do list,
    // and put a card for it in this note.
    ActionDialog {
        id: actionDialog
        parent: root.overlay
        model: richdochandler.treeModel
        notePath: NavigationController.absoluteNotePath
        notebookPath: NavigationController.notebookPath
        /// The "/action" line was empty: the card becomes that paragraph.
        property bool replaceTarget: false
        /// Where the target block is (its parent and row), as it is replaced when parsed.
        property var targetParent: null
        property int targetRow: -1
        onCaptured: (text, due, destination) => root.captureAction(text, due, destination)
    }

    function openActionDialog(replaceTarget: bool): void {
        actionDialog.replaceTarget = replaceTarget;
        const block = root.insertTargetBlock;
        actionDialog.targetParent = block ? block.parent : null;
        actionDialog.targetRow = block && block.parent ? block.parent.children.indexOf(block) : -1;
        actionDialog.open();
    }

    function captureAction(text: string, due: string, destination: var): void {
        if (actionDialog.targetParent && actionDialog.targetRow >= 0) {
            const again = actionDialog.targetParent.children[actionDialog.targetRow];
            if (again) {
                root.insertTargetBlock = again;
            }
        }
        const target = root.insertTargetBlock ?? CommandManager.insertionTarget();
        if (!target) {
            return;
        }
        // The row goes into its list first; the card only when that worked. In this note: one undo step.
        CommandManager.beginMacro(i18nc("@action undo", "Add Action"));
        const r = ActionHelper.capture(richdochandler.treeModel, CommandManager, NavigationController.absoluteNotePath, NavigationController.notebookPath, text, due, destination);
        if (r.ok) {
            if (actionDialog.replaceTarget) {
                CommandManager.replaceBlock(target, r.markdown);
            } else {
                CommandManager.insertBlockBelow(target, r.markdown);
            }
        }
        CommandManager.endMacro();
        if (!r.ok) {
            applicationWindow().showPassiveNotification(r.error, "long");
        }
    }

    function insertPageLink(path: string): void {
        // The block left editing when the dialog opened, and was parsed anew
        // (a new item in the same place): find it again.
        if (noteLinkDialog.targetParent && noteLinkDialog.targetRow >= 0) {
            const again = noteLinkDialog.targetParent.children[noteLinkDialog.targetRow];
            if (again) {
                root.insertTargetBlock = again;
            }
        }
        let md = PageLinkHelper.markdownLink(root.noteFullPath.toString(), path);
        const text = noteLinkDialog.linkText.replace(/[\[\]\n]/g, "").trim();
        if (text.length > 0) {
            md = "[" + text + md.substring(md.indexOf("]("));
        }
        if (noteLinkDialog.replaceTarget && root.insertTargetBlock) {
            CommandManager.replaceBlock(root.insertTargetBlock, md); // one undo step
        } else {
            root.restoreInsertTargetAndInsert(md);
        }
    }

    function createSubPageAndLink(title: string): void {
        // This note is saved first, so it and its new sub-pages folder agree.
        root.saveNow();
        if (notesSearchModel.path !== NavigationController.notebookPath) {
            notesSearchModel.path = NavigationController.notebookPath;
        }
        const folder = notesSearchModel.subPagesFolder(root.noteFullPath, false);
        let name = title.replace(/[\/\\]/g, "-").replace(/^\.+/, "").trim();
        name = notesSearchModel.freeNoteName(folder, name);
        const created = notesSearchModel.addSubPage(root.noteFullPath, name);
        if (created.length > 0) {
            root.insertPageLink(created);
        }
    }

    FileDialog {
        id: imageDialog

        title: KI18n.i18nc("@title:window", "Select an image")
        currentFolder: StandardPaths.writableLocation(StandardPaths.PicturesLocation)
        fileMode: FileDialog.OpenFile
        nameFilters: [KI18n.i18n("Image files (*.jpg *.jpeg *.jxl *.png *.svg *.webp)"), KI18n.i18n("All files (*)")]

        onAccepted: {
            if (selectedFile.toString().length > 0) {
                // Relative to the note; images from outside the notebook are copied next to it.
                const link = NoteMetadata.imageLink(root.noteFullPath, selectedFile, NavigationController.notebookPath);
                if (link.length > 0) {
                    restoreInsertTargetAndInsert(`![](${link})`);
                }
            }
        }
    }

    // Insert › File… and "/" › File… (docs/attachments.md): the file is copied
    // next to the note and linked from a new block below `attachTarget`.
    property var attachTarget: null
    property bool attachReplacesTarget: false

    function startAttach(block, replaceTarget: bool): void {
        root.attachTarget = block;
        root.attachReplacesTarget = replaceTarget;
        if (Vaults.isEncrypted(root.noteFullPath.toString())) {
            attachEncryptedDialog.open();
        } else {
            attachDialog.open();
        }
    }

    function finishAttach(file): void {
        const target = root.attachTarget;
        const replace = root.attachReplacesTarget;
        root.attachTarget = null;
        root.attachReplacesTarget = false;
        if (!target || file.toString().length === 0) {
            return;
        }
        const md = AttachmentHelper.attach(root.noteFullPath, file);
        if (md.length === 0) {
            return;
        }
        // Replacing the empty paragraph (or empty attachment block) is one undo step.
        if (replace) {
            CommandManager.replaceBlock(target, md);
        } else {
            CommandManager.insertBlockBelow(target, md);
        }
    }

    Components.MessageDialog {
        id: attachEncryptedDialog
        parent: root.overlay
        dialogType: Components.MessageDialog.Warning
        title: KI18n.i18nc("@title:window", "Attach File")
        subtitle: KI18n.i18n("Attachments are not encrypted. Attach anyway?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: {
            close();
            if (root.pendingDrop) {
                const drop = root.pendingDrop;
                root.pendingDrop = null;
                root.finishDrop(drop.block, drop.urls, drop.replace);
                return;
            }
            attachDialog.open();
        }
        onRejected: {
            close();
            root.pendingDrop = null;
            root.attachTarget = null;
        }
    }

    FileDialog {
        id: attachDialog

        title: KI18n.i18nc("@title:window", "Attach a File")
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        fileMode: FileDialog.OpenFile
        onAccepted: root.finishAttach(selectedFile)
        onRejected: root.attachTarget = null
    }

    // Files dropped on the note (or on an empty attachment block): images go
    // in as images, other files as attachments, one block each, one undo step.
    property var pendingDrop: null // {block, urls, replace} while the encrypted-notebook question is open

    function dropFiles(block, urls, replace: bool): void {
        if (Vaults.isEncrypted(root.noteFullPath.toString())) {
            root.pendingDrop = { block: block, urls: urls, replace: replace };
            attachEncryptedDialog.open();
            return;
        }
        root.finishDrop(block, urls, replace);
    }

    function finishDrop(block, urls, replace: bool): void {
        let parts = [];
        for (const url of urls) {
            const md = AttachmentHelper.attachDropped(root.noteFullPath, url);
            if (md.length > 0) {
                parts.push(md);
            }
        }
        if (!block || parts.length === 0) {
            return;
        }
        const markdown = parts.join("\n\n");
        if (replace) {
            CommandManager.replaceBlock(block, markdown);
        } else {
            CommandManager.insertBlockBelow(block, markdown);
        }
    }

    Connections {
        target: AttachmentHelper
        function onFileRequested(block): void {
            root.startAttach(block, true);
        }
        function onFilesDropped(block, urls, replace: bool): void {
            root.dropFiles(block, urls, replace);
        }
        function onStatusMessage(message: string): void {
            const window = root.Window.window;
            if (window && window.showPassiveNotification) {
                window.showPassiveNotification(message);
            }
        }
    }

    TableDialog {
        id: tableDialog
        implicitWidth: Kirigami.Units.gridUnit * 20

        parent: root.overlay
        onAccepted: {
            let tableMd = "\n";
            for (let r = 0; r < rows + 2; r++) {
                tableMd += "|";
                for (let c = 0; c < cols; c++) {
                    if (r === 1) tableMd += "---|";
                    else tableMd += "   |";
                }
                tableMd += "\n";
            }
            restoreInsertTargetAndInsert(tableMd);
        }
    }

    SketchDialog {
        id: sketchDialog
        notePath: root.noteFullPath

        onSaved: imagePath => {
            if (imagePath.toString().length > 0) {
                // Saved next to the note: link it relatively.
                const link = NoteMetadata.imageLink(root.noteFullPath, notesSearchModel.urlOf(imagePath), NavigationController.notebookPath);
                if (link.length > 0) {
                    restoreInsertTargetAndInsert(`![](${link})`);
                }
            }
        }
    }

    TocDrawer {
        id: tocDrawer

        treeModel: root.document.treeModel
        blockView: root.mainContentItem ? root.mainContentItem.listView : null

        topMargin: ((root.pageStack && root.pageStack.globalToolBar) ?
                        root.pageStack.globalToolBar.height :
                        (root.ApplicationWindow.window && root.ApplicationWindow.window.header ?
                             root.ApplicationWindow.window.header.height : 0)) + root.searchBar.Layout.preferredHeight
        y: topMargin
        bottomMargin: Kirigami.Units.gridUnit
        onAboutToShow: {
            miniTocItem.anchors.rightMargin = Kirigami.Units.gridUnit * 3
            miniTocItem.opacity = 0

        }
        onAboutToHide: {
            miniTocItem.anchors.rightMargin = Kirigami.Units.gridUnit * 1.5
            miniTocItem.opacity = 1

        }

    }

    Item {
        id: miniTocItem
        parent: root.overlay
        // The comments panel takes that side.
        visible: !(root.reviewPanel && root.reviewPanel.visible)

        anchors.right: parent.right
        anchors.top: parent.top
        anchors.rightMargin: Kirigami.Units.gridUnit * 1.5
        anchors.topMargin: Kirigami.Units.gridUnit * 3 + root.searchBar.Layout.preferredHeight

        height: miniTocListView.contentHeight
        width: Kirigami.Units.gridUnit *3

        Behavior on anchors.rightMargin {
            NumberAnimation {
                duration: Kirigami.Units.longDuration
                easing.type: Easing.InOutQuad
            }
        }
        Behavior on opacity {
            NumberAnimation {
                duration: Kirigami.Units.longDuration
                easing.type: Easing.InOutQuad
            }
        }

        HoverHandler {
            enabled: true
            onHoveredChanged: {
                if (hovered) {
                    tocDrawer.open()
                }
            }
        }

        ListView {
            id: miniTocListView
            interactive: false
            anchors.fill: parent
            model: TocModel {
                id: tocModel
                treeModel: root.document.treeModel
            }


            onCountChanged: {
                if (count > 0 && root.blockView) {
                    let activeIndex = tocModel.headingIndexAtBlock(root.blockView.currentIndex)
                    currentIndex = activeIndex !== -1 ? activeIndex : 0
                }
            }

            onCurrentIndexChanged: {
                positionViewAtIndex(currentIndex, ListView.Contain)
            }

            delegate: Item{
                id: miniTocDelegate
                required property string title
                required property int level
                required property int index
                required property int blockIndex
                width: Kirigami.Units.gridUnit *3
                height: Kirigami.Units.mediumSpacing * 2


                Rectangle {
                    id: tocDelegate
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: parent.right
                    color: index === tocModel.headingIndexAtBlock(tocDrawer.blockView.currentIndex) ? Kirigami.Theme.textColor : Kirigami.Theme.disabledTextColor
                    width:  Kirigami.Units.gridUnit *1.5 - ((miniTocDelegate.level - 1) *  Kirigami.Units.smallSpacing)
                    height: Kirigami.Units.smallSpacing / 2

                    radius: 50
                // highlighted: ListView.isCurrentItem
                }
            }


            Connections {
                target: tocDrawer.blockView
                function onCurrentIndexChanged() {
                    if (!tocDrawer.blockView) return;
                    let activeIndex = tocModel.headingIndexAtBlock(tocDrawer.blockView.currentIndex);
                    if (activeIndex !== -1 && activeIndex !== miniTocListView.currentIndex) {
                        miniTocListView.currentIndex = activeIndex
                    }
                }
            }
        }
    }

    // ":" emoji shortcodes (docs/pages.md): what is offered for the text before the caret.
    property int emojiStart: -1
    property int emojiTextLength: -1

    /// Whether ":" may offer emoji in the block being edited (not in code).
    function emojiAllowed(): bool {
        const focused = CommandManager.model ? CommandManager.model.focusedBlock() : null;
        return !!root.activeTextArea && !!focused && focused.type !== MDOptions.ElementType.Code && !EditorActions.viewing;
    }

    function checkForEmoji(): void {
        const area = root.activeTextArea;
        if (!root.emojiAllowed()) {
            emojierPopup.close();
            return;
        }
        const t = EmojiHelper.trigger(area.text, area.cursorPosition);
        const matches = t.start >= 0 ? EmojiHelper.match(t.query) : [];
        if (matches.length === 0) {
            emojierPopup.close();
            return;
        }
        root.emojiStart = t.start;
        emojierPopup.matches = matches;
        if (!emojierPopup.opened) {
            emojierPopup.open();
        }
    }

    /// A whole ":shortcode:" just typed becomes its emoji.
    function completeEmoji(area, length: int): void {
        if (area !== root.activeTextArea || !root.emojiAllowed() || area.length !== length) {
            return;
        }
        const grew = root.emojiTextLength >= 0 && length > root.emojiTextLength;
        root.emojiTextLength = length;
        if (!grew) {
            return;
        }
        const c = EmojiHelper.completed(area.text, area.cursorPosition);
        if (c.start >= 0) {
            // Not from inside the text area's own signal: just after it.
            const code = area.text.substring(c.start, area.cursorPosition);
            const end = area.cursorPosition;
            EmojiHelper.soon(() => {
                if (area === root.activeTextArea && area.text.substring(c.start, end) === code) {
                    root.replaceForEmoji(area, c.start, end, c.emoji);
                }
            });
        }
    }

    function replaceForEmoji(area, from: int, to: int, emoji: string): void {
        emojierPopup.close();
        const caret = area.cursorPosition;
        if (typeof area.replaceRange === "function") {
            area.replaceRange(from, to, emoji); // as the editor's mode wants (suggesting…)
        } else {
            area.remove(from, to);
            area.insert(from, emoji);
            area.cursorPosition = from + emoji.length;
        }
        if (caret > to) {
            area.cursorPosition = caret - (to - from) + emoji.length; // typed on meanwhile
        }
        root.emojiTextLength = area.length;
    }
    onActiveTextAreaChanged: root.emojiTextLength = root.activeTextArea ? root.activeTextArea.length : -1

    EmojierPopup {
        id: emojierPopup
        parent: root.Overlay.overlay

        x: {
            if (!root.activeTextArea || !parent) return 0;

            let cursorRect = root.activeTextArea.positionToRectangle(root.activeTextArea.cursorPosition);
            let mappedPos = root.activeTextArea.mapToItem(parent, cursorRect.x, cursorRect.y);

            let targetX = mappedPos.x + 5;

            let minX = 0;
            let maxX = parent.width - width;

            return Math.max(minX, Math.min(targetX, maxX));
        }

        y: {
            if (!root.activeTextArea || !parent) return 0;

            let cursorRect = root.activeTextArea.positionToRectangle(root.activeTextArea.cursorPosition);
            let mappedPos = root.activeTextArea.mapToItem(parent, cursorRect.x, cursorRect.y);

            let targetY = mappedPos.y + Config.editorFont.pixelSize * 2;

            let minY = 0;
            let maxY = parent.height - height;

            if (targetY > maxY) {
                let aboveY = mappedPos.y;
                return Math.max(minY, aboveY - height - Config.editorFont.pixelSize);
            }

            return Math.max(minY, Math.min(targetY, maxY));
        }

        onOpened: {
            EditorActions.activePopup = emojierPopup;
        }

        onClosed: {
            if (EditorActions.activePopup === emojierPopup) {
                EditorActions.activePopup = null;
            }
        }

        onEmojiSelected: (emoji) => {
            const area = root.activeTextArea;
            if (!area || root.emojiStart < 0) {
                emojierPopup.close();
                return;
            }
            root.replaceForEmoji(area, root.emojiStart, area.cursorPosition, emoji);
            root.emojiStart = -1;
        }
    }

    SlashMenuPopup {
        id: slashPopup
        parent: root.Overlay.overlay

        x: {
            if (!root.activeTextArea || !parent) return 0;

            let cursorRect = root.activeTextArea.positionToRectangle(root.activeTextArea.cursorPosition);
            let mappedPos = root.activeTextArea.mapToItem(parent, cursorRect.x, cursorRect.y);

            let targetX = mappedPos.x + 5;

            let minX = 0;
            let maxX = parent.width - width;

            return Math.max(minX, Math.min(targetX, maxX));
        }

        y: {
            if (!root.activeTextArea || !parent) return 0;

            let cursorRect = root.activeTextArea.positionToRectangle(root.activeTextArea.cursorPosition);
            let mappedPos = root.activeTextArea.mapToItem(parent, cursorRect.x, cursorRect.y);

            let targetY = mappedPos.y + Config.editorFont.pixelSize * 2;

            let minY = 0;
            let maxY = parent.height - height;

            if (targetY > maxY) {
                let aboveY = mappedPos.y;
                return Math.max(minY, aboveY - height - Config.editorFont.pixelSize);
            }

            return Math.max(minY, Math.min(targetY, maxY));
        }

        onOpened: {
            EditorActions.activePopup = slashPopup;
        }

        onClosed: {
            if (EditorActions.activePopup === slashPopup) {
                EditorActions.activePopup = null;
            }
        }

        onElementSelected: (item) => {
            root.handleSlashElementSelected(item);
        }
    }

    function checkForSlashCommand(text, cursorPosition) {
        if (!root.activeTextArea || !text || cursorPosition <= 0) {
            slashPopup.close();
            return;
        }

        let focused = CommandManager.model ? CommandManager.model.focusedBlock() : null;
        if (!focused || focused.type === MDOptions.ElementType.Code) {
            slashPopup.close();
            return;
        }

        let leftText = text.substring(0, cursorPosition);
        let lineStart = leftText.lastIndexOf('\n');
        let currentLineText = lineStart === -1 ? leftText : leftText.substring(lineStart + 1);

        let lastSlash = currentLineText.lastIndexOf('/');
        if (lastSlash === -1) {
            slashPopup.close();
            return;
        }

        if (lastSlash > 0 && currentLineText[lastSlash - 1] !== ' ' && currentLineText[lastSlash - 1] !== '\t') {
            slashPopup.close();
            return;
        }

        let query = currentLineText.substring(lastSlash + 1);
        let absoluteSlashPos = (lineStart === -1 ? 0 : lineStart + 1) + lastSlash;

        slashPopup.slashPosition = absoluteSlashPos;
        slashPopup.filterText = query;

        if (!slashPopup.opened) {
            slashPopup.open();
        }
    }

    function handleSlashElementSelected(item) {
        if (!item || item.type === "close") {
            slashPopup.close();
            return;
        }

        if (!root.activeTextArea) {
            slashPopup.close();
            return;
        }

        let currentBlock = CommandManager.model ? CommandManager.model.focusedBlock() : null;
        if (!currentBlock) {
            slashPopup.close();
            return;
        }

        let text = root.activeTextArea.text;
        let pos = root.activeTextArea.cursorPosition;
        let slashPos = slashPopup.slashPosition;

        let before = text.substring(0, slashPos);
        let after = text.substring(pos);
        let cleanText = before + after;
        let wasEmpty = cleanText.trim().length === 0;

        root.activeTextArea.text = cleanText;
        root.activeTextArea.cursorPosition = slashPos;
        CommandManager.editText(currentBlock, text, cleanText, slashPos, slashPos);

        slashPopup.close();

        if (item.type === "file") {
            root.startAttach(currentBlock, wasEmpty);
            return;
        }
        if (item.type === "page") {
            // The link goes where the "/page" was, or becomes the empty paragraph.
            root.insertTargetBlock = currentBlock;
            root.insertTargetCursorPos = slashPos;
            root.insertTargetSelectionStart = slashPos;
            root.insertTargetSelectionEnd = slashPos;
            root.insertTargetSelectedText = "";
            root.openPageLinkDialog(wasEmpty, "");
            return;
        }
        if (item.type === "action") {
            // The card goes where the "/action" was, or becomes the empty paragraph.
            root.insertTargetBlock = currentBlock;
            root.insertTargetCursorPos = slashPos;
            root.openActionDialog(wasEmpty);
            return;
        }
        if (item.type === "attachment") {
            // An empty attachment block, in place of the empty paragraph (one undo step).
            if (wasEmpty) {
                CommandManager.replaceBlock(currentBlock, AttachmentHelper.emptyBlock());
            } else {
                CommandManager.insertBlockBelow(currentBlock, AttachmentHelper.emptyBlock());
            }
            return;
        }

        root.insertBlockBelow(currentBlock, item.type);

        if (wasEmpty) {
            CommandManager.removeBlocks([currentBlock]);
        }
    }

    /// Insert a block of @p type (a slash menu type) below the focused block.
    /// Used by the Insert menu in the menu bar.
    function insertBlockFromMenu(type: string): void {
        // Also with no text block focused (a card selected, typing in a to-do item).
        const currentBlock = CommandManager.insertionTarget();
        if (!currentBlock) {
            return;
        }
        root.insertBlockBelow(currentBlock, type);
    }

    function insertBlockBelow(currentBlock, type: string): void {
        if (type === "file") {
            root.startAttach(currentBlock, false);
            return;
        }
        if (type === "attachment") {
            CommandManager.insertBlockBelow(currentBlock, AttachmentHelper.emptyBlock());
            return;
        }
        if (type === "action") {
            root.insertTargetBlock = currentBlock;
            root.openActionDialog(false);
            return;
        }
        CommandManager.insertParagraphBelow(currentBlock, "");

        let newBlock = CommandManager.model ? CommandManager.model.focusedBlock() : null;
        if (!newBlock) {
            return;
        }

        let model = richdochandler.treeModel;

        switch (type) {
        case "paragraph":
            break;
        case "heading1":
            model.setItemMD(newBlock, "# ");
            model.requestFocus(newBlock);
            break;
        case "heading2":
            model.setItemMD(newBlock, "## ");
            model.requestFocus(newBlock);
            break;
        case "heading3":
            model.setItemMD(newBlock, "### ");
            model.requestFocus(newBlock);
            break;
        case "heading4":
            model.setItemMD(newBlock, "#### ");
            model.requestFocus(newBlock);
            break;
        case "heading5":
            model.setItemMD(newBlock, "##### ");
            model.requestFocus(newBlock);
            break;
        case "heading6":
            model.setItemMD(newBlock, "###### ");
            model.requestFocus(newBlock);
            break;
        case "divider":
            CommandManager.parseBlock(newBlock, "---");
            break;
        case "blockquote":
            CommandManager.transformToBlockquote(newBlock, 1, "");
            break;
        case "toggle":
            CommandManager.transformToCallout(newBlock, "toggle", "-", "");
            break;
        case "toggle_heading":
            CommandManager.transformToCallout(newBlock, "toggle", "-", "## ");
            model.requestFocus(newBlock);
            break;
        case "callout_NOTE":
        case "callout_TIP":
        case "callout_IMPORTANT":
        case "callout_WARNING":
        case "callout_CAUTION":
            CommandManager.transformToCallout(newBlock, type.slice(8), "", "");
            break;
        case "code":
            CommandManager.parseBlock(newBlock, "```\n\n```");
            break;
        case "mermaid":
            CommandManager.parseBlock(newBlock, "```mermaid\nflowchart TD\n    A[Start] --> B[Process]\n    B --> C[Finish]\n```");
            break;
        case "math":
            model.setItemMD(newBlock, "$$$$");
            model.requestFocus(newBlock, 2);
            break;
        case "unordered_list":
            CommandManager.transformToList(newBlock, false, 0, "");
            break;
        case "ordered_list":
            CommandManager.transformToList(newBlock, true, 1, "");
            break;
        case "task_list":
            CommandManager.transformToList(newBlock, false, 1, "");
            CommandManager.transformToChecklist(newBlock, false, "");
            break;
        case "table":
            CommandManager.parseBlock(newBlock, "|  |  |  |\n| --- | --- | --- |\n|  |  |  |");
            break;
        case "todo":
            CommandManager.parseBlock(newBlock, TodoHelper.newBlock());
            break;
        case "database":
            CommandManager.parseBlock(newBlock, DatabaseHelper.newBlock());
            break;
        }
    }

    Connections {
        target: root.activeTextArea
        function onCursorPositionChanged(): void {
            if (root.activeTextArea) {
                root.checkForEmoji();
                root.checkForSlashCommand(root.activeTextArea.text, root.activeTextArea.cursorPosition);
            }
        }
        function onTextChanged(): void {
            root.edited();
            if (root.activeTextArea) {
                // (The caret moved before the text changed: both are current here.)
                root.completeEmoji(root.activeTextArea, root.activeTextArea.length);
                root.checkForEmoji();
                root.checkForSlashCommand(root.activeTextArea.text, root.activeTextArea.cursorPosition);
            }
        }
    }

    Shortcut {
        enabled: emojierPopup.opened
        sequence: "Up"
        onActivated: emojierPopup.moveSelectionUp()
    }
    Shortcut {
        enabled: emojierPopup.opened
        sequence: "Down"
        onActivated: emojierPopup.moveSelectionDown()
    }
    Shortcut {
        enabled: emojierPopup.opened
        sequence: "Return"
        onActivated: emojierPopup.selectCurrent()
    }
    Shortcut {
        enabled: emojierPopup.opened
        sequence: "Enter"
        onActivated: emojierPopup.selectCurrent()
    }
    Shortcut {
        enabled: emojierPopup.opened
        sequence: "Tab"
        onActivated: emojierPopup.selectCurrent()
    }
    Shortcut {
        enabled: emojierPopup.opened
        sequence: "Escape"
        onActivated: emojierPopup.close()
    }
    Shortcut {
        sequence: "Ctrl+Space"
        onActivated: {
            if (root.activeTextArea) {
                root.checkForEmoji();
            }
        }
    }

    property Item activeTextArea: {
        const window = root.Window.window
        if (!window) {
            return null;
        }

        const textArea = window.activeFocusItem
        if (!textArea || !(textArea instanceof TextArea)) {
            return null;
        }

        return textArea;
    }

    /// The bold, italic… parts of the text being edited, for the toolbar.
    property var textAreaSpans: []
    readonly property string spansOf: activeTextArea && activeTextArea.isCode !== true ? activeTextArea["text"] : ""
    onSpansOfChanged: {
        if (spansOf.length < 5000) {
            spansTimer.stop();
            root.findSpans();
        } else {
            spansTimer.restart(); // (a very long text: not for each key)
        }
    }
    function findSpans(): void {
        root.textAreaSpans = root.spansOf === "" ? [] : MDInlineStyleParser.parse(root.spansOf);
    }
    Timer {
        id: spansTimer
        interval: 400
        onTriggered: root.findSpans()
    }

    property var currentSpan: {
        if (!activeTextArea) {
            return {start: -1, end: -1, type: MDOptions.InlineStyle.None};
        }

        let cursorPos = activeTextArea["cursorPosition"];

        for (let span of textAreaSpans) {
            if (span.start <= cursorPos && cursorPos <= span.end) {
                return span;
            }
        }

        return {start: -1, end: -1, type: MDOptions.InlineStyle.None};
    }

    function getCurrentWord(txt, cursorPosition) {
        const leftSpace = Math.max(0, txt.lastIndexOf(" ", cursorPosition));
        const leftNewline = Math.max(0, txt.lastIndexOf("\n", cursorPosition));

        let rightSpace = txt.indexOf(" ", cursorPosition);
        if (rightSpace === -1) {
            rightSpace = txt.length - 1
        }

        let rightNewline = txt.indexOf("\n", cursorPosition);
        if (rightNewline === -1) {
            rightNewline = txt.length - 1
        }

        return {left: Math.max(leftSpace, leftNewline), right: Math.min(rightSpace, rightNewline)};
    }

    function removeCurrentStyle() {
        if (!activeTextArea || currentSpan.type == MDOptions.InlineStyle.None) {
            return;
        }

        let cursorPos = activeTextArea["cursorPosition"];

        let txt = activeTextArea["text"];
        let first = currentSpan.start;
        let second = currentSpan.start + 1;
        let third = currentSpan.end;
        let fourth = currentSpan.end + 1;

        if (currentSpan.type == MDOptions.InlineStyle.Strong) {
            second++;
            third--;
            cursorPos--;
        }

        activeTextArea["text"] = txt.slice(0, first) + txt.slice(second, third) + txt.slice(fourth);
        activeTextArea["cursorPosition"] = cursorPos - 1;
    }

    function getMarkerForStyle(styleType) {
        if (styleType === MDOptions.InlineStyle.Emphasis) return "*";
        if (styleType === MDOptions.InlineStyle.Strong) return "**";
        if (styleType === MDOptions.InlineStyle.Strikethrough) return "~";
        return "";
    }

    function addInlineStyle(styleType) {
        if (!activeTextArea) return;

        const marker = getMarkerForStyle(styleType);
        if (!marker) return;

        const txt = activeTextArea.text;
        const selStart = activeTextArea.selectionStart;
        const selEnd = activeTextArea.selectionEnd;

        const parts = selStart !== selEnd ? ColorHelper.parts(txt, selStart, selEnd) : [];
        if (parts.length > 0 && (parts.length > 1 || parts[0].from !== selStart || parts[0].to !== selEnd)) {
            // From one color into another (docs/colors.md): each part has marks of its own.
            let out = txt;
            for (const p of parts.slice().reverse()) {
                out = out.slice(0, p.from) + marker + out.slice(p.from, p.to) + marker + out.slice(p.to);
            }
            activeTextArea.text = out;
            activeTextArea.select(parts[0].from + marker.length, parts[parts.length - 1].to + marker.length * (2 * parts.length - 1));
        } else if (selStart !== selEnd) {
            activeTextArea.text = txt.slice(0, selStart) + marker + txt.slice(selStart, selEnd) + marker + txt.slice(selEnd);
            activeTextArea.select(selStart + marker.length, selEnd + marker.length);
        } else {
            let cursorPos = activeTextArea.cursorPosition;
            let bounds = getCurrentWord(txt, cursorPos);
            
            let left = bounds.left;
            if (txt[left] === ' ' || txt[left] === '\n') {
                left += 1;
            }
            let right = bounds.right;
            if (txt[right] === ' ' || txt[right] === '\n') {
                right -= 1;
            }
            
            if (left > right) {
                // Empty word (cursor on space or empty text)
                activeTextArea.text = txt.slice(0, cursorPos) + marker + marker + txt.slice(cursorPos);
                activeTextArea.cursorPosition = cursorPos + marker.length;
                return;
            }
            
            activeTextArea.text = txt.slice(0, left) + marker + txt.slice(left, right + 1) + marker + txt.slice(right + 1);
            activeTextArea.cursorPosition = cursorPos + marker.length;
        }
    }

    function toggleInlineStyle(styleType) {
        if (spansTimer.running) {
            spansTimer.stop();
            root.findSpans();
        }
        if (currentSpan.type === styleType) {
            removeCurrentStyle();
        } else {
            if (currentSpan.type !== MDOptions.InlineStyle.None) {
                removeCurrentStyle();
            }
            addInlineStyle(styleType);
        }
    }

    Component {
        id: textFormatGroup

        RowLayout {
            spacing: Kirigami.Units.smallSpacing

            ToolButton {
                id: boldButton
                icon.name: "format-text-bold"
                text: KI18n.i18nc("@action:button", "Bold")
                display: AbstractButton.IconOnly
                checkable: true
                focusPolicy: Qt.NoFocus
                enabled: activeTextArea !== null

                checked: currentSpan.type == MDOptions.InlineStyle.Strong

                onClicked: root.toggleBold()

                ToolTip.text: KI18n.i18nc("@info:tooltip", "Bold (Ctrl+B)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: italicButton
                icon.name: "format-text-italic"
                text: KI18n.i18nc("@action:button", "Italic")
                display: AbstractButton.IconOnly
                checkable: true
                focusPolicy: Qt.NoFocus
                enabled: activeTextArea !== null

                checked: currentSpan.type == MDOptions.InlineStyle.Emphasis

                onClicked: root.toggleItalic()

                ToolTip.text: KI18n.i18nc("@info:tooltip", "Italic (Ctrl+I)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                icon.name: "format-text-strikethrough"
                text: KI18n.i18nc("@action:button", "Strikethrough")
                display: AbstractButton.IconOnly
                checkable: true
                focusPolicy: Qt.NoFocus
                enabled: activeTextArea !== null

                checked: currentSpan.type == MDOptions.InlineStyle.Strikethrough

                onClicked: root.toggleStrikethrough()

                ToolTip.text: KI18n.i18nc("@info:tooltip", "Strikethrough (Ctrl+Shift+X)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: caseButton
                icon.name: "format-text-uppercase"
                text: KI18n.i18nc("@action:button", "Change Case")
                display: AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                enabled: root.canFormat && (activeTextArea !== null || caseMenu.visible || (richdochandler.treeModel?.hasSelection ?? false))
                down: pressed || caseMenu.visible
                onPressed: EditorActions.menuOpens() // (the menu takes the focus from the text)
                onClicked: caseMenu.open()

                ToolTip.text: KI18n.i18nc("@info:tooltip", "Change case (Ctrl+U, Ctrl+Shift+U, Ctrl+Alt+U)")
                ToolTip.visible: hovered && !caseMenu.visible
                ToolTip.delay: Kirigami.Units.toolTipDelay

                Menu {
                    id: caseMenu
                    y: -height
                    function change(how: int): void {
                        EditorActions.inText(() => root.changeCase(how), root.Window.activeFocusItem);
                    }
                    BlockMenuItem {
                        text: KI18n.i18nc("@action:inmenu", "Uppercase")
                        icon.name: "format-text-uppercase"
                        keys: "Ctrl+U"
                        onTriggered: caseMenu.change(0)
                    }
                    BlockMenuItem {
                        text: KI18n.i18nc("@action:inmenu", "Lowercase")
                        icon.name: "format-text-lowercase"
                        keys: "Ctrl+Shift+U"
                        onTriggered: caseMenu.change(1)
                    }
                    BlockMenuItem {
                        text: KI18n.i18nc("@action:inmenu", "Capitalize")
                        icon.name: "format-text-capitalize"
                        keys: "Ctrl+Alt+U"
                        onTriggered: caseMenu.change(2)
                    }
                }
            }

            ToolButton {
                id: colorButton
                objectName: "colorButton"
                icon.name: "format-text-color"
                text: KI18n.i18nc("@action:button", "Color")
                display: AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                enabled: root.canFormat && (activeTextArea !== null || colorPopup.visible || (richdochandler.treeModel?.hasSelection ?? false))
                down: pressed || colorPopup.visible
                onClicked: colorPopup.visible ? colorPopup.close() : colorPopup.open()

                ToolTip.text: KI18n.i18nc("@info:tooltip", "Text color and highlight (Ctrl+Shift+H: the last one again)")
                ToolTip.visible: hovered && !colorPopup.visible
                ToolTip.delay: Kirigami.Units.toolTipDelay

                // (The text keeps the focus, and what is selected in it.)
                Popup {
                    id: colorPopup
                    y: -height
                    focus: false
                    closePolicy: Popup.CloseOnPressOutsideParent | Popup.CloseOnEscape
                    property var look: ({})
                    onAboutToShow: look = root.mainContentItem?.lookNow() ?? {}

                    contentItem: ColumnLayout {
                        spacing: Kirigami.Units.smallSpacing
                        Repeater {
                            model: ["color", "back"]
                            delegate: ColumnLayout {
                                id: part
                                required property string modelData
                                readonly property bool highlight: modelData === "back"
                                spacing: Kirigami.Units.smallSpacing
                                Label {
                                    text: part.highlight ? KI18n.i18nc("@title:group", "Highlight") : KI18n.i18nc("@title:group", "Text color")
                                    font: Kirigami.Theme.smallFont
                                    opacity: 0.8
                                }
                                Grid {
                                    columns: 5
                                    spacing: Kirigami.Units.smallSpacing
                                    Repeater {
                                        model: [""].concat(ColorHelper.names())
                                        delegate: AbstractButton {
                                            id: swatch
                                            required property string modelData
                                            readonly property bool current: colorPopup.look[part.modelData] === modelData
                                            objectName: "swatch-" + part.modelData + "-" + modelData
                                            text: ColorHelper.label(modelData)
                                            focusPolicy: Qt.NoFocus
                                            hoverEnabled: true
                                            implicitWidth: Kirigami.Units.iconSizes.medium
                                            implicitHeight: Kirigami.Units.iconSizes.medium
                                            Accessible.role: Accessible.RadioButton
                                            Accessible.checked: current
                                            contentItem: ColorSwatch {
                                                name: swatch.modelData
                                                highlight: part.highlight
                                                border.width: swatch.current || swatch.hovered ? 2 : 1
                                                border.color: swatch.current || swatch.hovered ? EditorActions.accent
                                                    : Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.2)
                                            }
                                            onClicked: {
                                                colorPopup.close();
                                                root.colorText(part.highlight ? { back: modelData } : { color: modelData });
                                            }
                                            ToolTip.text: text
                                            ToolTip.visible: hovered
                                            ToolTip.delay: Kirigami.Units.toolTipDelay
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Kirigami.Action {
        id: indentAction

        text: KI18n.i18nc("@action:button", "Increase List Level")
        icon.name: "format-indent-more"
        onTriggered: {
            if (richdochandler.treeModel && richdochandler.treeModel.focusedBlock()) {
                CommandManager.indentListItem(richdochandler.treeModel.focusedBlock(), richdochandler.treeModel.focusedBlockCursorPos());
            }
        }

        enabled: activeTextArea && CommandManager.canIndentListItem(richdochandler.treeModel.focusedBlock())
    }

    Kirigami.Action {
        id: dedentAction
        icon.name: "format-indent-less"
        text: KI18n.i18nc("@action:button", "Decrease List Level")
        onTriggered: {
            if (richdochandler.treeModel && richdochandler.treeModel.focusedBlock()) {
                CommandManager.deIndentListItem(richdochandler.treeModel.focusedBlock(), richdochandler.treeModel.focusedBlockCursorPos());
            }
        }

        enabled: activeTextArea && CommandManager.canDeIndentListItem(richdochandler.treeModel.focusedBlock())
    }

    Component {
        id: listFormatGroup

        RowLayout {
            spacing: Kirigami.Units.smallSpacing

            ToolButton {
                action: indentAction
                display: AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                ToolTip.text: text
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                action: dedentAction
                display: AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                ToolTip.text: text
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
        }
    }
    Component{
        id: listStyleGroup
        RowLayout {
            spacing: Kirigami.Units.smallSpacing
            enabled: activeTextArea !== null

            ToolButton {
                icon.name: "format-list-unordered"
                text: KI18n.i18nc("@action:button", "Bulleted List")
                display: AbstractButton.IconOnly
                ToolTip.text: KI18n.i18nc("@info:tooltip", "Bulleted List (Ctrl+Shift+8)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
                focusPolicy: Qt.NoFocus
                onClicked: root.setListKind(1, false)
            }

            ToolButton {
                icon.name: "format-list-ordered"
                text: KI18n.i18nc("@action:button", "Numbered List")
                display: AbstractButton.IconOnly
                ToolTip.text: KI18n.i18nc("@info:tooltip", "Numbered List (Ctrl+Shift+7)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
                focusPolicy: Qt.NoFocus
                onClicked: root.setListKind(0, false)
            }

            ToolButton {
                icon.name: "view-list-details"
                text: KI18n.i18nc("@action:button", "Checklist Item (on/off)")
                display: AbstractButton.IconOnly
                ToolTip.text: KI18n.i18nc("@info:tooltip", "Checklist Item, on/off (Ctrl+Shift+9)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
                focusPolicy: Qt.NoFocus
                onClicked: root.setListKind(2, false)
            }
        }
    }
    Component{
        id: insertGroup

        RowLayout {
            ToolButton {
                id: linkAction
                icon.name: "insert-link-symbolic"
                text: KI18n.i18nc("@action:button", "Insert link")
                display: AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                enabled: !!activeTextArea
                onClicked: root.insertLink()

                ToolTip.text: KI18n.i18nc("@info:tooltip", "Insert link (Ctrl+K with text selected)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: noteLinkAction
                icon.name: "text-frame-link-symbolic"
                text: KI18n.i18nc("@action:button", "Insert note link")
                display: AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                enabled: !!activeTextArea
                onClicked: {
                    saveInsertTarget();
                    root.openPageLinkDialog(false, insertTargetSelectedText);
                }

                ToolTip.text: text
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: imageAction
                icon.name: "insert-image-symbolic"
                text: KI18n.i18nc("@action:button", "Insert image")
                display: AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                enabled: !!activeTextArea
                onClicked: {
                    saveInsertTarget();
                    imageDialog.open();
                }

                ToolTip.text: text
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: tableAction
                icon.name: "insert-table"
                text: KI18n.i18nc("@action:button", "Insert table")
                display: AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                enabled: !!activeTextArea
                onClicked: {
                    saveInsertTarget();
                    tableDialog.open()
                }

                ToolTip.text: text
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: sketchAction
                icon.name: "draw-freehand"
                text: KI18n.i18nc("@action:button", "Insert sketch")
                display: AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                enabled: !!activeTextArea
                onClicked: {
                    saveInsertTarget();
                    sketchDialog.open();
                }

                ToolTip.text: text
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
        }
    }

    // Shortcuts and menu commands (AppActions): the same code paths as the toolbar.

    function toggleBold(): void {
        toggleInlineStyle(MDOptions.InlineStyle.Strong);
    }

    function toggleItalic(): void {
        toggleInlineStyle(MDOptions.InlineStyle.Emphasis);
    }

    function toggleStrikethrough(): void {
        toggleInlineStyle(MDOptions.InlineStyle.Strikethrough);
    }

    function insertLink(): void {
        if (!activeTextArea) {
            return;
        }
        saveInsertTarget();
        linkDialog.linkText = insertTargetSelectedText;
        linkDialog.linkUrl = "";
        linkDialog.open();
    }

    /// Makes the block a list item of @p kind (0 numbered, 1 bulleted, 2 checklist).
    /// With @p toggle, a block that already is that kind goes back to a paragraph.
    function setListKind(kind: int, toggle: bool): void {
        const block = richdochandler.treeModel ? richdochandler.treeModel.focusedBlock() : null;
        if (!block || !activeTextArea) {
            return;
        }
        if (toggle && CommandManager.listKind(block) === kind) {
            CommandManager.convertToParagraph(block, activeTextArea.cursorPosition);
            return;
        }
        if (kind === 1) {
            if (CommandManager.isTaskItem(block)) {
                CommandManager.toggleTaskItem(block); // a checklist item: back to a bullet
            } else if (CommandManager.isListItem(block)) {
                CommandManager.changeListType(block, 1);
            } else {
                CommandManager.transformToList(block, false, 1, activeTextArea.text);
            }
        } else if (kind === 0) {
            if (CommandManager.isListItem(block)) {
                CommandManager.changeListType(block, 0);
            } else {
                CommandManager.transformToList(block, true, 1, activeTextArea.text);
            }
        } else if (CommandManager.isListItem(block)) {
            // This item only: a checkbox item, or back to a bullet.
            CommandManager.toggleTaskItem(block);
        } else {
            CommandManager.transformToList(block, false, 1, activeTextArea.text);
            CommandManager.transformToChecklist(block, false, activeTextArea.text);
        }
    }

    /// Wraps the block in a quote, or takes it out of one.
    function toggleQuote(): void {
        const block = richdochandler.treeModel ? richdochandler.treeModel.focusedBlock() : null;
        if (!block || !activeTextArea || CommandManager.isListItem(block)) {
            return;
        }
        const pos = activeTextArea.cursorPosition;
        if (block.parent && block.parent.data.type === MDOptions.ElementType.Blockquote) {
            if (!CommandManager.convertToParagraph(block, pos)) {
                CommandManager.moveOutsideBlockquote(block, pos);
            }
        } else if (block.data.type === MDOptions.ElementType.Paragraph || block.data.type === MDOptions.ElementType.Heading) {
            CommandManager.transformToBlockquote(block, 1, activeTextArea.text);
        }
    }

    /// Turns a paragraph into a code block, or a code block into paragraphs.
    function toggleCodeBlock(): void {
        const block = richdochandler.treeModel ? richdochandler.treeModel.focusedBlock() : null;
        if (!block || !activeTextArea) {
            return;
        }
        const type = block.data.type;
        const parent = block.parent;
        const row = parent ? parent.children.indexOf(block) : -1;
        if (type === MDOptions.ElementType.Code) {
            CommandManager.parseBlock(block, String(block.data.text || ""));
        } else if (type === MDOptions.ElementType.Paragraph || type === MDOptions.ElementType.Heading) {
            const text = activeTextArea.text;
            const fence = text.indexOf("```") >= 0 ? "````" : "```";
            CommandManager.parseBlock(block, fence + "\n" + text + "\n" + fence);
        } else {
            return;
        }
        // Keep the caret in the new block, so the shortcut toggles back.
        if (parent && row >= 0 && row < parent.children.length) {
            richdochandler.treeModel.requestFocus(parent.children[row], 0);
        }
    }

    function joinLines(): void {
        if (EditorActions.suggesting) {
            root.suggestingHint(KI18n.i18nc("@info", "Joining lines cannot be suggested. Switch to Editing mode to do it."));
            return;
        }
        root.mainContentItem.joinLines();
    }

    function notify(text: string): void {
        applicationWindow().showPassiveNotification(text);
    }
    // As in Kate and Notion, besides Ctrl+Alt+Up and Down. (Ctrl+K is two things: no menu item has it.)
    readonly property bool canFormat: root.noteFullPath.toString().length > 0 && !NavigationController.sourceMode && !EditorActions.viewing
    Shortcut {
        sequence: "Ctrl+Shift+Up"
        enabled: root.canFormat
        onActivated: root.moveBlockBy(-1)
    }
    Shortcut {
        sequence: "Ctrl+Shift+Down"
        enabled: root.canFormat
        onActivated: root.moveBlockBy(1)
    }
    Shortcut {
        sequence: "Ctrl+K"
        enabled: root.canFormat
        onActivated: root.linkOrDelete()
    }
    /// The caption of the picture a block is (docs/images.md).
    function editCaption(block): void {
        if (root.onlyEditing()) return;
        captionDialog.block = block;
        captionField.text = CommandManager.pictureOf(block.data.md).caption ?? "";
        captionDialog.open();
        captionField.forceActiveFocus();
    }
    Kirigami.PromptDialog {
        id: captionDialog
        parent: root.overlay
        property var block: null
        title: KI18n.i18nc("@title:window of an image", "Caption")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: {
            const picture = CommandManager.pictureOf(captionDialog.block?.data.md ?? "");
            if (picture.width !== undefined) {
                CommandManager.setPicture(captionDialog.block, picture.width, captionField.text);
            }
        }
        TextField {
            id: captionField
            placeholderText: KI18n.i18nc("@info:placeholder", "Shown under the image")
            onAccepted: captionDialog.accept()
        }
    }

    // How many words the note has, and how many are selected, for the strip above it.
    wordCount: wordCounter.words
    WordCounter {
        id: wordCounter
    }
    Timer {
        id: wordTimer
        interval: 700 // after the last key
        onTriggered: if (richdochandler.treeModel) wordCounter.count(richdochandler.treeModel.toMarkdown())
    }
    Timer {
        id: selectedWordTimer
        interval: 150
        onTriggered: {
            const model = richdochandler.treeModel;
            const field = root.Window.activeFocusItem;
            root.selectedWordCount = !model ? 0 : model.hasSelection ? CommandManager.wordsIn(CommandManager.blocksToMarkdown(model.selectedBlocks()))
                : field && field.selectedText?.length > 0 ? CommandManager.wordsIn(field.text, field.selectionStart, field.selectionEnd) : 0;
        }
    }
    Connections {
        target: richdochandler.treeModel
        function onModelReset(): void { wordTimer.restart(); selectedWordTimer.restart(); }
        function onSelectedBlocksChanged(): void { selectedWordTimer.restart(); }
    }
    Connections {
        target: CommandManager
        function onContentChanged(): void { wordTimer.restart(); }
    }
    Connections {
        target: root.Window.activeFocusItem
        ignoreUnknownSignals: true
        function onSelectedTextChanged(): void { selectedWordTimer.restart(); }
    }

    /// Says that something cannot be a suggestion, while suggesting.
    function onlyEditing(): bool {
        if (EditorActions.suggesting) {
            root.suggestingHint(KI18n.i18nc("@info", "This cannot be suggested. Switch to Editing mode to do it."));
        }
        return EditorActions.suggesting;
    }
    function duplicateBlocks(): void {
        if (!root.onlyEditing()) root.mainContentItem.duplicateBlocks();
    }
    function deleteBlocks(): void {
        if (!root.onlyEditing()) root.mainContentItem.deleteBlocks();
    }
    /// Ctrl+K: a link of what is selected in a text; else the block goes, or all that is selected, as in Kate.
    function linkOrDelete(): void {
        if (activeTextArea && activeTextArea["selectedText"].length > 0) {
            root.insertLink();
        } else if (!root.Window.activeFocusItem?.selectedText) { // (a to-do item has no links of its own)
            root.deleteBlocks();
        }
    }
    function changeCase(how: int): void {
        if (!root.onlyEditing()) root.mainContentItem.changeCase(how);
    }
    /// Colors the selected text, or the word at the caret (BlockView.colorText).
    function colorText(look: var): void {
        if (!root.onlyEditing()) root.mainContentItem.colorText(look);
    }
    /// A link to a block was followed: shows it, once its note is there.
    function goToLinkedBlock(): void {
        const slug = EditorActions.goTo;
        EditorActions.goTo = "";
        if (slug.length > 0 && root.mainContentItem) {
            root.mainContentItem.goToBlock(CommandManager.blockOfSlug(slug));
        }
    }
    Connections {
        target: richdochandler.treeModel
        function onModelReset(): void {
            if (EditorActions.goTo.length > 0) Qt.callLater(root.goToLinkedBlock);
        }
    }

    /// Moves the block one place up (delta -1) or down (1) among its siblings.
    function moveBlockBy(delta: int): void {
        if (!root.onlyEditing()) root.mainContentItem.moveBlocks(delta);
    }

    function setHeadingLevel(level: int) {
        if (!activeTextArea) {
            return;
        }

        let str = activeTextArea["text"];

        const match = str.match(/^( *)#{0,6}( ?)/);
        const spaces = match[1];
        const content = str.slice(match[0].length);

        activeTextArea["text"] = spaces + (level ? '#'.repeat(level) + ' ' : '') + content;
    }

    property var currentHeadingLevel: {
        if (!activeTextArea) {
            return 0;
        }

        let str = activeTextArea["text"];

        let i = 0;
        while (i < str.length && str[i] === ' ') {
            i++;
        }

        let level = 0;
        while (i < str.length && str[i] === '#' && level < 6) {
            level++;
            i++;
        }

        return level;
    }

    Component {
        id: headingGroup

        RowLayout {
            spacing: Kirigami.Units.smallSpacing
            enabled: activeTextArea !== null

            ToolButton {
                text: "¶"
                display: AbstractButton.TextOnly
                focusPolicy: Qt.NoFocus
                checkable: true
                checked: currentHeadingLevel === 0
                onClicked: setHeadingLevel(0)
                ToolTip.text: KI18n.i18nc("@item:inmenu no heading", "Paragraph (Ctrl+Alt+0)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
            ToolButton {
                text: "H1"
                display: AbstractButton.TextOnly
                focusPolicy: Qt.NoFocus
                checkable: true
                checked: currentHeadingLevel === 1
                onClicked: setHeadingLevel(1)
                ToolTip.text: KI18n.i18nc("@item:inmenu heading level 1 (largest)", "Heading 1 (Ctrl+Alt+1)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
            ToolButton {
                text: "H2"
                display: AbstractButton.TextOnly
                focusPolicy: Qt.NoFocus
                checkable: true
                checked: currentHeadingLevel === 2
                onClicked: setHeadingLevel(2)
                ToolTip.text: KI18n.i18nc("@item:inmenu heading level 2", "Heading 2 (Ctrl+Alt+2)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
            ToolButton {
                text: "H3"
                display: AbstractButton.TextOnly
                focusPolicy: Qt.NoFocus
                checkable: true
                checked: currentHeadingLevel === 3
                onClicked: setHeadingLevel(3)
                ToolTip.text: KI18n.i18nc("@item:inmenu heading level 3", "Heading 3 (Ctrl+Alt+3)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
            ToolButton {
                text: "H4"
                display: AbstractButton.TextOnly
                focusPolicy: Qt.NoFocus
                checkable: true
                checked: currentHeadingLevel === 4
                onClicked: setHeadingLevel(4)
                ToolTip.text: KI18n.i18nc("@item:inmenu heading level 4", "Heading 4 (Ctrl+Alt+4)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
            ToolButton {
                text: "H5"
                display: AbstractButton.TextOnly
                focusPolicy: Qt.NoFocus
                checkable: true
                checked: currentHeadingLevel === 5
                onClicked: setHeadingLevel(5)
                ToolTip.text: KI18n.i18nc("@item:inmenu heading level 5", "Heading 5")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
            ToolButton {
                text: "H6"
                display: AbstractButton.TextOnly
                focusPolicy: Qt.NoFocus
                checkable: true
                checked: currentHeadingLevel === 6
                onClicked: setHeadingLevel(6)
                ToolTip.text: KI18n.i18nc("@item:inmenu heading level 6 (smallest)", "Heading 6")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
        }
    }

    Components.FloatingButton {
        id: floatingEditButton
        icon.name: "document-edit"
        text: KI18n.i18nc("@action:button", "Show Formatting Toolbar")
        display: AbstractButton.IconOnly
        ToolTip.text: text // (the button's own tooltip reads an action it does not have)
        parent: root.Overlay.overlay
        visible: !root.noteLocked && !root.canFitToolbar && !NavigationController.sourceMode && !EditorActions.viewing
        scale: mobileToolBarContainer.hidden ? 1.0 : 0.0
        property int defaultSpacing: Kirigami.Units.largeSpacing * 2

        Behavior on scale {
            NumberAnimation {
                duration: Kirigami.Units.longDuration
                easing.type: Easing.InOutQuart
            }
        }

        anchors {
            bottom: parent?.bottom
            right: parent?.right

            rightMargin: defaultSpacing
            bottomMargin: defaultSpacing
        }

        onClicked: mobileToolBarContainer.hidden = false
    }

    RowLayout {
        id: mobileToolBarContainer

        property bool hidden: NavigationController.sourceMode

        visible: !root.canFitToolbar && !EditorActions.viewing
        y: hidden ? parent.height : parent.height - mobileToolBar.height

        anchors {
            left: parent.left
            right: parent.right
        }

        z: 600000
        parent: root.overlay

        Behavior on y {
            NumberAnimation {

                duration: Kirigami.Units.shortDuration * 2
                easing.type: Easing.InOutQuart
            }
        }

        Kirigami.ShadowedRectangle {
            id: mobileToolBar

            Layout.fillHeight: true
            Layout.fillWidth: true
            Kirigami.Theme.inherit: false
            Kirigami.Theme.colorSet: Kirigami.Theme.Window
            color: Kirigami.Theme.backgroundColor
            Layout.preferredHeight: Kirigami.Units.gridUnit * 5 + Kirigami.Units.smallSpacing*2

            shadow {
                size: 15
                color: Qt.rgba(0, 0, 0, 0.2)
            }
            MouseArea {
                anchors.fill: parent
            }
            Kirigami.Separator {
                width: parent.width
                anchors.top: parent.top

            }

            ColumnLayout {
                id: mobileToolbarLayout

                anchors.fill: parent

                RowLayout {
                    SwipeView {
                        id: swipeView
                        clip: true
                        Layout.margins: Kirigami.Units.mediumSpacing
                        Layout.fillWidth: true
                        implicitHeight: undoButton.height + Kirigami.Units.smallSpacing
                        currentIndex: categorySelector.selectedIndex
                        interactive: false

                        Item {
                            id: firstPage

                            // Each page: its groups side by side, centred (no stretch between them).
                            RowLayout {
                                width: swipeView.width
                                height: swipeView.height
                                Item { Layout.fillWidth: true }
                                Loader {
                                    sourceComponent: textFormatGroup
                                    active: !root.canFitToolbar // Only active on mobile
                                }
                                Kirigami.Separator { Layout.fillHeight: true }
                                Loader { sourceComponent: headingGroup }
                                Item { Layout.fillWidth: true }
                            }
                        }
                        Item {
                            id: secondPage
                            RowLayout {
                                height: swipeView.height
                                width: swipeView.width
                                Item { Layout.fillWidth: true }
                                Loader { sourceComponent: listFormatGroup }
                                Kirigami.Separator { Layout.fillHeight: true }
                                Loader { sourceComponent: listStyleGroup }
                                Item { Layout.fillWidth: true }
                            }
                        }

                        Item {
                            id: thirdPage
                            RowLayout {
                                height: swipeView.height
                                width: swipeView.width
                                Item { Layout.fillWidth: true }
                                Loader { sourceComponent: insertGroup }
                                Item { Layout.fillWidth: true }
                            }
                        }

                        Item {
                            id: fourthPage
                            RowLayout {
                                height: swipeView.height
                                width: swipeView.width
                                Item { Layout.fillWidth: true }
                                Loader { sourceComponent: reviewGroup }
                                Item { Layout.fillWidth: true }
                            }
                        }

                    }

                    Kirigami.Separator {
                        Layout.fillHeight: true
                        Layout.topMargin: Kirigami.Units.mediumSpacing
                        Layout.bottomMargin: Kirigami.Units.mediumSpacing
                    }
                    ToolButton {
                        id: undoButton
                        action: EditorActions.undoAction
                        display: AbstractButton.IconOnly
                        ToolTip.text: action.text
                        ToolTip.visible: hovered
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                    ToolButton {
                        action: EditorActions.redoAction
                        display: AbstractButton.IconOnly
                        ToolTip.text: action.text
                        ToolTip.visible: hovered
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                    }

                }

                RowLayout {
                    Layout.fillWidth: true

                    Item{ Layout.fillWidth: true }

                    RowLayout {
                        id: categorySelector

                        Layout.leftMargin: Kirigami.Units.mediumSpacing
                        Layout.bottomMargin: Kirigami.Units.largeSpacing * 2
                        Layout.topMargin: 0
                        Layout.fillWidth: true
                        Layout.maximumWidth: Kirigami.Units.gridUnit * 24
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 24
                        Layout.alignment: Qt.AlignHCenter
                        spacing: Kirigami.Units.smallSpacing

                        property int selectedIndex: 0

                        ToolButton {
                            text: KI18n.i18n("Format")
                            focusPolicy: Qt.NoFocus
                            checkable: true
                            autoExclusive: true
                            checked: categorySelector.selectedIndex === 0
                            onClicked: categorySelector.selectedIndex = 0
                            Layout.fillWidth: true
                        }
                        ToolButton {
                            text: KI18n.i18n("Lists")
                            focusPolicy: Qt.NoFocus
                            checkable: true
                            autoExclusive: true
                            checked: categorySelector.selectedIndex === 1
                            onClicked: categorySelector.selectedIndex = 1
                            Layout.fillWidth: true
                        }
                        ToolButton {
                            text: KI18n.i18n("Insert")
                            focusPolicy: Qt.NoFocus
                            checkable: true
                            autoExclusive: true
                            checked: categorySelector.selectedIndex === 2
                            onClicked: categorySelector.selectedIndex = 2
                            Layout.fillWidth: true
                        }
                        ToolButton {
                            text: KI18n.i18nc("@action:button toolbar tab: comments and suggested edits", "Review")
                            focusPolicy: Qt.NoFocus
                            checkable: true
                            autoExclusive: true
                            checked: categorySelector.selectedIndex === 3
                            onClicked: categorySelector.selectedIndex = 3
                            Layout.fillWidth: true
                            ToolTip.text: KI18n.i18nc("@info:tooltip", "Comments and suggested edits")
                            ToolTip.visible: hovered
                            ToolTip.delay: Kirigami.Units.toolTipDelay
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                    }

                    ToolButton {
                        icon.name: "arrow-down"
                        Layout.bottomMargin: Kirigami.Units.largeSpacing * 2
                        Layout.rightMargin: Kirigami.Units.mediumSpacing
                        icon.height: Kirigami.Units.gridUnit
                        icon.width: Kirigami.Units.gridUnit
                        Layout.alignment: Qt.AlignRight

                        Layout.topMargin: 0
                        Layout.preferredWidth: categorySelector.height
                        Layout.preferredHeight: categorySelector.height

                        onClicked: mobileToolBarContainer.hidden = true
                        text: KI18n.i18nc("@action:button", "Hide Toolbar")
                        display: AbstractButton.IconOnly
                        ToolTip.text: text
                        ToolTip.visible: hovered
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                }
            }
        }
    }

    Components.FloatingToolBar {
        id: toolBar

        visible: !root.noteLocked && root.canFitToolbar && !NavigationController.sourceMode && !EditorActions.viewing
        z: 600000
        parent: root.overlay
        padding: Kirigami.Units.mediumSpacing
        anchors {
            bottom: parent.bottom
            margins: Kirigami.Units.largeSpacing
            horizontalCenter: parent.horizontalCenter
        }

        contentItem: RowLayout {
            Loader {
                sourceComponent: textFormatGroup
                active: root.canFitToolbar // Only active on desktop
            }
            Kirigami.Separator {
                Layout.fillHeight: true
                Layout.margins: 0
            }
            Loader { sourceComponent: listFormatGroup }
            Loader { sourceComponent: listStyleGroup }
            Kirigami.Separator {
                Layout.fillHeight: true
                Layout.margins: 0
            }
            Loader { sourceComponent: insertGroup }
            Kirigami.Separator {
                Layout.fillHeight: true
                Layout.margins: 0
            }
            Loader { sourceComponent: headingGroup }
            Kirigami.Separator {
                Layout.fillHeight: true
                Layout.margins: 0
            }
            Loader { sourceComponent: reviewGroup }
        }
    }

    // Comments and suggested edits (docs/review.md). Labelled, so they are
    // easy to find (the editor's mode, Suggesting among them, is in the header).
    Component {
        id: reviewGroup

        RowLayout {
            spacing: Kirigami.Units.smallSpacing

            ToolButton {
                icon.name: "edit-comment"
                text: KI18n.i18nc("@action:button", "Comment")
                display: AbstractButton.TextBesideIcon
                focusPolicy: Qt.NoFocus
                ToolTip.text: KI18n.i18nc("@info:tooltip", "Comment on the selected text (Ctrl+Alt+M)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: root.startReview("comment")
            }
            ToolButton {
                icon.name: "document-edit"
                text: KI18n.i18nc("@action:button", "Suggest Edit")
                display: AbstractButton.TextBesideIcon
                focusPolicy: Qt.NoFocus
                ToolTip.text: KI18n.i18nc("@info:tooltip", "Suggest a change to the selected text, for someone to accept or reject (Ctrl+Alt+E)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: root.startReview("suggest")
            }
            ToolButton {
                icon.name: "dialog-messages"
                text: root.reviewPanel && root.reviewPanel.count > 0 ? String(root.reviewPanel.count) : ""
                checkable: true
                checked: Config.showReview
                display: text.length > 0 ? AbstractButton.TextBesideIcon : AbstractButton.IconOnly
                focusPolicy: Qt.NoFocus
                ToolTip.text: KI18n.i18nc("@info:tooltip", "Show or hide the Comments panel (Ctrl+Alt+Shift+M)")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: {
                    Config.showReview = !Config.showReview;
                    Config.save();
                }
            }
        }
    }
}
