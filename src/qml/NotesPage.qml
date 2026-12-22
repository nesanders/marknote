// SPDX-FileCopyrightText: 2023 Mathis Brüchert <mbb@kaidan.im>
// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQml.Models

import org.kde.marknote
import org.kde.marknote.settings
import org.kde.notification
import org.kde.ki18n
import org.kde.kitemmodels 1.0 as KItemModels
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.delegates as Delegates
import org.kde.kirigamiaddons.components as Components
import org.kde.kirigamiaddons.treeview 1.0 as KTreeView

pragma ComponentBehavior: Bound

Kirigami.ScrollablePage {
    id: root

    objectName: "NotesPage"

    readonly property bool isWideScreen: !!_window?.isWideScreen // qmllint disable missing-property
    property color backgroundColor: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.alternateBackgroundColor, 0.6)
    background: Rectangle {color: root.backgroundColor}
    // The rows' colours, worked out once for all of them.
    readonly property color rowTextColor: rowColors.textColor
    readonly property color noteBoxColor: rowColors.boxColor
    readonly property color noteBoxBorder: rowColors.boxBorder
    readonly property string currentSearchText: FilterState.active ? "x" : ""
    property int defaultPlaceholderWidth: notesList.width - (Kirigami.Units.largeSpacing * 4)

    bottomPadding: inlineStatusBar.visible ? inlineStatusBar.effectiveHeight : 0

    property var _window: ApplicationWindow.window
    readonly property Kirigami.PageRow pageStack: (ApplicationWindow.window as Kirigami.ApplicationWindow)?.pageStack ?? null

    readonly property string normRoot: cleanPath(NavigationController.notebookPath)
    readonly property int rootDepth: Math.max(0, (normRoot.match(/\//g) || []).length)
    property bool isTreeExpanded: true

    readonly property string activeAbsolutePath: {
        if (!NavigationController.notePath) return "";
        let rPath = root.normRoot;
        if (!rPath.endsWith("/")) rPath += "/";
        return rPath + NavigationController.notePath;
    }

    /// The path of @p p, a path or an address (which has "%23" for a "#"; the way back: NotesModel.urlOf).
    function cleanPath(p) {
        if (!p) return "";
        let s = p.toString();
        if (s.startsWith("file://")) s = decodeURIComponent(s.substring(7));
        return s.replace(/\/+$/, "");
    }

    function activateItem(index, isExpandable, path) {
        if (isExpandable) {
            pageNotesModel.fetchMore(path)
            notesProxyModel.toggleChildren(index)
        } else {
            let full = cleanPath(path);
            let rPath = root.normRoot;
            if (!rPath.endsWith("/")) rPath += "/";

            if (full.startsWith(rPath)) {
                NavigationController.notePath = full.substring(rPath.length);
            }
        }
    }

    function toggleExpandAll() {
        root.isTreeExpanded = !root.isTreeExpanded;
        if (root.isTreeExpanded) {
            let i = 0;
            let limit = 0;
            // Check rowCount dynamically as the tree grows
            while (i < notesProxyModel.rowCount() && limit < 500) {
                let idx = notesProxyModel.index(i, 0);
                if (notesProxyModel.data(idx, notesProxyModel.KDescendantExpandableRole) &&
                    !notesProxyModel.data(idx, notesProxyModel.KDescendantExpandedRole)) {

                    let p = notesProxyModel.data(idx, NotesModel.Path);
                if (p) pageNotesModel.fetchMore(p);
                notesProxyModel.toggleChildren(i);
                    // Don't increment i;
                    // check the same row (now expanded) to dive into children
                    } else {
                        i++;
                    }
                    limit++;
            }
        } else {
            // Collapse backward to avoid index shifting
            for (let i = notesProxyModel.rowCount() - 1; i >= 0; i--) {
                if (notesProxyModel.data(notesProxyModel.index(i, 0), notesProxyModel.KDescendantExpandedRole)) {
                    notesProxyModel.toggleChildren(i);
                }
            }
        }
    }

    footer: ToolBar {
        id: filterBar
        visible: Config.showFilterBar && NavigationController.notebookPath.length > 0
        position: ToolBar.Footer
        leftPadding: Kirigami.Units.smallSpacing
        rightPadding: Kirigami.Units.smallSpacing

        Connections {
            target: FilterState
            function onFocusRequested(): void {
                filterField.forceActiveFocus();
                filterField.selectAll();
            }
            function onTextChanged(): void {
                if (filterField.text !== FilterState.text) {
                    filterField.text = FilterState.text;
                }
            }
        }

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing

            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Kirigami.SearchField {
                    id: filterField
                    Layout.fillWidth: true
                    focusSequences: []
                    placeholderText: FilterState.searchContents
                        ? KI18n.i18nc("@info:placeholder", "Filter by name or text, or tag:name…")
                        : KI18n.i18nc("@info:placeholder", "Filter by name, or tag:name…")
                    onTextChanged: FilterState.text = text
                    Keys.onEscapePressed: (event) => {
                        if (text.length > 0) {
                            clear();
                        } else {
                            notesList.forceActiveFocus();
                        }
                        event.accepted = true;
                    }
                    Keys.onDownPressed: notesList.forceActiveFocus()
                }

                ToolButton {
                    id: contentsButton
                    icon.name: "document-preview"
                    text: KI18n.i18nc("@action:button search inside note text", "Contents")
                    checkable: true
                    checked: FilterState.searchContents
                    display: root.width > Kirigami.Units.gridUnit * 16 ? AbstractButton.TextBesideIcon : AbstractButton.IconOnly
                    onToggled: FilterState.setSearchContents(checked)
                    ToolTip.visible: hovered
                    ToolTip.text: checked ? KI18n.i18nc("@info:tooltip", "Searching note names and text") : KI18n.i18nc("@info:tooltip", "Also search inside notes")
                    ToolTip.delay: Kirigami.Units.toolTipDelay
                }

                ToolButton {
                    id: tagsButton
                    icon.name: "tag"
                    text: FilterState.tags.length > 0
                        ? KI18n.i18nc("@action:button tag filter with count", "Tags (%1)", FilterState.tags.length)
                        : KI18n.i18nc("@action:button", "Tags")
                    display: root.width > Kirigami.Units.gridUnit * 16 ? AbstractButton.TextBesideIcon : AbstractButton.IconOnly
                    enabled: root.notebookTags.length > 0
                    down: pressed || tagMenu.visible
                    onPressed: tagMenu.popup(tagsButton, 0, -tagMenu.implicitHeight)
                    ToolTip.visible: hovered && display === AbstractButton.IconOnly
                    ToolTip.text: KI18n.i18nc("@info:tooltip", "Filter by tag")
                    ToolTip.delay: Kirigami.Units.toolTipDelay

                    Menu {
                        id: tagMenu
                        Instantiator {
                            model: root.notebookTags
                            delegate: MenuItem {
                                required property var modelData
                                checkable: true
                                checked: FilterState.tags.indexOf(modelData.name) !== -1
                                text: KI18n.i18nc("@action:inmenu tag name and number of notes", "%1 (%2)", modelData.name, modelData.count)
                                onTriggered: FilterState.toggleTag(modelData.name)
                            }
                            onObjectAdded: (index, object) => tagMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => tagMenu.removeItem(object)
                        }
                    }
                }

                ToolButton {
                    icon.name: "dialog-close"
                    text: KI18n.i18nc("@action:button", "Hide Filter Bar")
                    display: AbstractButton.IconOnly
                    onClicked: {
                        FilterState.clear();
                        Config.showFilterBar = false;
                        Config.save();
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: text
                    ToolTip.delay: Kirigami.Units.toolTipDelay
                }
            }

            Flow {
                Layout.fillWidth: true
                visible: FilterState.tags.length > 0
                spacing: Kirigami.Units.smallSpacing

                Repeater {
                    model: FilterState.tags
                    delegate: TagChip {
                        required property string modelData
                        tag: modelData
                        removable: true
                        selected: true
                        onRemoveRequested: FilterState.toggleTag(modelData)
                    }
                }

                RowLayout {
                    visible: FilterState.tags.length > 1
                    spacing: 0
                    Label {
                        text: KI18n.i18nc("@label tag filter match mode", "Match:")
                        rightPadding: Kirigami.Units.smallSpacing
                    }
                    Button {
                        text: KI18n.i18nc("@option:radio tag filter", "All Tags")
                        checkable: true
                        autoExclusive: true
                        checked: !FilterState.matchAny
                        flat: !checked
                        onClicked: FilterState.setMatchAny(false)
                    }
                    Button {
                        text: KI18n.i18nc("@option:radio tag filter", "Any Tag")
                        checkable: true
                        autoExclusive: true
                        checked: FilterState.matchAny
                        flat: !checked
                        onClicked: FilterState.setMatchAny(true)
                    }
                }

                ToolButton {
                    text: KI18n.i18nc("@action:button", "Clear")
                    icon.name: "edit-clear-all"
                    onClicked: FilterState.clear()
                }
            }
        }
    }

    Connections {
        target: pageNotesModel
        function onTotalNotesCountChanged(): void {
            root.refreshTags();
        }
    }

    Component {
        id: noteMetadataDialogComponent
        NoteMetadataDialog {}
    }

    Components.FloatingButton {
        visible: Kirigami.Settings.isMobile
        parent: root.overlay
        anchors {
            bottom: parent.bottom
            right: parent.right
            rightMargin: Kirigami.Units.gridUnit
            bottomMargin: Kirigami.Units.gridUnit
        }
        text: KI18n.i18n("Add note")
        icon.name: "list-add"
        ToolTip.text: text // (the button's own tooltip reads an action it does not have)
        onClicked: newNoteAction.trigger()
    }

    enum SortRole {
        SortName,
        SortDate
    }

    Connections {
        target: App
        function onNewNote(): void {
            if (noteMetadataDialogComponent.status === Component.Ready) {
                const dialog = noteMetadataDialogComponent.createObject(root, {
                    mode: NoteMetadataDialog.Mode.Add,
                    model: pageNotesModel,
                }) as NoteMetadataDialog;
                dialog.open();
            } else if (noteMetadataDialogComponent.status === Component.Error) {
                console.error("Error loading NoteMetadataDialog:", noteMetadataDialogComponent.errorString());
            }
        }
    }

    titleDelegate: RowLayout {
        id: titleLayout
        spacing: Kirigami.Units.smallSpacing
        Layout.fillWidth: true

        ToolButton {
            id: addButton
            visible: !Kirigami.Settings.isMobile
            display: AbstractButton.IconOnly
            action: newNoteAction
            ToolTip.delay: Kirigami.Units.toolTipDelay
            ToolTip.visible: hovered
            ToolTip.text: text
        }

        ToolButton {
            visible: !Kirigami.Settings.isMobile
            display: AbstractButton.IconOnly
            icon.name: "folder-new"
            text: KI18n.i18nc("@action:button", "New Folder")
            onClicked: root.openNewEntryDialog(1, "")
            ToolTip.delay: Kirigami.Units.toolTipDelay
            ToolTip.visible: hovered
            ToolTip.text: text
        }

        SyncStatusButton {
            notebookPath: NavigationController.notebookPath
        }

        Kirigami.Heading {
            id: heading
            visible: root.isWideScreen
            text: NavigationController.notebookName
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.largeSpacing
            Layout.rightMargin: Kirigami.Units.largeSpacing
            horizontalAlignment: Text.AlignHCenter
            elide: Qt.ElideRight
        }

        ToolButton {
            id: headingButton
            visible: !root.isWideScreen
            Layout.fillWidth: true
            Layout.fillHeight: true
            onClicked: ApplicationWindow.window.openBottomDrawer()
            contentItem: RowLayout {
                Item {
                    visible: !Kirigami.Settings.isMobile
                    Layout.fillWidth: true
                }
                Kirigami.Heading {
                    type: Kirigami.Heading.Type.Primary
                    text: NavigationController.notebookName
                    Layout.leftMargin: Kirigami.Units.largeSpacing
                }
                Kirigami.Icon {
                    source: "go-down-symbolic"
                    implicitHeight: Kirigami.Units.gridUnit
                }
                Item { Layout.fillWidth: true }
            }
        }

        ToolButton {
            icon.name: "view-filter"
            text: KI18n.i18nc("@action:button", "Filter Notes")
            display: AbstractButton.IconOnly
            visible: !Config.showFilterBar
            onClicked: {
                Config.showFilterBar = true;
                Config.save();
                FilterState.focusRequested();
            }
            ToolTip.delay: Kirigami.Units.toolTipDelay
            ToolTip.visible: hovered
            ToolTip.text: text
        }

        ToolButton {
            visible: root._window ? (root._window.visibility === Window.FullScreen && root.pageStack.depth !== 2) : false
            icon.name: "window-restore-symbolic"
            text: KI18n.i18nc("@action:menu", "Exit Full Screen")
            display: AbstractButton.IconOnly
            checkable: true
            checked: true
            onClicked: root._window.showNormal()

            ToolTip.text: text
            ToolTip.visible: hovered
            ToolTip.delay: Kirigami.Units.toolTipDelay
        }
    }

    Components.MessageDialog {
        id: removeDialog

        property string notePath
        property url fileUrl
        property string noteName
        property bool isFolder
        property int subPages: 0

        dialogType: Components.MessageDialog.Warning
        title: isFolder? KI18n.i18nc("@title:window", "Delete Folder") : KI18n.i18nc("@title:window", "Delete Note")
        onRejected: close()
        onAccepted: {
            if (isFolder) {
                let folderPath = cleanPath(notePath);
                let activePath = cleanPath(root.activeAbsolutePath);

                let isInsideFolder = (path) =>
                    path === folderPath || path.startsWith(folderPath + "/");

                pageNotesModel.deleteFolder(fileUrl);

                if (isInsideFolder(activePath)) {
                    const page = root._window.findPage("RichEditPage") ?? root._window.findPage("RawEditPage");
                    if (page) page.discard = true;
                    NavigationController.notePath = '';
                }
            } else {
                const activePath = root.activeAbsolutePath;
                const subFolder = cleanPath(notePath).replace(/\.[^./]*$/, "");
                let isCurrentNote = (cleanPath(notePath) === activePath)
                                 || (fileUrl.toString() === NavigationController.noteFullPath.toString())
                                 || (removeDialog.subPages > 0 && activePath.startsWith(subFolder + "/"));

                pageNotesModel.deleteNote(fileUrl);

                if (isCurrentNote) {
                    const page = root._window.findPage("RichEditPage") ?? root._window.findPage("RawEditPage");
                    if (page) page.discard = true;
                    NavigationController.notePath = '';
                }
            }

            close();
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        subtitle: { if (isFolder) {
                    KI18n.i18n("Are you sure you want to delete the folder <b> %1 </b>? This will delete all notes contained in <b>%2</b> definitively.", removeDialog.noteName, removeDialog.notePath)
                } else {
                    removeDialog.subPages > 0
                        ? KI18n.i18np("Are you sure you want to delete the note <b> %2 </b> and its sub-page? This will delete the file <b>%3</b> and its sub-pages folder definitively.",
                                      "Are you sure you want to delete the note <b> %2 </b> and its %1 sub-pages? This will delete the file <b>%3</b> and its sub-pages folder definitively.",
                                      removeDialog.subPages, removeDialog.noteName, removeDialog.notePath)
                        : KI18n.i18n("Are you sure you want to delete the note <b> %1 </b>? This will delete the file <b>%2</b> definitively.", removeDialog.noteName, removeDialog.notePath)

                }
            }
    }

    NotesModel {
        id: pageNotesModel
        path: NavigationController.notebookPath

        onErrorOccurred: (errorMessage) => {
            root._window.showPassiveNotification(errorMessage, "long");
        }
    }

    KItemModels.KSortFilterProxyModel {
        id: filterModel
        property int sortOrder: Qt.AscendingOrder
        filterCaseSensitivity: Qt.CaseInsensitive
        sortCaseSensitivity: Qt.CaseInsensitive
        sortRole: NotesModel.Name
        recursiveFilteringEnabled : true
        sourceModel: pageNotesModel
        filterRowCallback: function(sourceRow, sourceParent) {
            if (!FilterState.active) {
                return true;
            }
            const idx = pageNotesModel.index(sourceRow, 0, sourceParent);
            const name = pageNotesModel.data(idx, NotesModel.Name) ?? "";
            if (pageNotesModel.data(idx, NotesModel.IsFolder)) {
                return FilterState.acceptsFolder(name);
            }
            return FilterState.acceptsNote(name, pageNotesModel.data(idx, NotesModel.Tags), pageNotesModel.data(idx, NotesModel.Path));
        }
        Component.onCompleted: filterModel.sort(0, filterModel.sortOrder)
    }

    Connections {
        target: FilterState
        function onRevisionChanged(): void {
            filterRefresh.restart();
        }
        function onActiveChanged(): void {
            if (FilterState.active) {
                // Matches can be inside folders that were never opened.
                pageNotesModel.fetchAll();
            }
        }
    }

    // Re-run the filter. KDescendantsProxyModel keeps stale expansion state when
    // rows of its source vanish and reappear across several re-filters, so it is
    // rebuilt (reattached) and every folder expanded to show the matches.
    property bool filtered: false // the rows are those of a filter
    Timer {
        id: filterRefresh
        interval: 120
        onTriggered: {
            if (!FilterState.active && !root.filtered) {
                return; // no filter, before or now: another notebook was opened
            }
            root.filtered = FilterState.active;
            filterModel.invalidateFilter();
            notesProxyModel.sourceModel = null;
            notesProxyModel.sourceModel = filterModel;
            root.setAllExpanded(true);
        }
    }

    Connections {
        target: NoteMetadata
        function onRevisionChanged(): void {
            if (FilterState.active) {
                filterRefresh.restart();
            }
            root.refreshTags();
        }
    }

    Connections {
        target: pageNotesModel
        function onRowsInserted(): void {
            if (FilterState.active) {
                filterRefresh.restart();
            }
        }
    }

    /// Every tag in this notebook with its note count, for the filter bar menu.
    property var notebookTags: []
    function refreshTags(): void {
        Qt.callLater(root.countTags); // once, when the list has followed whatever changed
    }
    function countTags(): void {
        root.notebookTags = pageNotesModel.tagsInUse();
    }
    Connections {
        target: NavigationController
        function onNotebookPathChanged(): void {
            FilterState.clear();
            root.refreshTags();
        }
    }
    Component.onCompleted: refreshTags()

    // --- API used by the menu bar (AppActions) ---

    function setAllExpanded(expand: bool): void {
        root.isTreeExpanded = !expand;
        root.toggleExpandAll();
    }

    // The folder row's New Note button: a note named by today's date, at once; it opens, ready to type.
    function newDatedNote(folderDelegate): void {
        const parent = root.cleanPath(folderDelegate.normPath);
        const createdPath = pageNotesModel.addDatedNoteIn(pageNotesModel.urlOf(parent));
        if (createdPath.length === 0) {
            return;
        }
        let notebookRoot = pageNotesModel.path;
        if (!notebookRoot.endsWith("/")) notebookRoot += "/";
        NavigationController.notePath = createdPath.startsWith(notebookRoot) ? createdPath.substring(notebookRoot.length) : createdPath;
    }

    function openNewEntryDialog(type: int, parentPath: string): void {
        if (noteMetadataDialogComponent.status !== Component.Ready) {
            console.error("Error loading NoteMetadataDialog:", noteMetadataDialogComponent.errorString());
            return;
        }
        const dialog = noteMetadataDialogComponent.createObject(root, {
            mode: NoteMetadataDialog.Mode.Add,
            model: pageNotesModel,
            initialType: type,
            parentFolder: pageNotesModel.urlOf(root.cleanPath(parentPath))
        }) as NoteMetadataDialog;
        dialog.open();
    }

    function findDelegate(absPath: string): var {
        const wanted = root.cleanPath(absPath);
        for (let i = 0; i < notesList.count; i++) {
            const item = notesList.itemAtIndex(i);
            if (item && item.normPath === wanted) {
                return item;
            }
        }
        return null;
    }

    function startRename(absPath: string): void {
        const item = root.findDelegate(absPath);
        if (item) {
            notesList.positionViewAtIndex(item.index, ListView.Contain);
            item.startRename();
        }
    }

    function exportNote(kind: string, url: url, name: string): void {
        const kinds = {
            html: [KI18n.i18nc("@title:window", "Export to HTML"), KI18n.i18n("HTML file (*.html)")],
            pdf: [KI18n.i18nc("@title:window", "Export to PDF"), KI18n.i18n("PDF file (*.pdf)")],
            odt: [KI18n.i18nc("@title:window", "Export to ODT"), KI18n.i18n("ODF Text Document (*.odt)")]
        };
        fileDialog.name = name;
        fileDialog.path = url;
        fileDialog.selectedFile = name + '.' + kind;
        fileDialog.title = kinds[kind][0];
        fileDialog.nameFilters = [kinds[kind][1]];
        fileDialog.open();
    }

    /// Move a note or folder (by path or file URL) into @p destPath, keeping the editor on it.
    /// Open the note or folder on drive.google.com (where Google's Share dialog is).
    function showInGoogleDrive(path: string): void {
        const url = SyncManager.googleDriveUrl(path);
        if (url.length > 0) {
            Qt.openUrlExternally(url);
        } else {
            root._window.showPassiveNotification(KI18n.i18nc("@info:status", "Not on Google Drive yet: sync this notebook first."));
        }
    }

    // View › Sort Notes › Manual: rows can be dragged above or below each other.
    readonly property bool manualOrder: Config.sortBehaviour === "sort-manual"

    /// Put the note or folder @p source just before or after @p targetPath
    /// (moving it into the target's folder first if needed).
    function placeNear(source: string, targetPath: string, after: bool): void {
        const src = root.cleanPath(source);
        const target = root.cleanPath(targetPath);
        if (src.length === 0 || target.length === 0 || src === target || target.startsWith(src + "/")) {
            return;
        }
        const folder = target.substring(0, target.lastIndexOf("/"));
        const name = src.substring(src.lastIndexOf("/") + 1);
        if (src.substring(0, src.lastIndexOf("/")) !== folder) {
            root.moveInto(src, folder);
        }
        NoteMetadata.placeInOrder(folder, name, target.substring(target.lastIndexOf("/") + 1), after);
        filterModel.invalidate();
    }

    Connections {
        target: NoteMetadata
        function onOrderChanged(folder: string): void {
            if (root.manualOrder) {
                filterModel.invalidate();
            }
        }
    }

    function moveInto(source: string, destPath: string): void {
        const src = root.cleanPath(source);
        const dest = root.cleanPath(destPath);
        if (src.length === 0 || dest.length === 0 || src === dest) {
            return;
        }
        if (src.substring(0, src.lastIndexOf("/")) === dest) {
            return; // already there
        }
        const active = root.activeAbsolutePath;
        // A note's sub-pages folder ("X.md" → "X") moves with it.
        const srcFolder = pageNotesModel.subPagesFolder(pageNotesModel.urlOf(src), false) || src;
        if (pageNotesModel.moveEntry(pageNotesModel.urlOf(src), pageNotesModel.urlOf(dest))) {
            root.followMove(active, src, srcFolder, dest);
        }
    }

    function duplicate(url: url): void {
        pageNotesModel.duplicateNote(url);
    }

    function copyNote(url: url): void {
        pageNotesModel.copyWholeNote(url);
    }

    function confirmDelete(name: string, path: string, url: url, isFolder: bool): void {
        removeDialog.noteName = name;
        removeDialog.notePath = path;
        removeDialog.fileUrl = url;
        removeDialog.isFolder = isFolder;
        removeDialog.subPages = isFolder ? 0 : pageNotesModel.subPageCount(url);
        removeDialog.open();
    }

    /// "New Sub-page…" (docs/pages.md): a note in @p notePath's sub-pages folder.
    function openNewSubPageDialog(notePath: string): void {
        if (noteMetadataDialogComponent.status !== Component.Ready) {
            return;
        }
        const folder = pageNotesModel.subPagesFolder(pageNotesModel.urlOf(root.cleanPath(notePath)), false);
        if (folder.length === 0) {
            return;
        }
        const dialog = noteMetadataDialogComponent.createObject(root, {
            mode: NoteMetadataDialog.Mode.Add,
            model: pageNotesModel,
            initialType: 0,
            subPage: true,
            parentFolder: pageNotesModel.urlOf(folder)
        }) as NoteMetadataDialog;
        dialog.open();
    }

    /// Move @p source into the sub-pages of the note @p targetPath (dropping a note on a note).
    function moveIntoNote(source: string, targetPath: string): void {
        const target = root.cleanPath(targetPath);
        const folder = target.replace(/\.[^./]*$/, "");
        const src = root.cleanPath(source);
        if (src.length === 0 || src === target || src.substring(0, src.lastIndexOf("/")) === folder) {
            return;
        }
        const active = root.activeAbsolutePath;
        const srcFolder = src.replace(/\.[^./]*$/, "");
        if (pageNotesModel.moveIntoNote(pageNotesModel.urlOf(src), pageNotesModel.urlOf(target))) {
            root.followMove(active, src, srcFolder, folder);
        }
    }

    /// Keep the editor on the open note after @p src (and its sub-pages folder @p srcFolder) moved into @p dest.
    function followMove(active: string, src: string, srcFolder: string, dest: string): void {
        const newPath = dest + src.substring(src.lastIndexOf("/"));
        const newFolder = dest + srcFolder.substring(srcFolder.lastIndexOf("/"));
        if (active === src) {
            NavigationController.noteRenamed(pageNotesModel.urlOf(src), pageNotesModel.urlOf(newPath));
        } else if (active.startsWith(srcFolder + "/")) {
            // The open note was inside the moved folder, or among the note's sub-pages.
            NavigationController.noteRenamed(pageNotesModel.urlOf(active), pageNotesModel.urlOf(newFolder + active.substring(srcFolder.length)));
        }
    }

    /// A button at the end of a note's or folder's row, seen while the mouse is on the row.
    component RowButton: ToolButton {
        required property Item row
        property bool made: false // (fades in also when it was only just made)
        readonly property bool shown: Kirigami.Settings.isMobile || row.hovered || down

        display: ToolButton.IconOnly
        opacity: made && shown ? 1 : 0
        Behavior on opacity {
            PropertyAnimation {
                duration: Kirigami.Units.shortDuration
            }
        }
        icon.width: row.comfortable ? Kirigami.Units.iconSizes.smallMedium : Kirigami.Units.iconSizes.small
        icon.height: row.comfortable ? Kirigami.Units.iconSizes.smallMedium : Kirigami.Units.iconSizes.small
        ToolTip.text: text
        ToolTip.delay: Kirigami.Units.toolTipDelay

        onPressedChanged: row.buttonHeld = pressed
        Component.onCompleted: made = true
        Component.onDestruction: if (row) row.buttonHeld = false
    }

    KItemModels.KDescendantsProxyModel {
        id: notesProxyModel
        sourceModel: filterModel
    }

    ListView {
        id: notesList
        model: notesProxyModel

        Item {
            id: rowColors
            Kirigami.Theme.inherit: false
            Kirigami.Theme.backgroundColor: root.backgroundColor
            readonly property color textColor: Kirigami.Theme.textColor
            readonly property color boxColor: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.12)
            ToolButton {
                id: buttonMeasure // of a row (RowButton)
                visible: false
                display: ToolButton.IconOnly
                icon.name: "overflow-menu"
                icon.width: Config.treeDensity === 2 ? Kirigami.Units.iconSizes.smallMedium : Kirigami.Units.iconSizes.small
                icon.height: Config.treeDensity === 2 ? Kirigami.Units.iconSizes.smallMedium : Kirigami.Units.iconSizes.small
            }
            readonly property color boxBorder: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.25)
        }
        anchors.fill: parent
        clip: true
        focus: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds

        highlightRangeMode: ListView.NoHighlightRange
        keyNavigationEnabled: true
        highlightMoveDuration: 0

        currentIndex: -1

        // The rows fade in when others are shown (a notebook, a filter). Not a populate transition: while
        // that runs, a row that has to move (the list gets narrow as a note opens beside it) stays where it was.
        NumberAnimation {
            id: fadeIn
            target: notesList.contentItem
            property: "opacity"
            from: 0
            to: 1
            duration: Kirigami.Units.shortDuration
            easing.type: Easing.OutQuart
            running: true
        }
        Connections {
            target: notesProxyModel
            function onModelReset(): void {
                fadeIn.restart();
            }
        }
        // A row that slides (addDisplaced, displaced…) ends where it was to go when it started. When the rows
        // got higher or lower meanwhile (a note opens beside the list) it lay over another: put in place then.
        Timer {
            id: settle
            interval: Kirigami.Units.longDuration * 2
            onTriggered: {
                // (forceLayout() does nothing when no change is waiting; another spacing places every row.)
                notesList.spacing = 1;
                notesList.spacing = 0;
            }
        }
        onCountChanged: settle.restart()
        onWidthChanged: settle.restart()
        add: Transition {
            NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: Kirigami.Units.longDuration; easing.type: Easing.InOutQuart }
        }
        addDisplaced: Transition {
            NumberAnimation { properties: "x,y"; duration: Kirigami.Units.longDuration; easing.type: Easing.InOutQuart }
        }
        displaced: Transition {
            NumberAnimation { properties: "x,y"; duration: Kirigami.Units.longDuration; easing.type: Easing.InOutQuart }
        }
        remove: Transition {
            NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: Kirigami.Units.longDuration; easing.type: Easing.InQuart }
        }
        removeDisplaced: Transition {
            NumberAnimation { properties: "x,y"; duration: Kirigami.Units.longDuration; easing.type: Easing.InOutQuart }
        }

        Component {
            id: sectionDelegate
            Kirigami.ListSectionHeader {
                required property string section
                text: section
                width: parent.width
            }
        }
        Component {
            id: nullComponent
            Item {}
        }

        state: Config.sortBehaviour
        states: [
            State {
                name: "sort-name"
                PropertyChanges {
                    filterModel.sortRole: NotesModel.Name
                    filterModel.sortOrder: Qt.AscendingOrder
                }
                PropertyChanges {
                    notesList.section.delegate: nullComponent
                }
                StateChangeScript { script: filterModel.sort(0, Qt.AscendingOrder) }
            },
            State {
                name: "sort-date"
                PropertyChanges {
                    filterModel.sortRole: NotesModel.Date
                    filterModel.sortOrder: Qt.DescendingOrder
                }
                PropertyChanges {
                    notesList.section.delegate: sectionDelegate
                }
                StateChangeScript { script: filterModel.sort(0, Qt.DescendingOrder) }
            },
            State {
                name: "sort-created"
                PropertyChanges {
                    filterModel.sortRole: NotesModel.Created
                    filterModel.sortOrder: Qt.DescendingOrder
                }
                PropertyChanges {
                    notesList.section.delegate: nullComponent
                }
                StateChangeScript { script: filterModel.sort(0, Qt.DescendingOrder) }
            },
            State {
                name: "sort-manual"
                PropertyChanges {
                    filterModel.sortRole: NotesModel.ManualOrder
                    filterModel.sortOrder: Qt.AscendingOrder
                }
                PropertyChanges {
                    notesList.section.delegate: nullComponent
                }
                StateChangeScript { script: filterModel.sort(0, Qt.AscendingOrder) }
            }
        ]

        section {
            property: "month"
            delegate: Kirigami.ListSectionHeader {
                required property string section
                text: section
                width: parent.width
            }
        }

        FileDialog {
            id: fileDialog
            property string name
            property string path
            property string exportPath

            fileMode: FileDialog.SaveFile
            onAccepted: {
                var success = false;
                fileDialog.exportPath = selectedFile
                if (selectedFile.toString().endsWith('.html')) {
                    success = pageNotesModel.exportToHtml(path, selectedFile);
                } else if (selectedFile.toString().endsWith('.pdf')) {
                    success = pageNotesModel.exportToPdf(path, selectedFile);
                } else if (selectedFile.toString().endsWith('.odt')) {
                    success = pageNotesModel.exportToOdt(path, selectedFile);
                }
                var notification = null;
                if (success) {
                    notification = exportSuccessNotificationComponent.createObject(this, {
                        "name": fileDialog.name,
                        "path": fileDialog.exportPath
                    });
                } else {
                    notification = exportFailedNotificationComponent.createObject(this, {
                        "name": fileDialog.name
                    });
                }

                if (notification !== null) {
                    notification.sendEvent();
                } else {
                    console.error("Failed to dynamically create the notification component.");
                }
            }

            Component {
                id: exportSuccessNotificationComponent
                Notification {
                    id: exportSuccessNotification
                    required property string path
                    required property string name

                    componentName: "marknote"
                    eventId: "exportSuccessful"
                    title: KI18n.i18nc("@title:window", "Marknote")
                    text: KI18n.i18nc("@info", "Export of “%1” was successful.", exportSuccessNotification.name);
                    iconName: {
                        const ext = exportSuccessNotification.path.split('.').pop().toLowerCase();
                        switch (ext) {
                            case "pdf": return "application-pdf";
                            case "html":
                            case "htm": return "text-html";
                            case "odt": return "application-vnd.oasis.opendocument.text";
                            default: return "document-export";
                        }
                    }
                    actions: [
                        NotificationAction {
                            label: KI18n.i18nc("@action:notifaction","Open File")
                            onActivated: Qt.openUrlExternally(exportSuccessNotification.path)
                        }
                    ]
                }
            }

            Component {
                id: exportFailedNotificationComponent
                Notification {
                    id: exportFailedNotification
                    required property string name
                    componentName: "marknote"
                    eventId: "exportFailed"
                    title: KI18n.i18nc("@title:window", "Marknote")
                    text: KI18n.i18nc("@info", "Export of “%1” failed.", exportFailedNotification.name);
                    iconName: "error"
                }
            }
        }

        Components.ConvergentContextMenu {
            id: folderMenu
            property Delegates.RoundedItemDelegate delegateItem

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "New Note Here…")
                icon.name: "document-new"
                onTriggered: root.openNewEntryDialog(0, folderMenu.delegateItem.normPath)
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "New Subfolder…")
                icon.name: "folder-new"
                onTriggered: root.openNewEntryDialog(1, folderMenu.delegateItem.normPath)
            }

            Kirigami.Action { separator: true }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Rename")
                icon.name: "edit-rename"
                onTriggered: folderMenu.delegateItem.startRename()
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Set Icon…")
                icon.name: "preferences-desktop-emoticons"
                onTriggered: root._window.openIconPicker(folderMenu.delegateItem.fileUrl, true, folderMenu.delegateItem.name)
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Show in Google Drive")
                icon.name: "folder-gdrive"
                visible: folderMenu.delegateItem ? SyncManager.syncsToGoogle(folderMenu.delegateItem.normPath) : false
                onTriggered: root.showInGoogleDrive(folderMenu.delegateItem.normPath)
            }

            Kirigami.Action { separator: true }

            Kirigami.Action {
                text: folderMenu.delegateItem && folderMenu.delegateItem.kDescendantExpanded
                    ? KI18n.i18nc("@action:inmenu", "Collapse") : KI18n.i18nc("@action:inmenu", "Expand")
                icon.name: folderMenu.delegateItem && folderMenu.delegateItem.kDescendantExpanded ? "collapse-all" : "expand-all"
                onTriggered: {
                    pageNotesModel.fetchMore(folderMenu.delegateItem.path);
                    notesProxyModel.toggleChildren(folderMenu.delegateItem.index);
                }
            }

            Kirigami.Action { separator: true }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Delete")
                icon.name: "delete"
                onTriggered: root.confirmDelete(folderMenu.delegateItem.name, folderMenu.delegateItem.path, folderMenu.delegateItem.fileUrl, true)
            }
        }

        Components.ConvergentContextMenu {
            id: menu
            property Delegates.RoundedItemDelegate delegateItem
            /// The note's Google Doc link, read from the note file each time the
            /// menu opens (it may have been published or unlinked since).
            property string docUrl: ""
            function readDocUrl(): void {
                menu.docUrl = menu.delegateItem && !menu.delegateItem.isFolder ? ReviewHelper.googleDocUrl(menu.delegateItem.normPath) : "";
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "New Sub-page…")
                icon.name: "document-new"
                visible: menu.delegateItem ? !menu.delegateItem.isFolder : false
                onTriggered: root.openNewSubPageDialog(menu.delegateItem.normPath)
            }

            Kirigami.Action { separator: true }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Rename")
                icon.name: "edit-rename"
                onTriggered: menu.delegateItem.startRename()
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Set Icon…")
                icon.name: "preferences-desktop-emoticons"
                onTriggered: root._window.openIconPicker(menu.delegateItem.fileUrl, false, menu.delegateItem.name)
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Edit Tags…")
                icon.name: "tag"
                onTriggered: root._window.openTagEditor(menu.delegateItem.fileUrl, menu.delegateItem.name)
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Version History…")
                icon.name: "view-history"
                visible: menu.delegateItem ? !menu.delegateItem.isFolder : false
                onTriggered: root._window.openVersionHistory(menu.delegateItem.normPath, menu.delegateItem.name)
            }

            Kirigami.Action { separator: true }

            Kirigami.Action {
                // The note's own .md file on Drive (not its Google Doc, below).
                text: menu.delegateItem && menu.delegateItem.isFolder ? KI18n.i18nc("@action:inmenu", "Show in Google Drive") : KI18n.i18nc("@action:inmenu", "Show Markdown File in Google Drive")
                tooltip: KI18n.i18nc("@info:tooltip", "The note itself: its .md file, as Marknote stores it")
                icon.name: "folder-gdrive"
                visible: menu.delegateItem ? SyncManager.syncsToGoogle(menu.delegateItem.normPath) : false
                onTriggered: root.showInGoogleDrive(menu.delegateItem.normPath)
            }

            Kirigami.Action {
                // A linked note: its Google Doc.
                text: KI18n.i18nc("@action:inmenu", "Share Linked Google Doc…")
                tooltip: KI18n.i18nc("@info:tooltip", "Its link, and Google's sharing settings")
                icon.name: "document-share"
                visible: menu.docUrl.length > 0
                onTriggered: root._window.openGoogleDocShare(menu.docUrl)
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Copy Google Doc Link")
                icon.name: "edit-copy"
                visible: menu.docUrl.length > 0
                onTriggered: root._window.copyGoogleDocLink(menu.docUrl)
            }

            Kirigami.Action {
                // Opens the note; it publishes once loaded (RichEditPage.takeGoogleShare).
                text: KI18n.i18nc("@action:inmenu", "Share as Google Doc…")
                tooltip: KI18n.i18nc("@info:tooltip", "Publish a formatted copy others can comment on; it stays in sync")
                icon.name: "document-share"
                visible: menu.delegateItem ? !menu.delegateItem.isFolder && menu.docUrl.length === 0 : false
                onTriggered: {
                    const path = menu.delegateItem.normPath;
                    EditorActions.pendingGoogleShare = path;
                    let rPath = root.normRoot;
                    if (!rPath.endsWith("/")) rPath += "/";
                    if (path.startsWith(rPath)) NavigationController.notePath = path.substring(rPath.length);
                }
            }

            Kirigami.Action { separator: true }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Copy")
                icon.name: "edit-copy"
                visible: menu.delegateItem ? !menu.delegateItem.isFolder : false
                onTriggered: {
                    pageNotesModel.copyWholeNote(menu.delegateItem.fileUrl)
                    if (root._window && root.pageStack) {
                        const editorPage = root.pageStack.get(root.pageStack.depth - 1);
                        if (editorPage && editorPage.copyMessage) {
                            editorPage.copyMessage.visible = true;
                            return;
                        }
                    }
                }
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Duplicate")
                icon.name: "edit-duplicate-symbolic"
                visible: menu.delegateItem ? !menu.delegateItem.isFolder : false
                onTriggered: {
                    pageNotesModel.duplicateNote(menu.delegateItem.fileUrl)
                }
            }

            Kirigami.Action {
                text: KI18n.i18nc("@action:inmenu", "Export")
                icon.name: "document-export"
                visible: menu.delegateItem ? !menu.delegateItem.isFolder : false
                Kirigami.Action {
                    text: KI18n.i18nc("@action:inmenu", "Export to HTML")
                    icon.name: "text-html"
                    onTriggered: {
                        fileDialog.name = menu.delegateItem.name;
                        fileDialog.path = menu.delegateItem.fileUrl;
                        fileDialog.selectedFile = menu.delegateItem.name + '.html';
                        fileDialog.title = KI18n.i18nc("@title:window", "Export to HTML");
                        fileDialog.nameFilters = [KI18n.i18n("HTML file (*.html)")];
                        fileDialog.open();
                    }
                }

                Kirigami.Action {
                    text: KI18n.i18nc("@action:inmenu", "Export to PDF")
                    icon.name: "application-pdf"
                    onTriggered: {
                        fileDialog.name = menu.delegateItem.name;
                        fileDialog.path = menu.delegateItem.fileUrl;
                        fileDialog.selectedFile = menu.delegateItem.name + '.pdf';
                        fileDialog.title = KI18n.i18nc("@title:window", "Export to PDF");
                        fileDialog.nameFilters = [KI18n.i18n("PDF file (*.pdf)")];
                        fileDialog.open();
                    }
                }

                Kirigami.Action {
                    text: KI18n.i18nc("@action:inmenu", "Export to ODT")
                    icon.name: "application-vnd.oasis.opendocument.text"
                    onTriggered: {
                        fileDialog.name = menu.delegateItem.name;
                        fileDialog.path = menu.delegateItem.fileUrl;
                        fileDialog.selectedFile = menu.delegateItem.name + '.odt';
                        fileDialog.title = KI18n.i18nc("@title:window", "Export to ODT");
                        fileDialog.nameFilters = [KI18n.i18n("ODF Text Document (*.odt)")];
                        fileDialog.open();
                    }
                }
            }

            Kirigami.Action { separator: true }

            Action {
                text: KI18n.i18nc("@action:inmenu", "Delete")
                icon.name: "delete"
                onTriggered: root.confirmDelete(menu.delegateItem.name, menu.delegateItem.path, menu.delegateItem.fileUrl, menu.delegateItem.isFolder)
            }
        }

        delegate: Delegates.RoundedItemDelegate {
            id: delegateItem

            Kirigami.Theme.inherit: false
            Kirigami.Theme.backgroundColor: root.backgroundColor

            required property string name
            required property string path
            required property string color
            required property var date
            required property int index
            required property url fileUrl
            required property bool isFolder
            required property var tags
            required property string createdText
            required property string createdShort
            required property string noteIcon
            required property bool noteIconIsEmoji
            property bool isRenaming: false
            /// The name is a text field now.
            property bool editingName: false

            function startRename(): void {
                editingName = true;
                nameField.item.forceActiveFocus();
                nameField.item.selectAll();
            }

            // What a row shows only sometimes (the name field, its buttons, tags, icons) is made
            // when it is needed: a list of many notes is made anew when it is filtered or opened.
            /// One of the row's buttons is held down, or its menu is open.
            property bool buttonHeld: false
            readonly property bool menuOpen: (menu.opened && menu.delegateItem === delegateItem) || (folderMenu.opened && folderMenu.delegateItem === delegateItem)
            readonly property bool buttonsNeeded: Kirigami.Settings.isMobile || hovered || activeFocus || buttonHeld || menuOpen

            required property int kDescendantLevel
            required property bool kDescendantExpandable
            required property bool kDescendantExpanded
            required property var kDescendantHasSiblings

            readonly property string normPath: root.cleanPath(path)
            // Not compared with the notebook's path: that changes just after the model is
            // reset, so for a moment no row was relevant, all were 0 high, and the list
            // made every row there is (a big notebook took seconds to open).
            readonly property bool isRelevant: normPath.length > 0
            readonly property int visualLevel: Math.max(1, (normPath.match(/\//g) || []).length - root.rootDepth)
            readonly property string parentDir: normPath.substring(0, normPath.lastIndexOf("/"))
            // Dolphin-style single line with columns when the list is wide enough.
            readonly property bool wide: notesList.width > Kirigami.Units.gridUnit * 26
            // View › Density: 0 compact (single line, tight), 1 normal, 2 comfortable.
            readonly property int density: Config.treeDensity
            readonly property bool compact: density === 0
            readonly property bool comfortable: density === 2
            // Narrow list, Normal/Comfortable: date and tags on a short second line (notes only).
            readonly property bool narrowMeta: !wide && !compact && !isFolder && (showCreated || showTags)
            // Row heights per density (Compact keeps its natural height).
            readonly property real targetHeight: {
                const g = Kirigami.Units.gridUnit;
                if (wide) {
                    return comfortable ? g * 2.2 : g * 1.65;
                }
                if (isFolder || !narrowMeta) {
                    return comfortable ? g * 2.0 : g * 1.45;
                }
                return comfortable ? g * 2.9 : g * 2.1;
            }
            readonly property var tagList: tags ? Array.from(tags) : []
            readonly property bool showTags: Config.showTagsColumn && !isFolder && tagList.length > 0
            readonly property bool showCreated: Config.showCreatedColumn && createdText.length > 0
            // Room for the buttons, there or not; keep the tighter rows tight.
            readonly property real buttonHeight: comfortable ? buttonMeasure.implicitHeight
                : Math.min(buttonMeasure.implicitHeight, Kirigami.Units.iconSizes.small + Kirigami.Units.smallSpacing * (compact ? 1 : 2))
            /// Height of the second line (narrowMeta).
            readonly property int metaHeight: Math.round(Kirigami.Units.gridUnit * (comfortable ? 1.1 : 0.85))
            // Arrived from the sync destination and not opened since (folders: how many inside).
            readonly property int syncUnseen: SyncManager.activityRevision >= 0 && isRelevant
                ? (isFolder ? SyncManager.unseenIn(normPath) : (SyncManager.isUnseen(normPath) ? 1 : 0)) : 0

            property bool isDropTarget: false
            // Where a dragged row would land: "before"/"after" this row (manual
            // order), or "into" (a folder, or this note's folder).
            property string dropZone: "into"

            visible: isRelevant
            height: isRelevant ? implicitHeight : 0
            enabled: isRelevant

            property bool completed: false
            function updateColor(): void {
                if (!delegateItem.completed || !delegateItem.background || !ApplicationWindow.window) {
                    return;
                }

                if (color !== '#ffffff' && color !== '#00000000') {
                    delegateItem.background.Kirigami.Theme.highlightColor = color;
                } else if (root._window) {
                    delegateItem.background.Kirigami.Theme.highlightColor = ApplicationWindow.window.Kirigami.Theme.highlightColor;
                }
            }

            function openContextMenu(): void {
                const target = delegateItem.isFolder ? folderMenu : menu;
                target.delegateItem = delegateItem;
                menu.readDocUrl();
                target.popup();
            }

            onColorChanged: updateColor();
            onBackgroundChanged: updateColor();

            Component.onCompleted: {
                completed = true;
                updateColor();
                if (kDescendantExpandable) pageNotesModel.fetchMore(path);
            }
            onPathChanged: {
                if (kDescendantExpandable) pageNotesModel.fetchMore(path);
            }
            onHighlightedChanged: {
                if (highlighted) {
                    notesList.currentIndex = delegateItem.index;
                }
            }

            Keys.onRightPressed: if (kDescendantExpandable && !kDescendantExpanded) {
                pageNotesModel.fetchMore(path);
                notesProxyModel.toggleChildren(index);
            }
            Keys.onLeftPressed: if (kDescendantExpandable && kDescendantExpanded) {
                notesProxyModel.toggleChildren(index);
            }
            Keys.onReturnPressed: if (!delegateItem.isRenaming && !delegateItem.editingName) { root.activateItem(delegateItem.index, isFolder && kDescendantExpandable, path) }
            Keys.onEnterPressed: if (!delegateItem.isRenaming && !delegateItem.editingName) { root.activateItem(delegateItem.index, isFolder && kDescendantExpandable, path) }
            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_F2 && !delegateItem.editingName) {
                    delegateItem.startRename();
                    event.accepted = true;
                } else if (event.key === Qt.Key_Menu) {
                    delegateItem.openContextMenu();
                    event.accepted = true;
                }
            }

            DragHandler {
                id: dragHandler
                target: null
                grabPermissions: PointerHandler.CanTakeOverFromAnything
                onActiveChanged: {
                    if (active) {
                        delegateItem.grabToImage(function(result) {
                            delegateItem.Drag.imageSource = result.url;
                            delegateItem.Drag.active = true;
                        });
                    } else {
                        delegateItem.Drag.drop();
                        delegateItem.Drag.active = false;
                    }
                }
            }

            Drag.dragType: Drag.Automatic
            Drag.hotSpot.x: width / 2
            Drag.hotSpot.y: height / 2
            Drag.proposedAction: Qt.MoveAction
            Drag.supportedActions: Qt.MoveAction
            Drag.mimeData: {
                "application/x-marknote-note": fileUrl.toString(),
                "text/uri-list": fileUrl.toString()
            }

            opacity: dragHandler.active ? 0.5 : 1

            DropArea {
                id: dropArea

                anchors.fill: parent
                anchors.margins: delegateItem.isFolder ? -Kirigami.Units.gridUnit * 0.5 : 0
                z: 99
                keys: ["application/x-marknote-note"]

                // Folders take the note; a note takes it as a sub-page (moveIntoNote).
                readonly property string destination: delegateItem.isFolder ? delegateItem.normPath : delegateItem.parentDir

                function sourcePath(drag): string {
                    return root.cleanPath(drag.getDataAsString ? drag.getDataAsString("application/x-marknote-note") : "");
                }

                function zoneAt(y: real): string {
                    if (!root.manualOrder) {
                        return "into";
                    }
                    const h = delegateItem.height;
                    const rel = y + dropArea.y; // the area is larger than a folder row
                    // Folders take the note; so do notes, as a sub-page.
                    return rel < h * 0.3 ? "before" : (rel > h * 0.7 ? "after" : "into");
                }

                onEntered: (drag) => {
                    delegateItem.isDropTarget = true;
                    delegateItem.dropZone = zoneAt(drag.y);
                    drag.accept(Qt.MoveAction);
                }

                onPositionChanged: (drag) => {
                    delegateItem.dropZone = zoneAt(drag.y);
                    drag.accept(Qt.MoveAction);
                }

                onExited: {
                    delegateItem.isDropTarget = false;
                }

                onDropped: (drop) => {
                    delegateItem.isDropTarget = false;
                    let noteUri = "";
                    if (drop.keys.indexOf("application/x-marknote-note") !== -1) {
                        noteUri = drop.getDataAsString("application/x-marknote-note");
                    } else if (drop.keys.indexOf("text/uri-list") !== -1) {
                        noteUri = drop.getDataAsString("text/uri-list").split("\n")[0].trim();
                    }
                    if (root.manualOrder && delegateItem.dropZone !== "into") {
                        root.placeNear(noteUri, delegateItem.normPath, delegateItem.dropZone === "after");
                    } else if (delegateItem.isFolder) {
                        root.moveInto(noteUri, dropArea.destination);
                    } else {
                        root.moveIntoNote(noteUri, delegateItem.normPath);
                    }
                    drop.acceptProposedAction();
                }
            }

            // Insertion line for manual order.
            Loader {
                z: 100
                active: delegateItem.isDropTarget && delegateItem.dropZone !== "into"
                x: Kirigami.Units.gridUnit * delegateItem.visualLevel
                width: parent.width - x - Kirigami.Units.smallSpacing
                height: 2
                y: delegateItem.dropZone === "before" ? 0 : parent.height - height
                sourceComponent: Rectangle {
                    radius: 1
                    color: Kirigami.Theme.highlightColor
                }
            }

            ContextMenu.onRequested: (position) => delegateItem.openContextMenu()

            contentItem: RowLayout {
                spacing: Kirigami.Units.smallSpacing

                KTreeView.TreeViewDecoration {
                    Layout.fillHeight: true
                    Layout.topMargin: -delegateItem.topPadding
                    Layout.bottomMargin: -delegateItem.bottomPadding

                    model: notesProxyModel
                    parentDelegate: delegateItem
                    index: delegateItem.index

                    kDescendantLevel: delegateItem.visualLevel
                    kDescendantHasSiblings: delegateItem.kDescendantHasSiblings
                    kDescendantExpandable: delegateItem.kDescendantExpandable
                    kDescendantExpanded: delegateItem.kDescendantExpanded
                }

                // Note/folder icon: an emoji, a chosen theme icon, or the default.
                Item {
                    Layout.preferredWidth: delegateItem.compact ? Kirigami.Units.iconSizes.small : Kirigami.Units.iconSizes.smallMedium
                    Layout.preferredHeight: delegateItem.compact ? Kirigami.Units.iconSizes.small : Kirigami.Units.iconSizes.smallMedium
                    // Two-line rows: level with the title (the text block is centred,
                    // so lift the icon by the height of the second line).
                    Layout.alignment: Qt.AlignVCenter
                    Layout.bottomMargin: delegateItem.narrowMeta ? delegateItem.metaHeight + textColumn.spacing : 0

                    Loader {
                        anchors.centerIn: parent
                        active: delegateItem.noteIconIsEmoji
                        sourceComponent: Label {
                            text: delegateItem.noteIcon
                            font.pixelSize: Kirigami.Units.iconSizes.small
                            textFormat: Text.PlainText
                        }
                    }
                    Loader {
                        anchors.fill: parent
                        active: !delegateItem.noteIconIsEmoji && (delegateItem.noteIcon.length > 0 || delegateItem.isFolder)
                        sourceComponent: Kirigami.Icon {
                            source: delegateItem.noteIcon.length > 0 ? delegateItem.noteIcon : "folder"
                        }
                    }
                    // A note without an icon: a plain grey box.
                    Loader {
                        anchors.centerIn: parent
                        width: Math.round(parent.width * 0.7)
                        height: width
                        active: !delegateItem.noteIconIsEmoji && delegateItem.noteIcon.length === 0 && !delegateItem.isFolder
                        sourceComponent: Rectangle {
                            radius: Math.max(2, width / 5)
                            color: root.noteBoxColor
                            border.width: 1
                            border.color: root.noteBoxBorder
                        }
                    }
                }

                ColumnLayout {
                    id: textColumn
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    Layout.topMargin: spacing
                    spacing: delegateItem.comfortable ? Math.round(Kirigami.Units.smallSpacing / 2) : 0

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing

                        Label {
                            id: titleLabel
                            Layout.fillWidth: true
                            Layout.leftMargin: Kirigami.Units.smallSpacing
                            verticalAlignment: Text.AlignVCenter

                            text: delegateItem.name
                            elide: Qt.ElideRight
                            visible: !delegateItem.editingName
                            color: root.rowTextColor
                            font.weight: delegateItem.isFolder || delegateItem.syncUnseen > 0 ? Font.DemiBold : Font.Normal
                        }

                        // "Updated" marker, like unread mail.
                        Loader {
                            active: delegateItem.syncUnseen > 0 && !delegateItem.editingName
                            visible: active
                            Layout.alignment: Qt.AlignVCenter
                            Layout.rightMargin: delegateItem.isFolder ? 0 : Kirigami.Units.smallSpacing
                            sourceComponent: Rectangle {
                                implicitWidth: delegateItem.isFolder ? Math.max(height, folderCount.implicitWidth + Kirigami.Units.smallSpacing * 2) : Math.round(Kirigami.Units.gridUnit * 0.45)
                                implicitHeight: delegateItem.isFolder ? Math.round(Kirigami.Units.gridUnit * 0.9) : Math.round(Kirigami.Units.gridUnit * 0.45)
                                radius: height / 2
                                color: Kirigami.Theme.highlightColor
                                Label {
                                    id: folderCount
                                    visible: delegateItem.isFolder
                                    anchors.centerIn: parent
                                    text: delegateItem.syncUnseen
                                    color: Kirigami.Theme.highlightedTextColor
                                    font: Kirigami.Theme.smallFont
                                }
                                HoverHandler { id: unseenHover }
                                ToolTip.visible: unseenHover.hovered
                                ToolTip.text: delegateItem.isFolder
                                    ? KI18n.i18ncp("@info:tooltip", "1 note updated by sync", "%1 notes updated by sync", delegateItem.syncUnseen)
                                    : KI18n.i18nc("@info:tooltip", "Updated by sync since you last opened it")
                            }
                        }

                        Loader {
                            id: nameField
                            active: delegateItem.editingName
                            visible: active
                            Layout.fillWidth: true
                            Layout.leftMargin: Kirigami.Units.smallSpacing

                            sourceComponent: Kirigami.ActionTextField {
                                id: renameField

                                text: delegateItem.name
                                topPadding: Kirigami.Units.smallSpacing
                                leftPadding: Kirigami.Units.smallSpacing
                                color: root.rowTextColor

                                Keys.onReturnPressed: (event) => {
                                    acceptedAction.trigger();
                                    event.accepted = true;
                                }
                                Keys.onEnterPressed: (event) => {
                                    acceptedAction.trigger();
                                    event.accepted = true;
                                }
                                Keys.onEscapePressed: (event) => {
                                    event.accepted = true;
                                    delegateItem.editingName = false;
                                }

                                rightActions: [
                                    Kirigami.Action {
                                        id: acceptedAction
                                        icon.name: "answer-correct"
                                        enabled: renameField.text.length > 0
                                        onTriggered: {
                                            const name = renameField.text; // (the field goes with editingName)
                                            const row = delegateItem;
                                            if (name === row.name) {
                                                row.editingName = false;
                                                return;
                                            }

                                            row.isRenaming = true;
                                            row.editingName = false;
                                            const oldUrl = row.fileUrl;
                                            const renamedUrl = pageNotesModel.renameNote(oldUrl, name);

                                            if (renamedUrl && renamedUrl.toString().length > 0) {
                                                NavigationController.noteRenamed(oldUrl, renamedUrl);
                                            }
                                            Qt.callLater(() => {
                                                if (row) {
                                                    row.isRenaming = false;
                                                }
                                            });
                                        }
                                    }
                                ]
                            }
                        }

                        // Compact, narrow: tag dots and a short date at the end of the line.
                        Loader {
                            active: !delegateItem.wide && delegateItem.compact && !delegateItem.isFolder && !delegateItem.editingName
                                    && (delegateItem.showTags || delegateItem.showCreated)
                            visible: active
                            Layout.alignment: Qt.AlignVCenter
                            sourceComponent: Row {
                                spacing: Math.round(Kirigami.Units.smallSpacing / 2)
                                Repeater {
                                    model: delegateItem.showTags ? delegateItem.tagList.slice(0, 3) : []
                                    delegate: Rectangle {
                                        required property string modelData
                                        anchors.verticalCenter: parent?.verticalCenter
                                        width: Math.round(Kirigami.Units.gridUnit * 0.4)
                                        height: width
                                        radius: width / 2
                                        color: FilterState.tagHue(modelData)
                                    }
                                }
                                Label {
                                    visible: delegateItem.showCreated
                                    anchors.verticalCenter: parent?.verticalCenter
                                    leftPadding: Kirigami.Units.smallSpacing / 2
                                    text: delegateItem.createdShort
                                    color: Kirigami.Theme.disabledTextColor
                                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                                }
                            }
                        }

                        // Wide layout: tags and created date as columns on the same line.
                        Loader {
                            active: delegateItem.wide && delegateItem.showTags && !delegateItem.editingName
                            visible: active
                            sourceComponent: Row {
                                spacing: Kirigami.Units.smallSpacing / 2
                                Repeater {
                                    model: delegateItem.tagList.slice(0, 3)
                                    delegate: TagChip {
                                        required property string modelData
                                        tag: modelData
                                        selected: FilterState.tags.indexOf(modelData) !== -1
                                        onClicked: FilterState.toggleTag(modelData)
                                        ToolTip.visible: hovered
                                        ToolTip.text: KI18n.i18nc("@info:tooltip", "Filter by tag “%1”", modelData)
                                        ToolTip.delay: Kirigami.Units.toolTipDelay
                                    }
                                }
                                Label {
                                    visible: delegateItem.tagList.length > 3
                                    text: "+" + (delegateItem.tagList.length - 3)
                                    color: Kirigami.Theme.disabledTextColor
                                }
                            }
                        }

                        Loader {
                            active: delegateItem.wide && delegateItem.showCreated && !delegateItem.editingName
                            visible: active
                            Layout.preferredWidth: Kirigami.Units.gridUnit * 6
                            sourceComponent: Label {
                                text: delegateItem.createdText
                                color: Kirigami.Theme.disabledTextColor
                                font.pointSize: Kirigami.Theme.smallFont.pointSize
                                horizontalAlignment: Text.AlignRight
                                elide: Text.ElideRight
                            }
                        }
                    }

                    // Narrow layout: created date and tags on a fixed-height second line
                    // (never wraps, so row heights stay stable while filtering).
                    Loader {
                        active: delegateItem.narrowMeta && !delegateItem.editingName
                        visible: active
                        Layout.fillWidth: true
                        Layout.preferredHeight: delegateItem.metaHeight
                        Layout.leftMargin: Kirigami.Units.smallSpacing
                        sourceComponent: Row {
                            id: metaRow
                            spacing: Kirigami.Units.smallSpacing
                            clip: true

                            Label {
                                visible: delegateItem.showCreated
                                text: delegateItem.createdShort
                                color: Kirigami.Theme.disabledTextColor
                                font.pointSize: Kirigami.Theme.smallFont.pointSize
                                height: metaRow.height
                                verticalAlignment: Text.AlignVCenter
                            }
                            Repeater {
                                model: delegateItem.showTags ? delegateItem.tagList.slice(0, 2) : []
                                delegate: TagChip {
                                    required property string modelData
                                    tag: modelData
                                    small: !delegateItem.comfortable
                                    anchors.verticalCenter: parent ? parent.verticalCenter : undefined // (no parent while it is created)
                                    selected: FilterState.tags.indexOf(modelData) !== -1
                                    onClicked: FilterState.toggleTag(modelData)
                                }
                            }
                            Label {
                                visible: delegateItem.showTags && delegateItem.tagList.length > 2
                                text: "+" + (delegateItem.tagList.length - 2)
                                color: Kirigami.Theme.disabledTextColor
                                font.pointSize: Kirigami.Theme.smallFont.pointSize
                                height: metaRow.height
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }

                Loader {
                    id: newNoteLoader
                    visible: delegateItem.isFolder
                    active: visible && delegateItem.buttonsNeeded
                    Layout.maximumWidth: item?.shown ? implicitWidth : 0
                    Layout.alignment: Qt.AlignHCenter
                    Layout.margins: 0
                    Layout.preferredHeight: delegateItem.buttonHeight
                    sourceComponent: RowButton {
                        row: delegateItem
                        text: KI18n.i18nc("@action:button", "New Note Here (named by today's date)")
                        icon.name: "list-add"
                        focusPolicy: Qt.NoFocus
                        ToolTip.visible: hovered
                        onClicked: root.newDatedNote(delegateItem)
                    }
                }

                Loader {
                    id: menuLoader
                    active: delegateItem.buttonsNeeded
                    Layout.maximumWidth: item?.shown ? implicitWidth : 0
                    Layout.alignment: Qt.AlignHCenter
                    Layout.margins: 0
                    Layout.preferredHeight: delegateItem.buttonHeight
                    sourceComponent: RowButton {
                        row: delegateItem
                        text: KI18n.i18nc("@action:button", "Show Menu")
                        icon.name: "overflow-menu"
                        down: pressed || delegateItem.menuOpen

                        onPressed: openMenu()
                        Keys.onReturnPressed: openMenu()
                        Keys.onEnterPressed: openMenu()

                        Accessible.role: Accessible.ButtonMenu
                        Accessible.onPressAction: openMenu()

                        ToolTip.visible: hovered && !menu.visible && !folderMenu.visible

                        function openMenu(): void {
                            const target = delegateItem.isFolder ? folderMenu : menu;
                            target.delegateItem = delegateItem;
                            menu.readDocUrl();
                            target.popup(this, Qt.point(0, height))
                        }
                    }
                }
            }

            onClicked: {
                // Ignore the click that a drag release or rename emits.
                if (dragHandler.active || delegateItem.isRenaming || delegateItem.editingName) {
                    return;
                }

                if (highlighted) {
                    root.pageStack.currentIndex = root.pageStack.depth - 1;
                    return;
                }

                notesList.currentIndex = delegateItem.index;

                // A folder opens and closes; a note opens (its sub-pages: the expander).
                if (delegateItem.isFolder) {
                    if (delegateItem.kDescendantExpandable) {
                        notesProxyModel.toggleChildren(index);
                    }
                } else {
                    root.activateItem(index, false, path);
                }
            }

            highlighted: NavigationController.absoluteNotePath === delegateItem.normPath || (delegateItem.isDropTarget && delegateItem.dropZone === "into")
            readonly property real rowPadding: compact ? 1 : comfortable ? Kirigami.Units.smallSpacing : 1
            topPadding: rowPadding
            bottomPadding: rowPadding
            // RoundedItemDelegate enforces a 2-gridUnit minimum height; each density sets its own.
            implicitHeight: compact
                ? implicitContentHeight + topPadding + bottomPadding + 2
                : Math.max(implicitContentHeight + topPadding + bottomPadding, Math.round(targetHeight))
            topInset: compact ? 0 : 1
            bottomInset: compact ? 0 : 1
        }

        // Dropping on empty space moves the note to the top level of the notebook.
        DropArea {
            anchors.fill: parent
            z: -1
            keys: ["application/x-marknote-note"]
            onEntered: (drag) => drag.accept(Qt.MoveAction)
            onDropped: (drop) => {
                root.moveInto(drop.getDataAsString("application/x-marknote-note"), root.normRoot);
                drop.acceptProposedAction();
            }
        }

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: defaultPlaceholderWidth
            icon.name: "note-symbolic"
            visible: notesList.count === 0 && root.currentSearchText.length === 0
            text: KI18n.i18n("Add a note!")
            helpfulAction: newNoteAction
        }

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: defaultPlaceholderWidth
            icon.name: "edit-none-symbolic"
            visible: filterModel.count === 0 && FilterState.active
            text: KI18n.i18n("No notes match the filter")
            helpfulAction: Kirigami.Action {
                icon.name: "edit-clear-all"
                text: KI18n.i18nc("@action:button", "Clear Filter")
                onTriggered: FilterState.clear()
            }
        }
    }

    NoteInlineStatusBar {
        id: inlineStatusBar
        parent: root
        hoverTarget: notesList
        // Sit above the filter bar instead of on top of it.
        anchors.bottomMargin: filterBar.visible ? filterBar.height : -background.border.width

        text: {
            const noteCount = pageNotesModel.totalNotesCount;
            const folderCount = pageNotesModel.totalFoldersCount;

            if (noteCount === 0 && folderCount === 0) return "";

            if (folderCount === 0) {
                return KI18n.i18ncp("@info:status", "%1 note", "%1 notes", noteCount);
            }

            if (noteCount === 0) {
                return KI18n.i18ncp("@info:status", "%1 folder", "%1 folders", folderCount);
            }

            const folderText = KI18n.i18ncp("@info:status", "%1 folder", "%1 folders", folderCount);
            const noteText = KI18n.i18ncp("@info:status", "%1 note", "%1 notes", noteCount);

            return KI18n.i18nc("@info:status", "%1, %2", folderText, noteText);
        }
    }
}
