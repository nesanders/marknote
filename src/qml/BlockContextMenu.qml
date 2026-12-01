// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2

import org.kde.marknote

QQC2.Menu {
    id: root
    
    // Holds the reference to the block that was right-clicked
    property var currentBlock: null

    // The checklist the clicked block is in, when it can become a to-do block.
    property var checklist: null

    // Whether the clicked block is (the text of) a list item, and a checklist item.
    property bool inList: false
    property bool isTask: false

    onAboutToShow: {
        root.checklist = CommandManager.checklistForTodo(root.currentBlock);
        const b = root.currentBlock;
        root.inList = b !== null && (CommandManager.isListItem(b) || b.data.type === MDOptions.ElementType.ListItem);
        root.isTask = root.inList && CommandManager.isTaskItem(b);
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

    QQC2.MenuSeparator {}

    QQC2.MenuItem {
        action: EditorActions.deleteBlockAction
    }
}
