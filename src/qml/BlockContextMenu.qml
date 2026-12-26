// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2

import org.kde.marknote
import org.kde.ki18n

QQC2.Menu {
    id: root
    
    // Holds the reference to the block that was right-clicked
    property var currentBlock: null

    // The checklist the clicked block is in, when it can become a to-do block.
    property var checklist: null

    // Whether the clicked block is (the text of) a list item, and a checklist item.
    property bool inList: false
    property bool isTask: false

    // The text being edited in the clicked block ({block, start, end}), for
    // Cut/Paste: the block stops editing while the menu is open, so they take
    // the focus back first (EditorActions.clipboardTarget).
    property var textTarget: null
    function textClipboard(what: string): void {
        EditorActions.pendingClipboard = what;
        CommandManager.model.requestFocus(root.textTarget.block, root.textTarget.start);
    }

    /// What the menu is for: all that is selected, from the handle of one of them, or the one block.
    property var blocks: []
    readonly property bool several: root.blocks.length > 1
    /// What the block is of what it can be turned into (empty: nothing of that).
    property string kind: ""
    property string slug: ""
    /// The picture the block is (docs/images.md): {alt, width, caption}, or empty.
    property var picture: ({})
    readonly property bool canEdit: !EditorActions.viewing && !EditorActions.suggesting

    onAboutToShow: {
        const model = CommandManager.model;
        const selected = model && model.hasSelection ? Array.from(model.selectedBlocks()) : [];
        root.blocks = selected.length > 1 && model.isInSelection(root.currentBlock) ? selected : root.currentBlock ? [root.currentBlock] : [];
        root.kind = root.several ? "" : CommandManager.blockKind(root.currentBlock);
        root.picture = root.several ? ({}) : CommandManager.pictureOf(root.currentBlock?.data.md ?? "");
        root.slug = root.several ? "" : CommandManager.blockSlug(root.currentBlock);
        root.checklist = CommandManager.checklistForTodo(root.currentBlock);
        const b = root.currentBlock;
        root.inList = b !== null && (CommandManager.isListItem(b) || b.data.type === MDOptions.ElementType.ListItem);
        root.isTask = root.inList && CommandManager.isTaskItem(b);
        const t = EditorActions.clipboardTarget;
        root.textTarget = t && b !== null && t.block === b ? t : null;
        root.selectedSuggestions = CommandManager.suggestionsInSelection();
        const sp = EditorActions.spellTarget;
        root.spell = sp && b !== null && sp.block === b ? sp : null;
        EditorActions.spellTarget = null;
    }

    // The misspelled word right-clicked ({block, start, end, word, suggestions}), or null.
    property var spell: null
    function correct(word: string): void {
        EditorActions.clipboardTarget = { block: root.spell.block, start: root.spell.start, end: root.spell.end };
        EditorActions.pendingSpelling = word;
        EditorActions.pendingClipboard = "spell";
        CommandManager.model.clearSelection();
        CommandManager.model.requestFocus(root.spell.block, root.spell.start);
    }

    // The suggestions whose markers the selection overlaps (refs), to accept or reject at once.
    property var selectedSuggestions: []

    // Spelling: suggestions for the word, then Add to Dictionary / Ignore.
    Repeater {
        model: root.spell && !EditorActions.viewing ? root.spell.suggestions : []
        delegate: QQC2.MenuItem {
            required property string modelData
            text: modelData
            font.bold: true
            onTriggered: root.correct(modelData)
        }
    }

    QQC2.MenuItem {
        text: i18nc("@action:inmenu spelling", "No Suggestions")
        visible: root.spell !== null && root.spell.suggestions.length === 0 && !root.spell.noReplace
        height: visible ? implicitHeight : 0
        enabled: false
    }

    QQC2.MenuItem {
        text: i18nc("@action:inmenu spelling", "Add “%1” to Dictionary", root.spell ? root.spell.word : "")
        icon.name: "list-add"
        visible: root.spell !== null
        height: visible ? implicitHeight : 0
        onTriggered: SpellChecker.addToDictionary(root.spell.word)
    }

    QQC2.MenuItem {
        text: i18nc("@action:inmenu spelling", "Ignore")
        icon.name: "edit-clear-history"
        visible: root.spell !== null
        height: visible ? implicitHeight : 0
        onTriggered: SpellChecker.ignoreWord(root.spell.word)
    }

    QQC2.MenuSeparator {
        visible: root.spell !== null
        height: visible ? implicitHeight : 0
    }

    QQC2.MenuItem {
        text: i18nc("@action:inmenu", "Cut")
        icon.name: "edit-cut"
        visible: root.textTarget !== null
        height: visible ? implicitHeight : 0
        enabled: root.textTarget !== null && root.textTarget.start !== root.textTarget.end
        onTriggered: root.textClipboard("cut")
    }

    QQC2.MenuItem {
        // Text and images (like Ctrl+V), or a suggestion while suggesting.
        text: i18nc("@action:inmenu", "Paste")
        icon.name: "edit-paste"
        visible: root.textTarget !== null
        height: visible ? implicitHeight : 0
        onTriggered: root.textClipboard("paste")
    }

    QQC2.MenuItem {
        action: EditorActions.copyAction
    }

    QQC2.MenuSeparator {}

    QQC2.Menu {
        id: turnMenu
        title: i18nc("@title:menu", "Turn Into")
        icon.name: "edit-rename"
        enabled: root.canEdit && root.kind.length > 0

        Instantiator {
            model: CommandManager.blockKinds()
            delegate: QQC2.MenuItem {
                required property string modelData
                text: ({
                    "Text": i18nc("@item:inmenu kind of block", "Text"),
                    "Heading 1": i18nc("@item:inmenu kind of block", "Heading 1"),
                    "Heading 2": i18nc("@item:inmenu kind of block", "Heading 2"),
                    "Heading 3": i18nc("@item:inmenu kind of block", "Heading 3"),
                    "Heading 4": i18nc("@item:inmenu kind of block", "Heading 4"),
                    "Bulleted list": i18nc("@item:inmenu kind of block", "Bulleted List"),
                    "Numbered list": i18nc("@item:inmenu kind of block", "Numbered List"),
                    "Checklist": i18nc("@item:inmenu kind of block", "Checklist"),
                    "Quote": i18nc("@item:inmenu kind of block", "Quote"),
                    "Callout": i18nc("@item:inmenu kind of block", "Callout"),
                    "Toggle": i18nc("@item:inmenu kind of block", "Toggle"),
                    "Code block": i18nc("@item:inmenu kind of block", "Code Block")
                })[modelData]
                icon.name: ({ "Text": "format-text-paragraph", "Bulleted list": "format-list-unordered", "Numbered list": "format-list-ordered", "Checklist": "checkbox",
                    "Quote": "format-text-blockquote", "Callout": "documentinfo", "Toggle": "go-next", "Code block": "format-text-code" })[modelData] ?? "format-text-heading"
                checkable: modelData === root.kind
                checked: modelData === root.kind
                onTriggered: if (modelData !== root.kind) CommandManager.turnInto(root.currentBlock, modelData)
            }
            onObjectAdded: (index, object) => turnMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => turnMenu.removeItem(object)
        }
    }

    QQC2.MenuItem {
        text: i18nc("@action:inmenu", "Make To-Do Block")
        icon.name: "checkbox"
        visible: root.checklist !== null
        height: visible ? implicitHeight : 0
        onTriggered: CommandManager.makeTodoBlock(root.checklist)
    }

    // Of the selected text, or the word at the caret; from a handle, of all that is in the block.
    QQC2.Menu {
        id: caseMenu
        title: i18nc("@title:menu", "Change Case")
        icon.name: "format-text-uppercase"
        enabled: root.canEdit && root.blocks.length > 0

        function change(how: int): void {
            if (root.textTarget) {
                EditorActions.menuTarget = root.textTarget;
                EditorActions.inText(() => EditorActions.reviewPage?.changeCase(how), null);
            } else {
                CommandManager.changeCaseOf(root.blocks, how);
            }
        }

        BlockMenuItem {
            text: i18nc("@action:inmenu", "Uppercase")
            icon.name: "format-text-uppercase"
            keys: "Ctrl+U"
            onTriggered: caseMenu.change(0)
        }
        BlockMenuItem {
            text: i18nc("@action:inmenu", "Lowercase")
            icon.name: "format-text-lowercase"
            keys: "Ctrl+Shift+U"
            onTriggered: caseMenu.change(1)
        }
        BlockMenuItem {
            text: i18nc("@action:inmenu", "Capitalize")
            icon.name: "format-text-capitalize"
            keys: "Ctrl+Alt+U"
            onTriggered: caseMenu.change(2)
        }
    }

    ColorMenu {
        enabled: caseMenu.enabled
        onPicked: look => root.colorText(look)
    }
    ColorMenu {
        highlight: true
        enabled: caseMenu.enabled
        onPicked: look => root.colorText(look)
    }
    function colorText(look: var): void {
        if (root.textTarget) {
            EditorActions.menuTarget = root.textTarget;
            EditorActions.inText(() => EditorActions.reviewPage?.colorText(look), null);
        } else {
            CommandManager.colorOf(root.blocks, look);
        }
    }

    BlockMenuItem {
        text: i18nc("@action:inmenu a block", "Duplicate")
        icon.name: "edit-duplicate"
        keys: "Ctrl+D"
        enabled: root.canEdit
        onTriggered: CommandManager.duplicateBlocks(root.blocks, null, 0)
    }

    BlockMenuItem {
        text: i18nc("@action:inmenu to a block", "Copy Link")
        icon.name: "edit-link"
        enabled: root.slug.length > 0
        onTriggered: EditorActions.copyBlockLink(root.currentBlock)
    }

    QQC2.MenuItem {
        text: root.picture.caption ? i18nc("@action:inmenu of an image", "Edit Caption…") : i18nc("@action:inmenu to an image", "Add Caption…")
        icon.name: "insert-text-frame"
        visible: root.picture.caption !== undefined
        height: visible ? implicitHeight : 0
        enabled: root.canEdit
        onTriggered: EditorActions.reviewPage?.editCaption(root.currentBlock)
    }

    QQC2.MenuItem {
        text: i18nc("@action:inmenu of an image", "Original Size")
        icon.name: "zoom-original"
        visible: root.picture.width > 0
        height: visible ? implicitHeight : 0
        enabled: root.canEdit
        onTriggered: CommandManager.setPicture(root.currentBlock, 0, root.picture.caption)
    }

    readonly property string csv: {
        const md = root.several ? "" : root.currentBlock?.data?.attachment ?? "";
        return md.length > 0 && (AttachmentHelper.info(NavigationController.noteFullPath, md).csv ?? false) ? md : "";
    }
    function convertCsv(database: bool): void {
        const made = AttachmentHelper.fromCsv(NavigationController.noteFullPath, root.csv, database);
        if (made.length > 0) {
            CommandManager.replaceBlock(root.currentBlock, made, true);
        }
    }
    QQC2.MenuItem {
        text: i18nc("@action:inmenu a CSV file", "Convert to Table")
        icon.name: "insert-table"
        visible: root.csv.length > 0
        height: visible ? implicitHeight : 0
        enabled: root.canEdit
        onTriggered: root.convertCsv(false)
    }
    QQC2.MenuItem {
        text: i18nc("@action:inmenu a CSV file", "Convert to Database")
        icon.name: "view-table-of-contents-ltr"
        visible: root.csv.length > 0
        height: visible ? implicitHeight : 0
        enabled: root.canEdit
        onTriggered: root.convertCsv(true)
    }

    BlockMenuItem {
        text: i18nc("@action:inmenu a block", "Move Up")
        icon.name: "go-up"
        keys: "Ctrl+Shift+Up"
        enabled: root.canEdit
        onTriggered: CommandManager.moveBlocksBy(root.blocks, -1)
    }

    BlockMenuItem {
        text: i18nc("@action:inmenu a block", "Move Down")
        icon.name: "go-down"
        keys: "Ctrl+Shift+Down"
        enabled: root.canEdit
        onTriggered: CommandManager.moveBlocksBy(root.blocks, 1)
    }

    QQC2.MenuSeparator {}

    QQC2.MenuItem {
        text: i18nc("@action:inmenu", "Add Comment…")
        icon.name: "edit-comment"
        onTriggered: EditorActions.startReview("comment")
    }

    QQC2.MenuItem {
        text: i18nc("@action:inmenu", "Suggest Edit…")
        icon.name: "document-edit"
        onTriggered: EditorActions.startReview("suggest")
    }

    QQC2.MenuItem {
        text: root.selectedSuggestions.length === 1 ? KI18n.i18nc("@action:inmenu", "Accept Suggestion in Selection")
            : KI18n.i18ncp("@action:inmenu", "Accept %1 Suggestion", "Accept %1 Suggestions", root.selectedSuggestions.length)
        icon.name: "dialog-ok-apply"
        visible: root.selectedSuggestions.length > 0
        height: visible ? implicitHeight : 0
        enabled: !EditorActions.viewing
        onTriggered: CommandManager.resolveSuggestions(root.selectedSuggestions, true)
    }

    QQC2.MenuItem {
        text: root.selectedSuggestions.length === 1 ? KI18n.i18nc("@action:inmenu", "Reject Suggestion in Selection")
            : KI18n.i18ncp("@action:inmenu", "Reject %1 Suggestion", "Reject %1 Suggestions", root.selectedSuggestions.length)
        icon.name: "dialog-cancel"
        visible: root.selectedSuggestions.length > 0
        height: visible ? implicitHeight : 0
        enabled: !EditorActions.viewing
        onTriggered: CommandManager.resolveSuggestions(root.selectedSuggestions, false)
    }

    QQC2.MenuSeparator {}

    BlockMenuItem {
        text: i18nc("@action:inmenu a block", "Delete")
        icon.name: "edit-delete"
        keys: "Ctrl+K"
        enabled: !EditorActions.viewing && root.blocks.length > 0
        onTriggered: {
            if (EditorActions.suggesting) {
                EditorActions.reviewPage?.suggestingHint("");
            } else {
                CommandManager.deleteBlocks(root.blocks, true);
            }
        }
    }
}
