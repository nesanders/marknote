// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami
import org.kde.ki18n
import org.kde.marknote
import org.kde.marknote.settings

/**
 * The standard in-window KDE menu bar (File, Edit, View, Insert, Note,
 * Settings, Help). Toggled with Settings › Show Menubar (Ctrl+M).
 */
Controls.MenuBar {
    id: root

    required property AppActions actions
    required property Kirigami.ApplicationWindow window

    // The text field Cut/Copy/Paste/Select All act on.
    property var field: null
    Connections {
        target: root.window
        function onActiveFocusItemChanged(): void {
            const item = root.window.activeFocusItem;
            if (item instanceof TextEdit || item instanceof TextInput) {
                root.field = item;
            }
        }
    }

    // The editor drops its focused block once the menu takes keyboard focus,
    // so remember it when the Insert menu is about to open.
    property var insertTarget: null

    function insert(type: string): void {
        const page = root.actions.editorPage();
        if (!page) {
            return;
        }
        if (root.insertTarget) {
            page.insertBlockBelow(root.insertTarget, type);
        } else {
            page.insertBlockFromMenu(type);
        }
        root.insertTarget = null;
    }

    Controls.Menu {
        title: KI18n.i18nc("@title:menu", "&File")

        AppActionItem { actionName: "add_note"; iconName: "document-new"; shortcutText: "Ctrl+N" }
        Controls.MenuItem { action: root.actions.newFolder }
        AppActionItem { actionName: "add_notebook"; iconName: "address-book-new"; shortcutText: "Ctrl+Shift+N" }
        Controls.MenuItem { action: root.actions.quickOpen }
        Controls.MenuSeparator {}
        Controls.Menu {
            title: KI18n.i18nc("@title:menu", "Import")
            icon.name: "document-import"
            AppActionItem { actionName: "import_knotes"; iconName: "knotes-symbolic" }
            AppActionItem { actionName: "import_maildir"; iconName: "folder-mail" }
        }
        Controls.Menu {
            title: KI18n.i18nc("@title:menu", "Export Note")
            icon.name: "document-export"
            enabled: root.actions.hasNote
            Controls.MenuItem { action: root.actions.exportHtml }
            Controls.MenuItem { action: root.actions.exportPdf }
            Controls.MenuItem { action: root.actions.exportOdt }
        }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.syncNow }
        Controls.MenuItem { action: root.actions.syncSettings }
        Controls.MenuSeparator {}
        AppActionItem { actionName: "file_quit"; iconName: "application-exit"; shortcutText: "Ctrl+Q" }
    }

    // The text block being edited when the Edit menu opened (it stops editing
    // once the menu has the focus): {block, start, end}, or null.
    property var clipboardBlock: null
    function blockClipboard(what: string): void {
        const t = root.clipboardBlock;
        EditorActions.pendingClipboard = what;
        CommandManager.model.requestFocus(t.block, t.start);
    }

    Controls.Menu {
        title: KI18n.i18nc("@title:menu", "&Edit")
        onAboutToShow: {
            const t = EditorActions.clipboardTarget;
            const model = CommandManager.model;
            root.clipboardBlock = t && model && model.focusedBlock() === t.block ? t : null;
            EditorActions.menuOpens();
        }

        Controls.MenuItem { action: EditorActions.undoAction }
        Controls.MenuItem { action: EditorActions.redoAction }
        Controls.MenuSeparator {}
        Controls.MenuItem {
            text: KI18n.i18nc("@action:inmenu", "Cut")
            icon.name: "edit-cut"
            enabled: root.clipboardBlock ? root.clipboardBlock.start !== root.clipboardBlock.end : root.field !== null && !!root.field.selectedText
            // A text block's smartCut: a suggested deletion while suggesting.
            onTriggered: root.clipboardBlock ? root.blockClipboard("cut") : (root.field.smartCut ? root.field.smartCut() : root.field.cut())
        }
        Controls.MenuItem {
            text: KI18n.i18nc("@action:inmenu", "Copy")
            icon.name: "edit-copy"
            enabled: root.clipboardBlock ? root.clipboardBlock.start !== root.clipboardBlock.end : root.field !== null && !!root.field.selectedText
            onTriggered: root.clipboardBlock ? root.blockClipboard("copy") : root.field.copy()
        }
        Controls.MenuItem {
            text: KI18n.i18nc("@action:inmenu", "Paste")
            icon.name: "edit-paste"
            // A text block's smartPaste takes images (canPaste only knows text).
            enabled: root.clipboardBlock !== null || (root.field !== null && (root.field.canPaste || root.field.smartPaste !== undefined))
            onTriggered: root.clipboardBlock ? root.blockClipboard("paste") : (root.field.smartPaste ? root.field.smartPaste() : root.field.paste())
        }
        Controls.MenuItem {
            text: KI18n.i18nc("@action:inmenu", "Select All")
            icon.name: "edit-select-all"
            enabled: root.field !== null
            onTriggered: root.field.selectAll()
        }
        Controls.MenuSeparator {}
        Controls.Menu {
            title: KI18n.i18nc("@title:menu", "Format")
            Controls.MenuItem { action: root.actions.bold }
            Controls.MenuItem { action: root.actions.italic }
            Controls.MenuItem { action: root.actions.strikethrough }
            Controls.MenuSeparator {}
            Controls.MenuItem { action: root.actions.paragraph }
            Controls.MenuItem { action: root.actions.heading1 }
            Controls.MenuItem { action: root.actions.heading2 }
            Controls.MenuItem { action: root.actions.heading3 }
            Controls.MenuItem { action: root.actions.heading4 }
            Controls.MenuSeparator {}
            Controls.MenuItem { action: root.actions.bulletList }
            Controls.MenuItem { action: root.actions.numberedList }
            Controls.MenuItem { action: root.actions.checklist }
            Controls.MenuItem { action: root.actions.quoteBlock }
            Controls.MenuItem { action: root.actions.codeBlock }
            Controls.MenuSeparator {}
            Controls.MenuItem { action: root.actions.joinLines }
            Controls.Menu {
                title: KI18n.i18nc("@title:menu", "Case")
                icon.name: "format-text-uppercase"
                Controls.MenuItem { action: root.actions.uppercase }
                Controls.MenuItem { action: root.actions.lowercase }
                Controls.MenuItem { action: root.actions.capitalize }
            }
            ColorMenu {
                enabled: root.actions.lastColor.enabled
                onPicked: look => root.actions.inText(page => page.colorText(look))
            }
            ColorMenu {
                highlight: true
                enabled: root.actions.lastColor.enabled
                onPicked: look => root.actions.inText(page => page.colorText(look))
            }
            Controls.MenuItem { action: root.actions.lastColor }
            Controls.MenuSeparator {}
            Controls.MenuItem { action: root.actions.moveBlockUp }
            Controls.MenuItem { action: root.actions.moveBlockDown }
            Controls.MenuItem { action: root.actions.duplicateBlock }
            Controls.MenuItem { action: root.actions.deleteBlock }
        }
        Controls.MenuItem { action: root.actions.insertLink }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.addComment }
        Controls.MenuItem { action: root.actions.suggestEdit }
        Controls.MenuItem { action: root.actions.suggestingMode }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.findInNote }
        Controls.MenuItem { action: root.actions.findNotes }
        Controls.MenuItem { action: root.actions.searchContents }
    }

    Controls.Menu {
        title: KI18n.i18nc("@title:menu", "&View")

        Controls.MenuItem { action: root.actions.showNotebooks }
        Controls.MenuItem { action: root.actions.showNoteList }
        Controls.MenuItem { action: root.actions.showSidebar }
        Controls.MenuItem { action: root.actions.showFilterBar }
        Controls.MenuItem { action: root.actions.showReview }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.showTags }
        Controls.MenuItem { action: root.actions.showCreated }
        Controls.Menu {
            title: KI18n.i18nc("@title:menu", "Density")
            icon.name: "view-list-details"
            Controls.MenuItem { action: root.actions.densityCompact }
            Controls.MenuItem { action: root.actions.densityNormal }
            Controls.MenuItem { action: root.actions.densityComfortable }
        }
        Controls.Menu {
            title: KI18n.i18nc("@title:menu", "Sort Notes")
            icon.name: "view-sort"
            Controls.MenuItem { action: root.actions.sortByName }
            Controls.MenuItem { action: root.actions.sortByModified }
            Controls.MenuItem { action: root.actions.sortByCreated }
            Controls.MenuItem { action: root.actions.sortManual }
        }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.expandAll }
        Controls.MenuItem { action: root.actions.collapseAll }
        Controls.MenuSeparator {}
        Controls.Menu {
            title: KI18n.i18nc("@title:menu", "Zoom")
            icon.name: "zoom"
            Controls.MenuItem { action: root.actions.zoomIn }
            Controls.MenuItem { action: root.actions.zoomOut }
            Controls.MenuItem { action: root.actions.zoomReset }
        }
        Controls.MenuItem { action: root.actions.sourceMode }
        Controls.MenuItem { action: root.actions.fullScreen }
    }

    Controls.Menu {
        title: KI18n.i18nc("@title:menu", "&Insert")
        enabled: root.actions.hasNote && !NavigationController.sourceMode
        onAboutToShow: root.insertTarget = CommandManager.model ? CommandManager.model.focusedBlock() : null

        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Heading 1"); icon.name: "format-text-heading"; onTriggered: root.insert("heading1") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Heading 2"); icon.name: "format-text-heading"; onTriggered: root.insert("heading2") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Heading 3"); icon.name: "format-text-heading"; onTriggered: root.insert("heading3") }
        Controls.MenuSeparator {}
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Checklist"); icon.name: "checkbox"; onTriggered: root.insert("task_list") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "To-Do List"); icon.name: "checkbox"; onTriggered: root.insert("todo") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Bulleted List"); icon.name: "format-list-unordered"; onTriggered: root.insert("unordered_list") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Numbered List"); icon.name: "format-list-ordered"; onTriggered: root.insert("ordered_list") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Quote"); icon.name: "format-text-blockquote"; onTriggered: root.insert("blockquote") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu a line that folds what is under it", "Toggle"); icon.name: "arrow-right"; onTriggered: root.insert("toggle") }
        Controls.Menu {
            title: KI18n.i18nc("@title:menu a tinted box with an icon", "Callout")
            icon.name: "documentinfo"
            Controls.MenuItem { text: KI18n.i18nc("@item a kind of callout", "Note"); icon.name: "documentinfo"; onTriggered: root.insert("callout_NOTE") }
            Controls.MenuItem { text: KI18n.i18nc("@item a kind of callout", "Tip"); icon.name: "help-hint"; onTriggered: root.insert("callout_TIP") }
            Controls.MenuItem { text: KI18n.i18nc("@item a kind of callout", "Important"); icon.name: "emblem-important"; onTriggered: root.insert("callout_IMPORTANT") }
            Controls.MenuItem { text: KI18n.i18nc("@item a kind of callout", "Warning"); icon.name: "dialog-warning"; onTriggered: root.insert("callout_WARNING") }
            Controls.MenuItem { text: KI18n.i18nc("@item a kind of callout", "Caution"); icon.name: "dialog-error"; onTriggered: root.insert("callout_CAUTION") }
        }
        Controls.MenuSeparator {}
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Code Block"); icon.name: "code-context"; onTriggered: root.insert("code") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Mermaid Diagram"); icon.name: "view-preview"; onTriggered: root.insert("mermaid") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Math"); icon.name: "insert-math-expression"; onTriggered: root.insert("math") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Table"); icon.name: "insert-table"; onTriggered: root.insert("table") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Database"); icon.name: "view-table-of-contents-ltr"; onTriggered: root.insert("database") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Action…"); icon.name: "checkbox"; onTriggered: root.insert("action") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Divider"); icon.name: "insert-horizontal-rule"; onTriggered: root.insert("divider") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "Attachment Block"); icon.name: "mail-attachment"; onTriggered: root.insert("attachment") }
        Controls.MenuItem { text: KI18n.i18nc("@action:inmenu", "File…"); icon.name: "mail-attachment"; onTriggered: root.insert("file") }
        Controls.MenuSeparator {}
        Controls.MenuItem {
            text: KI18n.i18nc("@info:inmenu", "Tip: type / in a note for all blocks")
            enabled: false
        }
    }

    Controls.Menu {
        title: KI18n.i18nc("@title:menu", "&Note")

        Controls.MenuItem { action: root.actions.newSubPage }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.renameNote }
        Controls.MenuItem { action: root.actions.setIcon }
        Controls.MenuItem { action: root.actions.editTags }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.duplicateNote }
        Controls.MenuItem { action: root.actions.copyNote }
        Controls.MenuItem { action: root.actions.versionHistory }
        Controls.MenuItem {
            action: root.actions.showInGoogleDrive
            visible: action.visible
            height: visible ? implicitHeight : 0
        }
        Controls.MenuItem {
            action: root.actions.shareGoogleDoc
            visible: action.visible
            height: visible ? implicitHeight : 0
        }
        Controls.MenuItem {
            action: root.actions.shareLinkedGoogleDoc
            visible: action.visible
            height: visible ? implicitHeight : 0
        }
        Controls.MenuItem {
            action: root.actions.copyGoogleDocLink
            visible: action.visible
            height: visible ? implicitHeight : 0
        }
        Controls.MenuItem {
            action: root.actions.stopGoogleDoc
            visible: action.visible
            height: visible ? implicitHeight : 0
        }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.deleteNote }
    }

    Controls.Menu {
        title: KI18n.i18nc("@title:menu", "&Settings")

        Controls.MenuItem { action: root.actions.showMenubar }
        Controls.MenuItem { action: root.actions.checkSpelling }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.autoSync }
        Controls.Menu {
            title: KI18n.i18nc("@title:menu", "Check for Changes Every")
            enabled: Config.autoSync
            Repeater {
                model: [2, 5, 15, 30]
                delegate: Controls.MenuItem {
                    required property int modelData
                    text: KI18n.i18ncp("@action:inmenu", "%1 minute", "%1 minutes", modelData)
                    checkable: true
                    checked: Config.autoSyncMinutes === modelData
                    autoExclusive: true
                    onTriggered: root.actions.setAutoSyncMinutes(modelData)
                }
            }
        }
        Controls.MenuSeparator {}
        Controls.MenuItem { action: root.actions.lockAll }
        Controls.Menu {
            title: KI18n.i18nc("@title:menu", "Lock Encrypted Notebooks After")
            Repeater {
                model: [5, 15, 30, 60, 0]
                delegate: Controls.MenuItem {
                    required property int modelData
                    text: modelData === 0 ? KI18n.i18nc("@action:inmenu auto-lock", "Never (until Marknote quits)")
                                          : KI18n.i18ncp("@action:inmenu auto-lock", "%1 minute idle", "%1 minutes idle", modelData)
                    checkable: true
                    checked: Config.autoLockMinutes === modelData
                    autoExclusive: true
                    onTriggered: root.actions.setAutoLock(modelData)
                }
            }
        }
        Controls.MenuSeparator {}
        AppActionItem { actionName: "open_kcommand_bar"; iconName: "new-command-alarm"; shortcutText: "Ctrl+Alt+I" }
        AppActionItem { actionName: "options_configure_keybinding"; iconName: "configure-shortcuts"; shortcutText: "Ctrl+Alt+," }
        AppActionItem { actionName: "options_configure"; iconName: "configure"; shortcutText: "Ctrl+Shift+," }
    }

    Controls.Menu {
        title: KI18n.i18nc("@title:menu", "&Help")

        // What the window was doing when it did not respond (docs/hangs.md).
        Controls.MenuItem {
            text: KI18n.i18nc("@action:inmenu", "Copy Hang Report")
            icon.name: "edit-copy"
            onTriggered: root.window.showPassiveNotification(HangRecorder.copyReport()
                ? KI18n.i18nc("@info", "Hang report copied. It holds times and function names, nothing of your notes.")
                : KI18n.i18nc("@info", "No hangs recorded."))
        }

        AppActionItem { actionName: "open_about_page"; iconName: "help-about" }
        AppActionItem { actionName: "open_about_kde_page"; iconName: "kde" }
    }
}
