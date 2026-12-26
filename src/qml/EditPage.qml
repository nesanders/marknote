// SPDX-FileCopyrightText: 2026 Siddharth Chopra <contact.sid.chopra@gmail.com>
// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

pragma ComponentBehavior: Bound

import QtQuick

import QtQuick.Effects
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts

import org.kde.kirigami as Kirigami
import org.kde.marknote
import org.kde.marknote.settings
import org.kde.ki18n

Kirigami.Page {
    id: root

    readonly property bool isWideScreen: !!mainWindow?.isWideScreen

    property bool init: false

    property string noteFullPath: NavigationController.noteFullPath
    property string noteName: NavigationController.noteName

    readonly property var mainWindow: singleDocumentMode ? (ApplicationWindow.window as MainEditor) : (ApplicationWindow.window as Main)
    property bool singleDocumentMode: ApplicationWindow.window ? !("currentDocument" in ApplicationWindow.window) : false

    property string oldPath: ''
    // The open note is in an encrypted notebook that is locked: show the
    // unlock form instead of the (empty) editor.
    readonly property bool noteLocked: Vaults.revision >= 0 && root.noteFullPath.toString().length > 0 && Vaults.isLocked(root.noteFullPath)
    /// The words of the note (-1: not known) and of what is selected, for the strip above it.
    property int wordCount: -1
    property int selectedWordCount: 0

    property bool saved: true
    /// The note was deleted: what the editor still holds goes with it.
    property bool discard: false
    property bool canFitToolbar: true

    readonly property alias copyMessage: copyMessage
    required property var document
    property alias searchBar: searchBar 
    property TocDrawer tocDrawer: null
    readonly property Kirigami.PageRow pageStack: (ApplicationWindow.window as Kirigami.ApplicationWindow)?.pageStack ?? null
    property TextFieldContextMenu textFieldContextMenu

    property bool mobileToolBarHidden: true
    property real mobileToolBarHeight: 0

    property bool supportsToc: false
    property bool isTocOpened: false

    required property Component contentComponent
    readonly property Item mainContentItem: contentLoader.item

    background: Item { }

    Shortcut {
        sequence: StandardKey.Find
        enabled: root.visible
        onActivated: root.openSearch()
    }

    Shortcut {
        sequence: StandardKey.Replace
        enabled: root.visible
        onActivated: root.openReplace()
    }

    onWidthChanged: {
        // 30 grid units gives enough room for the 15-unit drawer + 15 units of text
        // Have nothing to do in the source mode
        if (!NavigationController.sourceMode &&
            root.tocDrawer && root.tocDrawer.opened &&
            width < (root.tocDrawer.width + Kirigami.Units.gridUnit * 15)) {
            root.tocDrawer.close()
            }
    }

    function toggleToc(): void {
        if (root.tocDrawer) {
            if (root.tocDrawer.opened) {
                root.tocDrawer.pinned = false
                root.tocDrawer.close();
            } else {
                root.tocDrawer.pinned = true
                root.tocDrawer.open();

            }
        }
    }

    function openSearch(): void {
        if (searchBar) {
            searchBar.isSearchOpen = true;
            if (searchField) {
                let selText = "";
                let activeItem = root.Window.activeFocusItem;
                if (activeItem && activeItem.selectedText) {
                    selText = activeItem.selectedText;
                }
                if (selText.length > 0) {
                    // Strip out any carriage returns/newlines
                    searchField.text = selText.replace(/[\r\n]+/g, " ").trim();
                }

                // Ensure focus happens slightly after
                // the state change triggers the layout update
                Qt.callLater(function() {
                    searchField.forceActiveFocus();
                    searchField.selectAll();
                });
            }
        }
    }

    function closeSearch(): void {
        if (searchBar) {
            searchBar.isSearchOpen = false;
            searchBar.isReplaceVisible = false;
            searchField.text = "";
            if (root.document) {
                root.document.clearSearch();
            }
        }
    }

    /// Why the note could not be written, while that is so. Tried again until it works.
    property string saveError: ""
    /// When the first edit not saved yet was made.
    property double unsavedSince: 0

    /// Write the open note now, including text still being typed.
    function saveNow(): bool {
        const area = root["activeTextArea"];
        if (area && typeof area.flushTimer === "function") {
            area.flushTimer();
        }
        autosave.stop();
        // (To the file it was loaded from: the page can outlive the note it edits.)
        if (root.document && root.document.fileUrl.toString().length > 0) {
            root.saved = root.document.saveAs(root.document.fileUrl);
        }
        root.unsavedSince = 0;
        if (root.saved) {
            root.saveError = "";
        }
        return root.saved;
    }

    /// The note was changed: save it once there is a pause, or after a while without one.
    function edited(): void {
        root.saved = false;
        const now = Date.now();
        if (root.unsavedSince === 0) {
            root.unsavedSince = now;
        }
        autosave.interval = Math.max(1, Math.min(1000, root.unsavedSince + 10000 - now));
        autosave.restart();
    }

    /// The page goes, or shows another note: nothing of this one is left behind.
    function leaveNote(): void {
        if (!root.discard && !root.saveNow() && typeof root.document.keepUnsaved === "function") {
            root.document.keepUnsaved();
        }
        root.saveError = "";
    }

    Timer {
        id: autosave
        interval: 1000
        onTriggered: root.saveNow()
    }

    Timer {
        interval: 5000
        repeat: true
        running: root.saveError.length > 0
        onTriggered: root.saveNow()
    }

    function loadNote(): void {
        if (!root.visible){
            return;
        }
        if (root.oldPath.length > 0) {
            root.leaveNote();
        }
        if (root.noteFullPath.toString().length > 0) {
            root.document.load(root.noteFullPath);
            root.discard = false;
            root.saved = true;
        }

        root.oldPath = root.noteFullPath;
    }

    /// The page was made ahead of time (Main.sparePage) and is shown now, for the open note.
    function shown(): void {
        root.loadNote();
        root.updateSyncBanner(null);
    }

    Layout.fillWidth: true

    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    bottomPadding: 0
    leftPadding: 0
    rightPadding: 0
    topPadding: 0

    function toggleSearch(): void
    {
        if (searchBar.isSearchOpen) {
            root.closeSearch()
        } else {
            root.openSearch()
        }
    }

    // Whether Replace works on this page itself (the block editor replaces in
    // the text people see: RichDocumentHandler.replaceRequested), rather than
    // switching to the Markdown source.
    property bool replacesInPlace: false

    function openReplace(): void {
        if (!NavigationController.sourceMode && !root.replacesInPlace) {
            root.forceActiveFocus();
            root.saveNow();
            NavigationController.openReplaceOnSourceMode = true;
            if (searchField && searchField.text.length > 0) {
                NavigationController.initialSearchText = searchField.text;
            } else {
                let selText = "";
                let activeItem = root.Window.activeFocusItem;
                if (activeItem && activeItem.selectedText) {
                    selText = activeItem.selectedText;
                }
                if (selText.length > 0) {
                    NavigationController.initialSearchText = selText.replace(/[\r\n]+/g, " ").trim();
                }
            }
            NavigationController.sourceMode = true;
            return;
        }

        searchBar.isSearchOpen = true;
        searchBar.isReplaceVisible = true;

        if (searchField && searchField.text.length === 0) {
            let selText = "";
            let activeItem = root.Window.activeFocusItem;
            if (activeItem && activeItem.selectedText) {
                selText = activeItem.selectedText;
            }
            if (selText.length > 0) {
                searchField.text = selText.replace(/[\r\n]+/g, " ").trim();
            }
        }

        Qt.callLater(function() {
            if (searchField && searchField.text.length > 0 && replaceField) {
                replaceField.forceActiveFocus();
                replaceField.selectAll();
            } else if (searchField) {
                searchField.forceActiveFocus();
                searchField.selectAll();
            }
        });
    }

    function toggleReplace(): void {
        if (!NavigationController.sourceMode && !root.replacesInPlace) {
            root.openReplace();
            return;
        }

        searchBar.isReplaceVisible = !searchBar.isReplaceVisible

        if (!searchBar.isSearchOpen) {
            root.openSearch()
        } else {
            searchBar.isReplaceVisible ? replaceField.forceActiveFocus() : searchField.forceActiveFocus()
        }
    }

    titleDelegate: RowLayout {
        visible: root.noteName
        Layout.fillWidth: true
        spacing: 0

        RowLayout {
            id: leftHeaderGroup
            Layout.alignment: Qt.AlignLeft

            ToolButton {
                id: undoButton
                action: EditorActions.undoAction
                display: AbstractButton.IconOnly
                visible: root.canFitToolbar

                ToolTip.text: action.text
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: redoButton
                action: EditorActions.redoAction
                display: AbstractButton.IconOnly
                visible: root.canFitToolbar

                ToolTip.text: action.text
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }
        }

        Item {
            visible: root.isWideScreen
            Layout.preferredWidth: rightHeaderGroup.width - leftHeaderGroup.width
        }

        Item {
            Layout.fillWidth: true
        }

        RowLayout {
            id: centerHeaderGroup
            Layout.alignment: Qt.AlignCenter
            Layout.fillWidth: true

            Rectangle {
                id: saveDot
                color: Kirigami.Theme.textColor
                Layout.preferredHeight: 5
                Layout.preferredWidth: 5
                radius: Kirigami.Units.cornerRadius
                scale: root.saved ? 0 : 1

                Behavior on scale {
                    NumberAnimation {
                        duration: Kirigami.Units.shortDuration * 2
                        easing.type: Easing.InOutQuart
                    }
                }
            }

            Kirigami.Heading {
                text: root.noteName
                textFormat: Text.PlainText
                elide: Text.ElideRight
                wrapMode: Text.NoWrap
                horizontalAlignment: Text.AlignHCenter

                Layout.rightMargin: Kirigami.Units.mediumSpacing
                Layout.leftMargin: Kirigami.Units.mediumSpacing

            }

            Item {
                width: saveDot.preferredWidth
            }
        }

        Item {
            Layout.fillWidth: true
        }

        RowLayout {
            id: rightHeaderGroup
            Layout.alignment: Qt.AlignRight

            // Editing, Suggesting or Viewing, like Google Docs (EditorActions.mode).
            ToolButton {
                id: editorModeButton

                readonly property var modes: [
                    { mode: "editing", icon: "document-edit", label: KI18n.i18nc("@item:inmenu editor mode", "Editing"),
                      tip: KI18n.i18nc("@info:tooltip", "Editing mode"), hint: KI18n.i18nc("@info", "Edit the note directly") },
                    { mode: "suggesting", icon: "document-edit-sign", label: KI18n.i18nc("@item:inmenu editor mode", "Suggesting"),
                      tip: KI18n.i18nc("@info:tooltip", "Suggesting mode (Ctrl+Alt+Shift+S)"), hint: KI18n.i18nc("@info", "Edits become suggestions") },
                    { mode: "viewing", icon: "view-visible", label: KI18n.i18nc("@item:inmenu editor mode", "Viewing"),
                      tip: KI18n.i18nc("@info:tooltip", "Viewing mode"), hint: KI18n.i18nc("@info", "Read without changing anything") }
                ]
                readonly property var current: modes.find(m => m.mode === EditorActions.mode) ?? modes[0]

                visible: !NavigationController.sourceMode
                text: current.label
                icon.name: current.icon
                down: modeMenu.opened || pressed
                focusPolicy: Qt.NoFocus
                Accessible.role: Accessible.ButtonMenu
                display: root.isWideScreen ? AbstractButton.TextBesideIcon : AbstractButton.IconOnly
                onClicked: modeMenu.popup(editorModeButton, 0, editorModeButton.height)

                ToolTip.text: current.tip
                ToolTip.visible: hovered && !modeMenu.opened
                ToolTip.delay: Kirigami.Units.toolTipDelay

                Menu {
                    id: modeMenu
                    Repeater {
                        model: editorModeButton.modes
                        delegate: MenuItem {
                            required property var modelData
                            text: modelData.label
                            icon.name: modelData.icon
                            checkable: true
                            autoExclusive: true
                            checked: EditorActions.mode === modelData.mode
                            ToolTip.text: modelData.hint
                            ToolTip.visible: hovered
                            ToolTip.delay: Kirigami.Units.toolTipDelay
                            onTriggered: EditorActions.mode = modelData.mode
                        }
                    }
                }
            }

            ToolButton {
                id: searchButton
                icon.name: "search"
                text: KI18n.i18nc("@action:button", "Search Note")
                display: AbstractButton.IconOnly
                visible: true
                checkable: true
                checked: root.searchBar.isSearchOpen
                onClicked: root.toggleSearch()

                ToolTip.text: KI18n.i18nc("@info:tooltip", "Search in Note")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: noteStyleMenuButton

                text: KI18n.i18nc("@action:button", "Text Size and Style")
                icon.name: "font"
                display: AbstractButton.IconOnly
                checkable: true
                checked: noteStyleMenu.opened
                onClicked: noteStyleMenu.open()

                ToolTip.text: text
                ToolTip.visible: hovered && !noteStyleMenu.opened
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: fillWindowButton

                ToolTip.delay: Kirigami.Units.toolTipDelay
                ToolTip.text: text
                ToolTip.visible: hovered
                checkable: true
                checked: Config.fillWindow
                display: AbstractButton.IconOnly
                icon.name: "view-fullscreen"
                text: KI18n.i18n("Focus Mode")
                visible: (root.isWideScreen || Config.fillWindow) && !root.singleDocumentMode && !Kirigami.Settings.isMobile

                onClicked: Config.fillWindow = !Config.fillWindow
            }

            ToolButton {
                id: exitFullscreenButton

                visible: root.Window.window.visibility === Window.FullScreen
                icon.name: "window-restore-symbolic"
                text: KI18n.i18nc("@action:menu", "Exit Full Screen")
                display: AbstractButton.IconOnly
                checkable: true
                checked: true
                onClicked: root.Window.window.showNormal()

                ToolTip.text: text
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            ToolButton {
                id: modeButton

                ToolTip.delay: Kirigami.Units.toolTipDelay
                ToolTip.text: NavigationController.sourceMode ? KI18n.i18nc("@info:tooltip", "Back to the formatted editor") : KI18n.i18nc("@info:tooltip", "Show the Markdown source")
                ToolTip.visible: hovered

                icon.name: "code-context-symbolic"
                checkable: true
                checked: NavigationController.sourceMode
                text: KI18n.i18n("Source View")
                display: AbstractButton.IconOnly

                onClicked: {
                    root.saveNow();
                    NavigationController.sourceMode = !NavigationController.sourceMode
                }
            }
        }
    }

    Shortcut {
        sequence: "Ctrl+T"
        enabled: root.supportsToc
        onActivated: root.toggleToc()
    }
    header: ColumnLayout {

        spacing: 0

        ToolBar {
            id: searchBar


            property bool isSearchOpen: false
            property bool isReplaceVisible: false

            visible: isSearchOpen || opacity > 0
            opacity: isSearchOpen ? 1.0 : 0.0
            Behavior on opacity {
                NumberAnimation { duration: Kirigami.Units.shortDuration * 2}
            }

            Layout.preferredHeight: isSearchOpen ? implicitHeight : 0
            Behavior on Layout.preferredHeight {
                NumberAnimation {
                    duration: Kirigami.Units.shortDuration * 2
                    easing.type: Easing.InOutQuad
                }
            }

            clip: true

            Layout.fillWidth: true

            Kirigami.Theme.colorSet: Kirigami.Theme.Window
            Kirigami.Theme.inherit: false

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                RowLayout {
                    id: searchBarLayout
                    spacing: Kirigami.Units.smallSpacing

                    Kirigami.SearchField {
                        id: searchField
                        focusSequences: []
                        Layout.fillWidth: true
                        placeholderText: KI18n.i18n("Find text…")
                        onTextChanged: {
                            // Strip out any carriage returns/newlines
                            const cleanText = text.replace(/[\r\n]+/g, "").trim();

                            if (cleanText.length > 0) {
                                root.document.findText(cleanText);
                            } else {
                                root.document.clearSearch();
                                // textArea.deselect();
                            }
                        }
                        Keys.onShortcutOverride: (event) => {
                            if (event.key === Qt.Key_Escape || event.matches(StandardKey.Find)) {
                                event.accepted = true;
                            }
                        }

                        Keys.onPressed: (event) => {
                            if (event.matches(StandardKey.Find)) {
                                root.closeSearch();
                                event.accepted = true;
                            }
                        }
                        Keys.onReturnPressed: root.document.findNext()
                        Keys.onEscapePressed: {
                            root.closeSearch();
                        }
                    }

                    Kirigami.Separator {
                        Layout.fillHeight: true
                    }

                    ToolButton {
                        icon.name: "go-up"
                        text: KI18n.i18n("Previous")
                        display: AbstractButton.IconOnly
                        onClicked: root.document.findPrevious()
                        enabled: root.document.searchMatchCount > 0

                        ToolTip.text: text
                        ToolTip.visible: hovered
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                        Shortcut {
                            sequence: StandardKey.FindPrevious
                            onActivated: root.document.findPrevious()
                        }
                    }

                    ToolButton {
                        icon.name: "go-down"
                        text: KI18n.i18n("Next")
                        display: AbstractButton.IconOnly
                        onClicked: root.document.findNext()
                        enabled: root.document.searchMatchCount > 0

                        ToolTip.text: text
                        ToolTip.visible: hovered
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                        Shortcut {
                            sequence: StandardKey.FindNext
                            onActivated: root.document.findNext()
                        }
                    }

                    Label {
                        text: {
                            if (searchField.text.trim().length === 0) {
                                return "";
                            }
                            if (root.document.searchMatchCount === 0) {
                                return KI18n.i18n("No matches");
                            }
                            return KI18n.i18n("%1/%2", root.document.searchCurrentMatch + 1, root.document.searchMatchCount);
                        }
                        Layout.minimumWidth: Kirigami.Units.gridUnit * 4
                    }

                    Kirigami.Separator {
                        Layout.fillHeight: true
                    }

                    ToolButton {
                        id: replaceToggleButton
                        icon.name: searchBar.isReplaceVisible ? "arrow-up" : "edit-find-replace-symbolic"
                        text: KI18n.i18n("Replace")
                        display: AbstractButton.IconOnly
                        onClicked: root.toggleReplace()

                        ToolTip.text: text
                        ToolTip.visible: hovered
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                    }

                    ToolButton {
                        id: closeButton
                        icon.name: "dialog-close"
                        text: KI18n.i18n("Close")
                        display: AbstractButton.IconOnly
                        onClicked: {
                            root.closeSearch()
                        }

                        ToolTip.text: text
                        ToolTip.visible: hovered
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                }

                // Replace bar
                RowLayout {
                    id: replaceBarLayout
                    spacing: Kirigami.Units.smallSpacing
                    visible: searchBar.isReplaceVisible
                    Layout.fillWidth: true

                    TextField {
                        id: replaceField
                        Layout.fillWidth: true
                        placeholderText: KI18n.i18n("Replace with…")
                        Keys.onShortcutOverride: (event)=> event.accepted = (event.key === Qt.Key_Escape)
                        Keys.onReturnPressed: (event) => {
                            if (event.modifiers & Qt.ControlModifier) {
                                const count = root.document.replaceAll(replaceField.text);
                                replaceMessage.text = KI18n.i18ncp("@info:status", "Replaced %1 occurrence", "Replaced %1 occurrences", count);
                                replaceMessage.visible = true;
                            } else {
                                root.document.replaceCurrent(replaceField.text);
                            }

                            searchField.forceActiveFocus();
                            searchField.selectAll();
                        }
                        Keys.onEscapePressed: {
                            replaceField.text = ""
                            searchBar.isSearchOpen = true;
                            searchBar.isReplaceVisible = false;
                            searchField.forceActiveFocus();
                            searchField.selectAll();
                        }
                    }

                    Kirigami.Separator {
                        Layout.fillHeight: true
                    }

                    ToolButton {
                        icon.name: "document-swap"
                        text: KI18n.i18n("Replace")
                        display: AbstractButton.IconOnly
                        onClicked: root.document.replaceCurrent(replaceField.text)
                        enabled: root.document.searchMatchCount > 0

                        ToolTip.text: text
                        ToolTip.visible: hovered
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                    }

                    ToolButton {
                        icon.name: "view-refresh"
                        text: KI18n.i18n("Replace All")
                        display: AbstractButton.IconOnly
                        onClicked: {
                            const count = root.document.replaceAll(replaceField.text);
                            replaceMessage.text = KI18n.i18ncp("@info:status", "Replaced %1 occurrence", "Replaced %1 occurrences", count);
                            replaceMessage.visible = true;
                        }
                        enabled: root.document.searchMatchCount > 0

                        ToolTip.text: text
                        ToolTip.visible: hovered
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                    }

                    Label {
                        text: {
                            if (root.document.searchMatchCount === 0) {
                                return KI18n.i18n("No matches");
                            }
                            return KI18n.i18n("%1/%2", root.document.searchCurrentMatch + 1, root.document.searchMatchCount);
                        }
                        Layout.minimumWidth: Kirigami.Units.gridUnit * 4
                    }

                    Kirigami.Separator {
                        Layout.fillHeight: true
                    }

                    // Spacer to align with replace toggle button
                    Item {
                        Layout.preferredWidth: replaceToggleButton.width
                    }

                    Item {
                        Layout.preferredWidth: closeButton.width
                    }
                }
            }
        }

        // Suggesting mode (docs/review.md): say so while it is on.
        Kirigami.InlineMessage {
            id: suggestingMessage
            type: Kirigami.MessageType.Positive
            position: Kirigami.InlineMessage.Position.Header
            Layout.fillWidth: true
            visible: EditorActions.suggesting && !NavigationController.sourceMode
            icon.name: "document-edit-sign"
            text: KI18n.i18nc("@info", "Suggesting: your edits become suggestions by %1 that others can accept or reject.", ReviewHelper.authorName())
            actions: [
                Kirigami.Action {
                    text: KI18n.i18nc("@action:button", "Back to Editing")
                    icon.name: "document-edit"
                    onTriggered: EditorActions.mode = "editing"
                }
            ]
        }

        Kirigami.InlineMessage {
            id: replaceMessage

            type: Kirigami.MessageType.Positive
            position: Kirigami.InlineMessage.Position.Header
            showCloseButton: true

            Layout.fillWidth: true

            visible: false

            Timer {
                id: replaceMessageTimer
                interval: 3000
                onTriggered: replaceMessage.visible = false
            }

            onVisibleChanged: {
                if (visible) {
                    replaceMessageTimer.restart();
                }
            }
        }

        Kirigami.InlineMessage {
            id: copyMessage

            text: KI18n.i18nc("@info:status", "The note has been copied to the clipboard.")
            position: Kirigami.InlineMessage.Position.Header
            type: Kirigami.MessageType.Positive
            visible: false
            showCloseButton: true

            Layout.fillWidth: true

            Timer {
                id: copyMessageTimer
                interval: 3000
                onTriggered: copyMessage.visible = false
            }

            onVisibleChanged: {
                if (visible) {
                    copyMessageTimer.restart();
                }
            }
        }
    }

    NoteStyleMenu {
        id: noteStyleMenu
        leftMargin: parent.width - width - Kirigami.Units.gridUnit * 1
        bottomMargin: parent.height - height - Kirigami.Units.gridUnit * 3
    }

    // ---- Changes that came in by sync -------------------------------------
    property string syncBannerText: ""
    property string syncBannerCopy: "" // notebook-relative path of a conflict copy
    property bool syncBannerWarning: false

    function notebookRelative(file: string): string {
        const nb = NavigationController.notebookPath.replace(/^file:\/\//, "").replace(/\/+$/, "");
        const path = decodeURIComponent(file.replace(/^file:\/\//, ""));
        return path.startsWith(nb + "/") ? path.substring(nb.length + 1) : "";
    }

    /// Show what sync did to the open note (since @p since, or the newest change if it is unseen).
    function updateSyncBanner(since: var): void {
        const rel = root.notebookRelative(root.noteFullPath.toString());
        if (rel.length === 0) {
            return;
        }
        const nb = NavigationController.notebookPath;
        const unseen = SyncManager.isUnseen(root.noteFullPath.toString());
        if (!since && !unseen) {
            return;
        }
        const where = SyncManager.status(nb).destination || KI18n.i18nc("@info sync destination", "the sync folder");
        for (const e of SyncManager.activity(nb, 200)) {
            if (e.path !== rel && e.copy !== rel) {
                continue;
            }
            if (since && e.time < since) {
                break;
            }
            const when = e.time.toLocaleString(Qt.locale(), Locale.ShortFormat);
            if (e.kind === "conflict" && e.path === rel) {
                root.syncBannerWarning = true;
                root.syncBannerCopy = e.copyExists ? e.copy : "";
                root.syncBannerText = KI18n.i18nc("@info %1 destination, %2 date", "This note was also changed on another device. Your version stays here; the version from %1 was saved as a separate note (%2).", where, when);
                break;
            }
            if (e.kind === "conflict" && e.copy === rel) {
                root.syncBannerWarning = true;
                root.syncBannerCopy = "";
                root.syncBannerText = KI18n.i18nc("@info %1 destination, %2 date", "This is the other device's version of “%1”, kept from %2 because both versions changed (%3).", e.path.replace(/\.md$/, ""), where, when);
                break;
            }
            if (e.kind === "received") {
                root.syncBannerWarning = false;
                root.syncBannerCopy = "";
                root.syncBannerText = KI18n.i18nc("@info %1 destination, %2 date", "Updated from %1 (%2).", where, when);
                break;
            }
        }
        SyncManager.markSeen(root.noteFullPath.toString());
    }

    property var syncStarted: null
    Connections {
        target: SyncManager
        function onAboutToSync(notebookPath: string): void {
            root.syncStarted = new Date();
        }
        function onSyncFinished(notebookPath: string, ok: bool, summary: string, errors: list<string>, background: bool, received: int): void {
            if (received > 0 && root.syncStarted) {
                root.updateSyncBanner(new Date(root.syncStarted.getTime() - 1000));
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: 0
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            Layout.rightMargin: root.supportsToc ? Kirigami.Units.gridUnit * 2.5 : Kirigami.Units.smallSpacing
            visible: root.saveError.length > 0 && !root.noteLocked
            type: Kirigami.MessageType.Error
            text: KI18n.i18nc("@info %1 the reason", "This note is not saved: %1 Trying again every few seconds; your text stays here meanwhile.", root.saveError)
        }
        Kirigami.InlineMessage {
            id: syncBanner
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            // Leave room for the table-of-contents handle at the top right.
            Layout.rightMargin: root.supportsToc ? Kirigami.Units.gridUnit * 2.5 : Kirigami.Units.smallSpacing
            visible: root.syncBannerText.length > 0 && !root.noteLocked
            type: root.syncBannerWarning ? Kirigami.MessageType.Warning : Kirigami.MessageType.Information
            icon.name: root.syncBannerWarning ? "data-warning" : "folder-cloud"
            text: root.syncBannerText
            actions: [
                Kirigami.Action {
                    visible: root.syncBannerCopy.length > 0
                    text: KI18n.i18nc("@action:button", "Open Other Version")
                    icon.name: "document-open"
                    onTriggered: {
                        const copy = root.syncBannerCopy;
                        root.syncBannerText = "";
                        NavigationController.notePath = copy;
                    }
                },
                Kirigami.Action {
                    text: KI18n.i18nc("@action:button", "Dismiss")
                    icon.name: "dialog-close"
                    onTriggered: root.syncBannerText = ""
                }
            ]
        }
        Kirigami.PlaceholderMessage {
            id: lockedMessage
            visible: root.noteLocked
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Kirigami.Units.gridUnit * 2
            icon.name: "object-locked"
            text: KI18n.i18nc("@info:placeholder", "This note is encrypted")
            explanation: KI18n.i18nc("@info:placeholder", "Unlock the notebook to read and edit it.")

            UnlockForm {
                id: unlockForm
                Layout.alignment: Qt.AlignHCenter
                Layout.fillWidth: false
                Layout.preferredWidth: Kirigami.Units.gridUnit * 20
                Layout.maximumWidth: Math.min(lockedMessage.width, Kirigami.Units.gridUnit * 20)
                notebookPath: root.noteFullPath.toString()
            }
            onVisibleChanged: if (visible) Qt.callLater(unlockForm.focusField)
        }
        NoteMetaStrip {
            Layout.fillWidth: true
            visible: !root.noteLocked && !NavigationController.sourceMode && root.document && root.document.fileUrl.toString().length > 0
            noteUrl: root.document ? root.document.fileUrl : ""
            words: root.wordCount
            selectedWords: root.selectedWordCount
            z: 2
        }
        Loader {
            id: contentLoader
            visible: !root.noteLocked
            Layout.fillWidth: true
            Layout.fillHeight: true
            // Scrolled blocks must stay below the metadata strip, never on top of it.
            clip: true
            sourceComponent: root.contentComponent

            // Ctrl + mouse wheel zooms the note. Sits above the content so it sees the
            // wheel event first; without Ctrl the event falls through and scrolls as usual.
            Item {
                anchors.fill: parent
                z: 1000

                WheelHandler {
                    acceptedModifiers: Qt.ControlModifier
                    target: null
                    property real pending: 0
                    onWheel: (event) => {
                        pending += event.angleDelta.y;
                        const steps = Math.trunc(pending / 120);
                        if (steps !== 0) {
                            pending -= steps * 120;
                            root.ApplicationWindow.window.appActions.zoomBy(steps);
                        }
                        event.accepted = true;
                    }
                }
            }

            // Brief zoom level indicator.
            Label {
                id: zoomIndicator
                z: 1001
                anchors.centerIn: parent
                text: KI18n.i18nc("@info zoom level", "%1%", Config.editorZoom)
                font.pointSize: Kirigami.Theme.defaultFont.pointSize * 1.6
                padding: Kirigami.Units.largeSpacing
                opacity: 0
                visible: opacity > 0
                background: Rectangle {
                    radius: Kirigami.Units.cornerRadius
                    color: Kirigami.Theme.backgroundColor
                    border.color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.2)
                    opacity: 0.95
                }
                SequentialAnimation {
                    id: zoomIndicatorAnimation
                    PropertyAction { target: zoomIndicator; property: "opacity"; value: 1 }
                    PauseAnimation { duration: 700 }
                    NumberAnimation { target: zoomIndicator; property: "opacity"; to: 0; duration: Kirigami.Units.longDuration }
                }
                Connections {
                    target: Config
                    function onEditorZoomChanged(): void {
                        if (root.visible) {
                            zoomIndicatorAnimation.restart();
                        }
                    }
                }
            }
        }
    }

    Component.onCompleted: {
        loadNote();
        init = true;
        root.updateSyncBanner(null);

        if (NavigationController.openReplaceOnSourceMode && NavigationController.sourceMode) {
            NavigationController.openReplaceOnSourceMode = false;
            if (NavigationController.initialSearchText.length > 0) {
                searchField.text = NavigationController.initialSearchText;
                NavigationController.initialSearchText = "";
            }
            Qt.callLater(function() {
                root.openReplace();
            });
        }
    }

    onDocumentChanged: {
        if (document && init) {
            loadNote();
            if (root.mainWindow) {
                root.mainWindow.currentDocument = root.document;
            }
        }
    }

    onVisibleChanged: {
        if (!ApplicationWindow.window) {
            return;
        }

        if (!root.mainWindow) {
            return; // Safely exit if this isn't the Main window
        }

        if (visible) {
            root.mainWindow.currentDocument = root.document
        } else if (mainWindow.currentDocument === root.document) {
            root.mainWindow.currentDocument = null
        }
    }

    Component.onDestruction: {
        if (root.mainWindow && root.mainWindow.currentDocument === root.document) {
            root.mainWindow.currentDocument = null
        }
    }

    Connections {
        target: Vaults
        // Locking: write pending edits while the key is still there. The
        // document handlers then drop the plaintext themselves.
        function onAboutToLock(notebook: string): void {
            root.saveNow();
        }
    }

    // Unlocked: open the note for real.
    onNoteLockedChanged: {
        if (!root.noteLocked && root.document && root.noteFullPath.toString().length > 0) {
            root.document.reloadFiles([Qt.url(root.noteFullPath)]);
            root.saved = true;
        }
    }

    Connections {
        target: SyncManager
        // Sync reads files from disk: write pending edits first…
        function onAboutToSync(notebookPath: string): void {
            root.saveNow(); // with the text still being typed
        }
        // …and show what it brought in (merged with edits typed meanwhile).
        function onFilesChanged(fileUrls: list<url>, filePaths: list<string>): void {
            if (root.document) {
                root.document.reloadFiles(fileUrls);
            }
        }
    }

    Connections {
        target: root.document
        ignoreUnknownSignals: true
        function onError(message: string): void {
            root.saveError = message.length > 0 ? message : KI18n.i18nc("@info", "The file could not be written.");
        }
        function onExternalChangesMerged(conflictCopy: string): void {
            if (conflictCopy.length > 0) {
                // (It stays until it is closed: whoever is typing does not look for a short message.)
                const name = conflictCopy.split("/").pop().replace(/\.md$/, "");
                root.syncBannerWarning = true;
                root.syncBannerCopy = conflictCopy.startsWith(NavigationController.notebookPath + "/") ? conflictCopy.substring(NavigationController.notebookPath.length + 1) : "";
                root.syncBannerText = KI18n.i18nc("@info %1 a note", "This note was also changed on another device while you were typing. Your version stays here; the other one was saved as “%1”.", name);
            } else {
                applicationWindow().showPassiveNotification(KI18n.i18nc("@info", "Changes from another device were merged into this note."));
            }
        }
    }

    // A link to something else than a web page (CommandManager::opensWithoutAsking).
    Connections {
        target: CommandManager
        function onLinkNeedsConfirmation(address: string, scheme: string): void {
            linkDialog.address = address;
            linkDialog.scheme = scheme;
            alwaysOpen.checked = false;
            linkDialog.open();
        }
    }
    Kirigami.PromptDialog {
        id: linkDialog
        property string address: ""
        property string scheme: ""
        title: KI18n.i18nc("@title:dialog", "Open This Link?")
        subtitle: scheme.length > 0 ? KI18n.i18nc("@info", "It is not a web page: another app on this computer opens it. Only open it if you know where it comes from.")
                                    : KI18n.i18nc("@info", "It is a program, or a file that Marknote cannot look at. Only open it if you know where it comes from.")
        standardButtons: Kirigami.Dialog.Open | Kirigami.Dialog.Cancel
        onAccepted: CommandManager.openLink(address, alwaysOpen.checked && scheme.length > 0)
        ColumnLayout {
            spacing: Kirigami.Units.largeSpacing
            Label {
                Layout.fillWidth: true
                text: linkDialog.address
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
                maximumLineCount: 6
                elide: Text.ElideRight
                font.family: "monospace"
            }
            CheckBox {
                id: alwaysOpen
                Layout.fillWidth: true
                visible: linkDialog.scheme.length > 0
                text: KI18n.i18nc("@option:check %1 the kind of a link, such as zotero", "Open “%1” links without asking", linkDialog.scheme)
            }
        }
    }

    // Moving notes and converting image links rewrite note files on disk.
    property var rewrittenNotes: []
    Connections {
        target: NoteMetadata
        function onAboutToRewriteNotes(): void {
            root.saveNow(); // with the text still being typed
        }
        function onNotesRewritten(notes: list<url>): void {
            root.rewrittenNotes = notes.map(u => u.toString());
            if (root.document) {
                root.document.reloadFiles(notes);
            }
        }
    }

    Connections {
        target: NavigationController
        function onNoteRenamedSignal(oldUrl, newUrl) {
            root.oldPath = newUrl.toString();
            if (root.document) {
                root.document.updateFileUrl(newUrl);
                // A moved note whose links were just rewritten: show the new text.
                if (root.rewrittenNotes.indexOf(newUrl.toString()) !== -1) {
                    root.document.reloadFiles([newUrl]);
                }
            }
            root.rewrittenNotes = [];
        }
    }

    onNoteFullPathChanged: () => {
        root.syncBannerText = "";
        if (!init) {
            return;
        }
        loadNote();
        root.updateSyncBanner(null);
    }
}