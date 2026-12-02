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

    onAboutToShow: {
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

    QQC2.MenuItem {
        text: root.isTask ? i18nc("@action:inmenu", "Turn into Bullet") : i18nc("@action:inmenu", "Turn into Checklist Item")
        icon.name: root.isTask ? "format-list-unordered" : "checkbox"
        visible: root.inList
        height: visible ? implicitHeight : 0
        onTriggered: CommandManager.toggleTaskItem(root.currentBlock)
    }

    QQC2.MenuItem {
        text: i18nc("@action:inmenu", "Make To-Do Block")
        icon.name: "checkbox"
        visible: root.checklist !== null
        height: visible ? implicitHeight : 0
        onTriggered: CommandManager.makeTodoBlock(root.checklist)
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

    QQC2.MenuItem {
        action: EditorActions.deleteBlockAction
    }
}
