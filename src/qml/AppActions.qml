// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.kde.ki18n
import org.kde.marknote
import org.kde.marknote.settings

/**
 * Window-level actions shared by the menu bar, context menus and shortcuts.
 *
 * Each action exists exactly once so its shortcut is never registered twice
 * (Qt Quick ignores ambiguous shortcuts).
 */
QtObject {
    id: root

    required property Kirigami.ApplicationWindow window

    readonly property bool hasNote: NavigationController.notePath.length > 0
    readonly property url noteUrl: NavigationController.noteFullPath
    readonly property bool hasNotebook: NavigationController.notebookPath.length > 0

    // Editing commands work on the open note in the rich editor, when it can be edited.
    readonly property bool canFormat: hasNote && !NavigationController.sourceMode && !EditorActions.viewing

    function notesPage(): var {
        return root.window.findPage("NotesPage");
    }

    function editorPage(): var {
        return root.window.findPage("RichEditPage");
    }

    /// For what works in the text being edited: a menu takes the focus from it.
    function inText(run: var): void {
        const page = root.editorPage();
        if (page) {
            EditorActions.inText(() => run(page), root.window.activeFocusItem);
        }
    }

    function setSort(mode: string): void {
        Config.sortBehaviour = mode;
        Config.save();
    }

    function toggleConfig(key: string): void {
        Config[key] = !Config[key];
        Config.save();
    }

    // File

    property Kirigami.Action newFolder: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "New Folder…")
        icon.name: "folder-new"
        enabled: root.hasNotebook
        onTriggered: root.window.openNewEntryDialog(1, "")
    }

    property Kirigami.Action syncNow: Kirigami.Action {
        text: SyncManager.runningNotebook.length > 0
            ? KI18n.i18nc("@action:inmenu", "Syncing…")
            : KI18n.i18nc("@action:inmenu", "Sync Notebook Now")
        icon.name: "view-refresh"
        shortcut: "Ctrl+Alt+S"
        enabled: root.hasNotebook && SyncManager.runningNotebook.length === 0
        onTriggered: {
            if (!SyncManager.syncNow(NavigationController.notebookPath)) {
                root.window.openSyncDialog(NavigationController.notebookPath, NavigationController.notebookName);
            }
        }
    }

    property Kirigami.Action syncSettings: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Notebook Sync Settings…")
        icon.name: "folder-sync"
        enabled: root.hasNotebook
        onTriggered: root.window.openSyncDialog(NavigationController.notebookPath, NavigationController.notebookName)
    }

    property Kirigami.Action exportHtml: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Export to HTML…")
        icon.name: "text-html"
        enabled: root.hasNote
        onTriggered: root.notesPage()?.exportNote("html", root.noteUrl, NavigationController.noteName)
    }

    property Kirigami.Action exportPdf: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Export to PDF…")
        icon.name: "application-pdf"
        enabled: root.hasNote
        onTriggered: root.notesPage()?.exportNote("pdf", root.noteUrl, NavigationController.noteName)
    }

    property Kirigami.Action exportOdt: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Export to ODT…")
        icon.name: "application-vnd.oasis.opendocument.text"
        enabled: root.hasNote
        onTriggered: root.notesPage()?.exportNote("odt", root.noteUrl, NavigationController.noteName)
    }

    // Note

    property Kirigami.Action renameNote: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Rename")
        icon.name: "edit-rename"
        shortcut: "F2"
        enabled: root.hasNote
        onTriggered: root.notesPage()?.startRename(NavigationController.absoluteNotePath)
    }

    property Kirigami.Action newSubPage: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "New Sub-page…")
        icon.name: "document-new"
        enabled: root.hasNote
        onTriggered: root.notesPage()?.openNewSubPageDialog(NavigationController.absoluteNotePath)
    }

    property Kirigami.Action setIcon: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Set Icon…")
        icon.name: "preferences-desktop-emoticons"
        enabled: root.hasNote
        onTriggered: root.window.openIconPicker(root.noteUrl, false, NavigationController.noteName)
    }

    property Kirigami.Action editTags: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Edit Tags…")
        icon.name: "tag"
        shortcut: "Ctrl+Shift+T"
        enabled: root.hasNote
        onTriggered: root.window.openTagEditor(root.noteUrl, NavigationController.noteName)
    }

    property Kirigami.Action duplicateNote: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Duplicate")
        icon.name: "edit-duplicate-symbolic"
        enabled: root.hasNote
        onTriggered: root.notesPage()?.duplicate(root.noteUrl)
    }

    property Kirigami.Action copyNote: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Copy Note as Markdown")
        icon.name: "edit-copy"
        enabled: root.hasNote
        onTriggered: root.notesPage()?.copyNote(root.noteUrl)
    }

    property Kirigami.Action versionHistory: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Version History…")
        tooltip: KI18n.i18nc("@info:tooltip", "Earlier versions of this note: see what changed, restore one")
        icon.name: "view-history"
        enabled: root.hasNote
        onTriggered: root.window.openVersionHistory(NavigationController.absoluteNotePath, NavigationController.noteName)
    }

    // The note's own .md file on Drive (not its Google Doc: shareGoogleDoc, shareLinkedGoogleDoc).
    property Kirigami.Action showInGoogleDrive: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Markdown File in Google Drive")
        tooltip: KI18n.i18nc("@info:tooltip", "The note itself: its .md file, as Marknote stores it")
        icon.name: "folder-gdrive"
        visible: root.hasNote && SyncManager.syncsToGoogle(NavigationController.absoluteNotePath)
        enabled: visible
        onTriggered: root.notesPage()?.showInGoogleDrive(NavigationController.absoluteNotePath)
    }

    // The Google Docs link of the open note (docs/gdocs.md).
    readonly property var docLink: EditorActions.reviewPage ? EditorActions.reviewPage.googleDocLink : null

    property Kirigami.Action shareGoogleDoc: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Share as Google Doc…")
        tooltip: KI18n.i18nc("@info:tooltip", "Publish a formatted copy others can comment on; it stays in sync")
        icon.name: "document-share"
        visible: root.hasNote && root.docLink !== null && !root.docLink.linked
        enabled: visible && !root.docLink.busy && root.docLink.publishBlocked.length === 0
        onTriggered: {
            if (!Config.showReview) {
                Config.showReview = true;
                Config.save();
            }
            root.docLink.publish();
        }
    }

    property Kirigami.Action shareLinkedGoogleDoc: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Share Linked Google Doc…")
        tooltip: KI18n.i18nc("@info:tooltip", "Its link, and Google's sharing settings")
        icon.name: "document-share"
        visible: root.hasNote && root.docLink !== null && root.docLink.linked
        enabled: visible
        onTriggered: root.window.openGoogleDocShare(root.docLink.url)
    }

    property Kirigami.Action copyGoogleDocLink: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Copy Google Doc Link")
        icon.name: "edit-copy"
        visible: root.hasNote && root.docLink !== null && root.docLink.linked
        enabled: visible
        onTriggered: root.window.copyGoogleDocLink(root.docLink.url)
    }

    property Kirigami.Action stopGoogleDoc: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Stop Syncing with Google Doc…")
        icon.name: "edit-delete-remove"
        visible: root.hasNote && root.docLink !== null && root.docLink.linked
        enabled: visible
        onTriggered: {
            if (!Config.showReview) {
                Config.showReview = true;
                Config.save();
            }
            Qt.callLater(() => {
                const panel = EditorActions.reviewPage ? EditorActions.reviewPage.reviewPanel : null;
                if (panel) {
                    panel.confirmStopSyncing();
                }
            });
        }
    }

    property Kirigami.Action deleteNote: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Delete…")
        icon.name: "delete"
        enabled: root.hasNote
        onTriggered: root.notesPage()?.confirmDelete(NavigationController.noteName, NavigationController.absoluteNotePath, root.noteUrl, false)
    }

    // Edit

    property Kirigami.Action quickOpen: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Quick Open…")
        tooltip: KI18n.i18nc("@info:tooltip", "Open a note by part of its name")
        icon.name: "quickopen"
        shortcut: "Ctrl+P"
        onTriggered: root.window.openQuickOpen()
    }

    property Kirigami.Action findNotes: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Filter Notes")
        icon.name: "view-filter"
        shortcut: "Ctrl+E"
        enabled: root.hasNotebook
        onTriggered: {
            if (!Config.showFilterBar) {
                Config.showFilterBar = true;
                Config.save();
            }
            FilterState.focusRequested();
        }
    }

    property Kirigami.Action findInNote: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Find in Note…")
        icon.name: "edit-find"
        enabled: root.hasNote
        onTriggered: root.editorPage()?.openSearch()
    }

    // Block type

    property Kirigami.Action heading1: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Heading 1")
        tooltip: KI18n.i18nc("@info:tooltip", "Make the block a heading 1")
        icon.name: "format-text-heading"
        shortcut: "Ctrl+Alt+1"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.setHeadingLevel(1))
    }

    property Kirigami.Action heading2: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Heading 2")
        tooltip: KI18n.i18nc("@info:tooltip", "Make the block a heading 2")
        icon.name: "format-text-heading"
        shortcut: "Ctrl+Alt+2"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.setHeadingLevel(2))
    }

    property Kirigami.Action heading3: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Heading 3")
        tooltip: KI18n.i18nc("@info:tooltip", "Make the block a heading 3")
        icon.name: "format-text-heading"
        shortcut: "Ctrl+Alt+3"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.setHeadingLevel(3))
    }

    property Kirigami.Action heading4: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Heading 4")
        tooltip: KI18n.i18nc("@info:tooltip", "Make the block a heading 4")
        icon.name: "format-text-heading"
        shortcut: "Ctrl+Alt+4"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.setHeadingLevel(4))
    }

    property Kirigami.Action paragraph: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Paragraph")
        tooltip: KI18n.i18nc("@info:tooltip", "Make the block a plain paragraph")
        icon.name: "format-text-paragraph"
        shortcut: "Ctrl+Alt+0"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.setHeadingLevel(0))
    }

    property Kirigami.Action bulletList: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Bulleted List")
        tooltip: KI18n.i18nc("@info:tooltip", "Make the block a bulleted list item, or a paragraph again")
        icon.name: "format-list-unordered"
        shortcut: "Ctrl+Shift+8"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.setListKind(1, true))
    }

    property Kirigami.Action numberedList: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Numbered List")
        tooltip: KI18n.i18nc("@info:tooltip", "Make the block a numbered list item, or a paragraph again")
        icon.name: "format-list-ordered"
        shortcut: "Ctrl+Shift+7"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.setListKind(0, true))
    }

    property Kirigami.Action checklist: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Checklist")
        tooltip: KI18n.i18nc("@info:tooltip", "Make the block a checklist item, or a paragraph again")
        icon.name: "view-list-details"
        shortcut: "Ctrl+Shift+9"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.setListKind(2, true))
    }

    property Kirigami.Action quoteBlock: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Quote")
        tooltip: KI18n.i18nc("@info:tooltip", "Quote the block, or take it out of the quote")
        icon.name: "format-text-blockquote"
        shortcut: "Ctrl+Shift+."
        enabled: root.canFormat
        onTriggered: root.inText(page => page.toggleQuote())
    }

    property Kirigami.Action codeBlock: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Code Block")
        tooltip: KI18n.i18nc("@info:tooltip", "Make the block a code block, or a paragraph again")
        icon.name: "format-text-code"
        shortcut: "Ctrl+Alt+C"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.toggleCodeBlock())
    }

    property Kirigami.Action joinLines: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Join Lines")
        tooltip: KI18n.i18nc("@info:tooltip", "Make one line of the lines of the paragraph, or of those selected (text pasted from a PDF)")
        icon.name: "format-justify-fill"
        shortcut: "Ctrl+J"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.joinLines())
    }

    property Kirigami.Action moveBlockUp: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Move Block Up")
        tooltip: KI18n.i18nc("@info:tooltip", "Move the block up one place")
        icon.name: "go-up"
        shortcut: "Ctrl+Alt+Up"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.moveBlockBy(-1))
    }

    property Kirigami.Action moveBlockDown: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Move Block Down")
        tooltip: KI18n.i18nc("@info:tooltip", "Move the block down one place")
        icon.name: "go-down"
        shortcut: "Ctrl+Alt+Down"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.moveBlockBy(1))
    }

    property Kirigami.Action duplicateBlock: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Duplicate Block")
        tooltip: KI18n.i18nc("@info:tooltip", "Put a copy of the block below it")
        icon.name: "edit-duplicate"
        shortcut: "Ctrl+D"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.duplicateBlocks())
    }

    // (Ctrl+K, with no text selected: linkOrDelete.)
    property Kirigami.Action deleteBlock: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Delete Block (Ctrl+K)")
        tooltip: KI18n.i18nc("@info:tooltip", "Delete the block, or all that is selected")
        icon.name: "edit-delete"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.deleteBlocks())
    }

    // Case, with Kate's keys

    property Kirigami.Action uppercase: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Uppercase")
        tooltip: KI18n.i18nc("@info:tooltip", "Make capitals of the selected text, or of the word at the cursor")
        icon.name: "format-text-uppercase"
        shortcut: "Ctrl+U"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.changeCase(0))
    }

    property Kirigami.Action lowercase: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Lowercase")
        tooltip: KI18n.i18nc("@info:tooltip", "Make small letters of the selected text, or of the word at the cursor")
        icon.name: "format-text-lowercase"
        shortcut: "Ctrl+Shift+U"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.changeCase(1))
    }

    property Kirigami.Action capitalize: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Capitalize")
        tooltip: KI18n.i18nc("@info:tooltip", "Begin each selected word, or the word at the cursor, with a capital")
        icon.name: "format-text-capitalize"
        shortcut: "Ctrl+Alt+U"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.changeCase(2))
    }

    // Color, with Notion's key

    property Kirigami.Action lastColor: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Last Color Again")
        tooltip: KI18n.i18nc("@info:tooltip", "Color the selected text, or the word at the cursor, as the last one; or take that color off")
        icon.name: "color-picker"
        shortcut: "Ctrl+Shift+H"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.colorText({}))
    }

    // Inline formatting and links

    property Kirigami.Action bold: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Bold")
        tooltip: KI18n.i18nc("@info:tooltip", "Bold the selected text")
        icon.name: "format-text-bold"
        shortcut: StandardKey.Bold
        enabled: root.canFormat
        onTriggered: root.inText(page => page.toggleBold())
    }

    property Kirigami.Action italic: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Italic")
        tooltip: KI18n.i18nc("@info:tooltip", "Italicise the selected text")
        icon.name: "format-text-italic"
        shortcut: StandardKey.Italic
        enabled: root.canFormat
        onTriggered: root.inText(page => page.toggleItalic())
    }

    property Kirigami.Action strikethrough: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Strikethrough")
        tooltip: KI18n.i18nc("@info:tooltip", "Strike through the selected text")
        icon.name: "format-text-strikethrough"
        shortcut: "Ctrl+Shift+X"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.toggleStrikethrough())
    }

    property Kirigami.Action insertLink: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Insert Link…")
        tooltip: KI18n.i18nc("@info:tooltip", "Insert a link, with the selected text as its text (Ctrl+K with text selected)")
        icon.name: "insert-link-symbolic"
        enabled: root.canFormat
        onTriggered: root.inText(page => page.insertLink())
    }

    // Comments and suggested edits (docs/review.md)

    property Kirigami.Action addComment: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Add Comment…")
        tooltip: KI18n.i18nc("@info:tooltip", "Comment on the selected text")
        icon.name: "edit-comment"
        shortcut: "Ctrl+Alt+M"
        enabled: root.hasNote && !NavigationController.sourceMode
        onTriggered: root.editorPage()?.startReview("comment")
    }

    property Kirigami.Action suggestEdit: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Suggest Edit…")
        tooltip: KI18n.i18nc("@info:tooltip", "Suggest a change to the selected text, for someone to accept or reject")
        icon.name: "document-edit"
        shortcut: "Ctrl+Alt+E"
        enabled: root.hasNote && !NavigationController.sourceMode
        onTriggered: root.editorPage()?.startReview("suggest")
    }

    property Kirigami.Action suggestingMode: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Suggesting Mode")
        tooltip: KI18n.i18nc("@info:tooltip", "Your edits become suggestions others can accept or reject, like Google Docs")
        icon.name: "document-edit"
        checkable: true
        checked: EditorActions.suggesting
        shortcut: "Ctrl+Alt+Shift+S"
        enabled: root.hasNote && !NavigationController.sourceMode
        onTriggered: EditorActions.mode = EditorActions.suggesting ? "editing" : "suggesting"
    }

    property Kirigami.Action showReview: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Comments")
        icon.name: "dialog-messages"
        checkable: true
        checked: Config.showReview
        shortcut: "Ctrl+Alt+Shift+M"
        onTriggered: root.toggleConfig("showReview")
    }

    // View

    property Kirigami.Action showSidebar: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Notebook Names")
        icon.name: "sidebar-expand-left"
        checkable: true
        checked: Config.expandedSidebar
        onTriggered: root.toggleConfig("expandedSidebar")
    }

    property Kirigami.Action showNotebooks: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Notebooks")
        icon.name: "sidebar-show-symbolic"
        checkable: true
        checked: Config.showNotebooks
        shortcut: "F9"
        onTriggered: root.toggleConfig("showNotebooks")
    }

    property Kirigami.Action showNoteList: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Note List")
        icon.name: "view-list-text"
        checkable: true
        checked: Config.showNoteList
        shortcut: "Shift+F9"
        onTriggered: root.toggleConfig("showNoteList")
    }

    property Kirigami.Action showFilterBar: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Filter Bar")
        icon.name: "view-filter"
        checkable: true
        checked: Config.showFilterBar
        onTriggered: root.toggleConfig("showFilterBar")
    }

    property Kirigami.Action showTags: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Tags")
        icon.name: "tag"
        checkable: true
        checked: Config.showTagsColumn
        onTriggered: root.toggleConfig("showTagsColumn")
    }

    property Kirigami.Action showCreated: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Created Date")
        icon.name: "view-calendar"
        checkable: true
        checked: Config.showCreatedColumn
        onTriggered: root.toggleConfig("showCreatedColumn")
    }

    property Kirigami.Action sortByName: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu sort notes", "By Name")
        icon.name: "sort-name"
        checkable: true
        checked: Config.sortBehaviour === "sort-name"
        onTriggered: root.setSort("sort-name")
    }

    property Kirigami.Action sortByModified: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu sort notes", "By Modified Date")
        icon.name: "view-sort-descending"
        checkable: true
        checked: Config.sortBehaviour === "sort-date"
        onTriggered: root.setSort("sort-date")
    }

    property Kirigami.Action sortByCreated: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu sort notes", "By Created Date")
        icon.name: "view-sort-descending"
        checkable: true
        checked: Config.sortBehaviour === "sort-created"
        onTriggered: root.setSort("sort-created")
    }

    property Kirigami.Action sortManual: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu sort notes", "Manual (Drag to Arrange)")
        icon.name: "view-sort"
        checkable: true
        checked: Config.sortBehaviour === "sort-manual"
        onTriggered: root.setSort("sort-manual")
    }

    property Kirigami.Action lockAll: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Lock Encrypted Notebooks")
        icon.name: "object-locked"
        shortcut: "Ctrl+Shift+L"
        enabled: Vaults.revision >= 0 && Vaults.hasUnlocked
        onTriggered: Vaults.lockAll()
    }

    property Kirigami.Action autoSync: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Sync in the Background")
        icon.name: "state-sync"
        checkable: true
        checked: Config.autoSync
        onTriggered: {
            Config.autoSync = checked;
            Config.save();
            SyncManager.backgroundSettingsChanged();
        }
    }

    function setAutoSyncMinutes(minutes: int): void {
        Config.autoSyncMinutes = minutes;
        Config.save();
        SyncManager.backgroundSettingsChanged();
    }

    function setAutoLock(minutes: int): void {
        Config.autoLockMinutes = minutes;
        Config.save();
    }

    function setDensity(level: int): void {
        Config.treeDensity = level;
        Config.save();
    }

    property Kirigami.Action densityCompact: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu notes list density", "Compact")
        icon.name: "view-list-details"
        checkable: true
        checked: Config.treeDensity === 0
        onTriggered: root.setDensity(0)
    }

    property Kirigami.Action densityNormal: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu notes list density", "Normal")
        icon.name: "view-list-text"
        checkable: true
        checked: Config.treeDensity === 1
        onTriggered: root.setDensity(1)
    }

    property Kirigami.Action densityComfortable: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu notes list density", "Comfortable")
        icon.name: "view-list-icons"
        checkable: true
        checked: Config.treeDensity === 2
        onTriggered: root.setDensity(2)
    }

    property Kirigami.Action checkSpelling: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Check Spelling")
        icon.name: "tools-check-spelling"
        checkable: true
        checked: Config.checkSpelling
        onTriggered: {
            Config.checkSpelling = !Config.checkSpelling;
            Config.save();
        }
    }

    property Kirigami.Action searchContents: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Filter Searches Note Text")
        icon.name: "document-preview"
        checkable: true
        checked: Config.filterSearchContents
        onTriggered: FilterState.setSearchContents(!Config.filterSearchContents)
    }

    // Note zoom (View › Zoom, Ctrl +/-/0, Ctrl + mouse wheel)

    function setZoom(percent: int): void {
        const clamped = Math.max(50, Math.min(300, percent));
        if (clamped !== Config.editorZoom) {
            Config.editorZoom = clamped;
            Config.save();
        }
    }

    /// Zoom by whole steps of 10% (positive = in).
    function zoomBy(steps: int): void {
        root.setZoom(Math.round(Config.editorZoom / 10) * 10 + steps * 10);
    }

    property Kirigami.Action zoomIn: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Zoom In")
        icon.name: "zoom-in"
        shortcut: StandardKey.ZoomIn
        enabled: Config.editorZoom < 300
        onTriggered: root.zoomBy(1)
    }

    property Kirigami.Action zoomOut: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Zoom Out")
        icon.name: "zoom-out"
        shortcut: StandardKey.ZoomOut
        enabled: Config.editorZoom > 50
        onTriggered: root.zoomBy(-1)
    }

    property Kirigami.Action zoomReset: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu %1 is the current zoom percentage", "Reset Zoom (%1%)", Config.editorZoom)
        icon.name: "zoom-original"
        shortcut: "Ctrl+0"
        enabled: Config.editorZoom !== 100
        onTriggered: root.setZoom(100)
    }

    // Ctrl+= zooms in too, so Shift is not needed for "+" on most layouts.
    property Shortcut zoomInAlt: Shortcut {
        sequence: "Ctrl+="
        onActivated: root.zoomBy(1)
    }

    property Kirigami.Action expandAll: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Expand All Folders")
        icon.name: "expand-all"
        enabled: root.hasNotebook
        onTriggered: root.notesPage()?.setAllExpanded(true)
    }

    property Kirigami.Action collapseAll: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Collapse All Folders")
        icon.name: "collapse-all"
        enabled: root.hasNotebook
        onTriggered: root.notesPage()?.setAllExpanded(false)
    }

    property Kirigami.Action sourceMode: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Markdown Source")
        icon.name: "code-context"
        checkable: true
        checked: NavigationController.sourceMode
        enabled: root.hasNote
        onTriggered: NavigationController.sourceMode = !NavigationController.sourceMode
    }

    property Kirigami.Action fullScreen: Kirigami.Action {
        text: root.window.visibility === Window.FullScreen ? KI18n.i18nc("@action:inmenu", "Exit Full Screen Mode") : KI18n.i18nc("@action:inmenu", "Full Screen Mode")
        icon.name: root.window.visibility === Window.FullScreen ? "view-restore" : "view-fullscreen"
        shortcut: StandardKey.FullScreen
        onTriggered: root.window.visibility === Window.FullScreen ? root.window.showNormal() : root.window.showFullScreen()
    }

    // Settings

    property Kirigami.Action showMenubar: Kirigami.Action {
        text: KI18n.i18nc("@action:inmenu", "Show Menubar")
        icon.name: "show-menu"
        checkable: true
        checked: Config.showMenubar
        shortcut: "Ctrl+M"
        onTriggered: {
            root.toggleConfig("showMenubar");
            if (!Config.showMenubar) {
                root.window.showPassiveNotification(KI18n.i18nc("@info", "Press Ctrl+M to show the menu bar again."));
            }
        }
    }
}
