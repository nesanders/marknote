/*
 *   SPDX-License-Identifier: GPL-2.0-or-later
 *   SPDX-FileCopyrightText: 2021 Mathis Brüchert <mbb-mail@gmx.de>
 *   SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>
 */

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.marknote
import org.kde.marknote.settings
import org.kde.kirigamiaddons.delegates as Delegates
import org.kde.kirigamiaddons.statefulapp as StatetfulApp
import org.kde.kirigamiaddons.components as Components

StatetfulApp.StatefulWindow {
    id: root

    property int minWideScreenWidth: 600
    property bool isWideScreen: width >= minWideScreenWidth && !Config.fillWindow
    property int normalColumnWidth: Kirigami.Units.gridUnit * 15
    property double maximalColumWidthPercentage: 0.45
    property int minimalColumnWidth: Kirigami.Units.gridUnit * 10
    property bool columnModeDelayed: false
    property int currentWidth: Config.columnWidth > 0 ? Config.columnWidth : normalColumnWidth
    property var currentDocument: null

    minimumWidth: Kirigami.Settings.isMobile ? Kirigami.Units.gridUnit * 10 : Kirigami.Units.gridUnit * 22
    minimumHeight: Kirigami.Settings.isMobile ? Kirigami.Units.gridUnit * 10 : Kirigami.Units.gridUnit * 20
    application: App
    windowName: 'main'
    visible: false

    color: "transparent"
    background: Rectangle {
        Kirigami.Theme.colorSet: Kirigami.Theme.View
        Kirigami.Theme.inherit: false

        color: Config.useTranslucentBackground
        ? Qt.rgba(Kirigami.Theme.backgroundColor.r, Kirigami.Theme.backgroundColor.g, Kirigami.Theme.backgroundColor.b, Config.backgroundOpacity)
        : Kirigami.Theme.backgroundColor
    }

    onIsWideScreenChanged: Kirigami.Settings.isMobile ? drawer.close() : (!isWideScreen || !Config.showNotebooks ? drawer.close() : drawer.open())

    // After switching to one column (the column view settles first), show the editor.
    Timer {
        id: showEditorTimer
        interval: Kirigami.Units.longDuration + 50
        onTriggered: {
            if (root.pageStack.depth >= 2) {
                root.pageStack.currentIndex = root.pageStack.depth - 1;
            }
        }
    }

    // View › Show Notebooks / Show Note List.
    Connections {
        target: Config
        function onShowNoteListChanged(): void {
            // One column left: the editor, not the list.
            if (!Config.showNoteList) {
                showEditorTimer.restart();
            }
        }
        function onShowNotebooksChanged(): void {
            if (Config.showNotebooks && root.isWideScreen && !Kirigami.Settings.isMobile) {
                drawer.open();
            } else {
                drawer.close();
            }
        }
    }
    /// The note list's width as it fits the window (View › Focus Mode hides it).
    readonly property int listWidth: Math.round(Math.max(minimalColumnWidth, Math.min(maximalColumnWidth, currentWidth)) * listShare)
    // Not above half of what the notebooks sidebar leaves: the editor is at least as wide as the
    // list (FixedColumns), and with no room for both the list slid under the sidebar.
    readonly property int maximalColumnWidth: Math.floor(Math.min(root.width * maximalColumWidthPercentage, root.pageStack.width / 2))
    property real listShare: Config.fillWindow ? 0 : 1
    Behavior on listShare {
        NumberAnimation {
            duration: Kirigami.Units.shortDuration * 2
            easing.type: Easing.InOutQuart
        }
    }
    Binding {
        target: root.pageStack
        property: "defaultColumnWidth"
        value: root.listWidth
    }

    function safePush(moduleUri: string, typeName: string, properties = {}): void {
        let component = Qt.createComponent(moduleUri, typeName);

        function tryPush() {
            if (component.status === Component.Ready) {
                // Search the stack for an existing instance of this page type
                let alreadyExists = false;
                for (let i = 0; i < root.pageStack.items.length; i++) {
                    if (root.pageStack.items[i].objectName !== null && root.pageStack.items[i].objectName === typeName) {
                        alreadyExists = true;
                        break;
                    }
                }

                // Only create and push if it's not already there
                if (!alreadyExists) {
                    const spare = typeName === "RichEditPage" ? root.takeSpare() : null;
                    let page = spare ?? component.createObject(pageStack, properties);
                    if (page) {
                        root.pageStack.push(page);
                        if (!root.visible) root.visible = true;
                    }
                    if (spare) {
                        spare.shown();
                    }
                }
            } else if (component.status === Component.Error) {
                console.error("Failed to load " + typeName + ":", component.errorString());
            }
        }

        component.statusChanged.connect(tryPush);
        tryPush();
    }

    // The page a note is edited in is made ahead of time, bit by bit while
    // nothing else is to do: made when the first note was opened, it kept the
    // window from responding for half a second (and again after each change of
    // notebook, which closes the page). There is one while no note is open. It
    // is in no window until then: nothing of it shows or takes a shortcut.
    property var sparePage: null
    property var spareIncubator: null // while it is being made
    readonly property bool spareWanted: root.visible && root.pageStack.depth === 1 && NavigationController.notebookPath.length > 0 && NavigationController.notePath.length === 0
    /// Keeps the page alive that came from here (it has no other owner).
    property var usedSpare: null

    Timer {
        interval: 500 // the list of notes first
        // (While the page's types are read, nothing else can be made.)
        running: root.spareWanted && !root.sparePage && !root.spareIncubator && (!root.inWindowMenuBar || root.menuBar.status === Loader.Ready)
        onTriggered: root.makeSpare()
    }

    function makeSpare(): void {
        const component = Qt.createComponent("org.kde.marknote", "RichEditPage", Component.Asynchronous, root);
        const make = () => {
            if (component.status !== Component.Ready || !root.spareWanted || root.sparePage || root.spareIncubator) {
                return;
            }
            const incubator = component.incubateObject(null, {}, Qt.Asynchronous);
            const finish = () => {
                if (incubator.status === Component.Ready) {
                    root.sparePage = incubator.object;
                }
                if (incubator.status !== Component.Loading) {
                    root.spareIncubator = null;
                }
            };
            root.spareIncubator = incubator;
            incubator.onStatusChanged = finish;
            finish();
        };
        if (component.status === Component.Loading) {
            component.statusChanged.connect(make);
        } else {
            make();
        }
    }

    function takeSpare(): var {
        if (root.spareIncubator) {
            root.spareIncubator.forceCompletion(); // what is left of it, now
        }
        root.usedSpare = root.sparePage;
        root.sparePage = null;
        return root.usedSpare;
    }

    pageStack {
        globalToolBar {
            style: Kirigami.Settings.isMobile ? Kirigami.ApplicationHeaderStyle.Titles : Kirigami.ApplicationHeaderStyle.Auto
            showNavigationButtons: Config.fillWindow ? Kirigami.ApplicationHeaderStyle.None : Kirigami.ApplicationHeaderStyle.ShowBackButton
        }
        columnView {
            // Without the note list (View › Show Note List), only the editor is shown.
            columnResizeMode: (root.isWideScreen || (!drawer.opened && drawer.position > 0)) && pageStack.depth >= 2 && Config.showNoteList ?
            Kirigami.ColumnView.FixedColumns : Kirigami.ColumnView.SingleColumn
        }
    }

    // The notebooks sidebar's right edge: drag to resize it.
    MouseArea {
        id: sidebarResizeArea
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        parent: root.overlay
        visible: drawer.opened && drawer.position >= 1 && Config.expandedSidebar && !Kirigami.Settings.isMobile && root.isWideScreen
        x: drawer.width - width / 2
        width: Kirigami.Units.smallSpacing * 2
        z: root.z + 1
        preventStealing: true
        cursorShape: Qt.SplitHCursor
        property real startX: 0
        property real startWidth: 0
        onPressed: mouse => {
            startX = mapToItem(null, mouse.x, 0).x;
            startWidth = drawer.expandedWidth;
        }
        onPositionChanged: mouse => {
            if (pressed) {
                Config.sidebarWidth = Math.round(startWidth + mapToItem(null, mouse.x, 0).x - startX);
            }
        }
        onReleased: {
            Config.sidebarWidth = Math.round(drawer.expandedWidth);
            Config.save();
        }
        onDoubleClicked: {
            Config.sidebarWidth = 0; // back to the default width
            Config.save();
        }
    }

    MouseArea {
        id: collumnResizeArea
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        parent: root.pageStack // where the columns are, wherever the window and the notebooks sidebar are
        visible: pageStack.columnView.columnResizeMode !== Kirigami.ColumnView.SingleColumn
        x: root.listWidth - width / 2
        width: Kirigami.Units.smallSpacing * 2
        z: 1000 // above the pages and their headers
        cursorShape: Qt.SplitHCursor
        hoverEnabled: true
        preventStealing: true // from the note's own drag (selecting blocks), beside it
        property real startX: 0
        property real startWidth: 0

        // Measured in the window: this area moves along while it is dragged.
        onPressed: mouse => {
            startX = mapToItem(null, mouse.x, 0).x;
            startWidth = root.listWidth;
        }
        onPositionChanged: mouse => {
            if (pressed) {
                const wanted = startWidth + mapToItem(null, mouse.x, 0).x - startX;
                root.currentWidth = Math.round(Math.max(root.minimalColumnWidth, Math.min(root.maximalColumnWidth, wanted)));
            }
        }
        onReleased: {
            Config.columnWidth = root.currentWidth;
            Config.save();
        }
        onDoubleClicked: {
            root.currentWidth = root.normalColumnWidth; // back to the default width
            Config.columnWidth = 0;
            Config.save();
        }

        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 2
            height: parent.height
            color: Kirigami.Theme.highlightColor
            visible: collumnResizeArea.containsMouse || collumnResizeArea.pressed
        }
    }

    Connections {
        target: typeof KRunner !== "undefined" ? KRunner : null

        function onNotebookSelected(path) {
            root.raise()
            root.requestActivate()

            NavigationController.notebookPath = path
            pageStack.clear()
            safePush("org.kde.marknote", "NotesPage");
            safePush("org.kde.marknote", "RichEditPage");
            bottomDrawer.close()
        }
    }

    Kirigami.Action {
        fromQAction: App.action('open_about_page')
    }

    Binding {
        target: NotebookTags
        property: "notebook"
        value: NavigationController.notebookPath
    }

    // (NotesPage and WelcomePage use these too.)
    Kirigami.Action {
        id: newNotebookAction
        fromQAction: App.action('add_notebook')
    }

    Kirigami.Action {
        id: newNoteAction
        fromQAction: App.action('add_note')
    }

    function toggleSidebar(): void {
        Config.expandedSidebar = !Config.expandedSidebar;
        Config.save();
    }

    Shortcut {
        sequence: "Ctrl+Shift+S"
        onActivated: root.toggleSidebar()
    }

    readonly property bool inWindowMenuBar: !Kirigami.Settings.isMobile && Qt.platform.os !== "osx" && Config.showMenubar

    property AppActions appActions: AppActions {
        window: root
    }

    // Its hundred entries are made once the window is there, in the room kept for them.
    menuBar: Loader {
        active: root.inWindowMenuBar
        visible: active
        asynchronous: true
        height: item ? item.implicitHeight : Math.max(Kirigami.Units.gridUnit, Math.ceil(menuTitle.height)) + Kirigami.Units.smallSpacing * 2
        FontMetrics {
            id: menuTitle
        }
        sourceComponent: AppMenuBar {
            actions: root.appActions
            window: root
        }
    }

    // Native/global menu (macOS, Plasma global menu applet) when the in-window one is off.
    Loader {
        id: globalMenuLoader
        active: !Kirigami.Settings.isMobile && !root.inWindowMenuBar
        sourceComponent: GlobalMenuBar {}
    }

    /// Takes the last page away, with what is typed in it saved.
    function closePage(): void {
        const page = root.pageStack.pop();
        if (!page) {
            return;
        }
        if (typeof page.leaveNote === "function") {
            page.leaveNote();
            page.saved = true;
        }
        if (page === root.usedSpare) {
            root.usedSpare = null;
        }
        page.destroy();
    }

    function findPage(name: string): var {
        for (let i = 0; i < root.pageStack.items.length; i++) {
            const page = root.pageStack.items[i];
            if (page && page.objectName === name) {
                return page;
            }
        }
        return null;
    }

    function openNewEntryDialog(type: int, parentPath: string): void {
        const page = root.findPage("NotesPage");
        if (page) {
            page.openNewEntryDialog(type, parentPath);
        }
    }

    /// A note by some letters of its name (Ctrl+P).
    property var quickOpenDialog: null
    function openQuickOpen(): void {
        if (root.quickOpenDialog?.visible) {
            return;
        }
        const component = Qt.createComponent("org.kde.marknote", "QuickOpenDialog");
        if (component.status !== Component.Ready) {
            console.error(component.errorString());
            return;
        }
        const dialog = component.createObject(root, {});
        dialog.notePicked.connect((path) => {
            EditorActions.openNoteAt(path);
        });
        root.quickOpenDialog = dialog;
        dialog.open();
        dialog.takeKeys();
    }
    Shortcut {
        sequence: "Ctrl+Alt+O" // (Kate's)
        onActivated: root.openQuickOpen()
    }
    Connections {
        target: NavigationController
        function onNotePathChanged(): void {
            if (NavigationController.notePath.length > 0) QuickOpenHelper.opened(NavigationController.absoluteNotePath);
        }
    }

    function openIconPicker(url: url, isFolder: bool, name: string): void {
        const component = Qt.createComponent("org.kde.marknote", "IconPickerDialog");
        if (component.status !== Component.Ready) {
            console.error(component.errorString());
            return;
        }
        component.createObject(root, { targetUrl: url, isFolder: isFolder, targetName: name }).open();
    }

    function openSyncDialog(path: string, name: string): void {
        const component = Qt.createComponent("org.kde.marknote", "NotebookSyncDialog");
        if (component.status !== Component.Ready) {
            console.error(component.errorString());
            return;
        }
        component.createObject(root, { notebookPath: path, notebookName: name }).open();
    }

    /// The link of a note's Google Doc and how to share it (GoogleDocShareDialog).
    function openGoogleDocShare(docUrl: string): void {
        if (!docUrl) {
            return;
        }
        const component = Qt.createComponent("org.kde.marknote", "GoogleDocShareDialog");
        if (component.status !== Component.Ready) {
            console.error(component.errorString());
            return;
        }
        component.createObject(root, { url: docUrl }).open();
    }

    /// Copies a note's Google Doc link (docs/gdocs.md) and says so.
    function copyGoogleDocLink(docUrl: string): void {
        if (!docUrl) {
            return;
        }
        ReviewHelper.setClipboardText(docUrl);
        root.showPassiveNotification(i18nc("@info", "Link copied"));
    }

    /// Version History… of a note (its earlier versions; restore one).
    function openVersionHistory(path: string, name: string): void {
        if (!path) {
            return;
        }
        const component = Qt.createComponent("org.kde.marknote", "VersionHistoryDialog");
        if (component.status !== Component.Ready) {
            console.error(component.errorString());
            return;
        }
        component.createObject(root, { notePath: path, noteName: name }).open();
    }

    function openTagEditor(url: url, name: string): void {
        const component = Qt.createComponent("org.kde.marknote", "TagEditorDialog");
        if (component.status !== Component.Ready) {
            console.error(component.errorString());
            return;
        }
        component.createObject(root, { noteUrl: url, noteName: name }).open();
    }

    // Coming back to the window: look for changes made elsewhere (at most every 2 min).
    onActiveChanged: if (active) SyncManager.syncAllInBackground(120)

    Connections {
        target: Vaults
        function onNotice(message: string): void {
            root.showPassiveNotification(message, "long");
        }
    }

    Connections {
        target: NoteMetadata
        function onStatusMessage(message: string): void {
            root.showPassiveNotification(message, "long");
        }
    }

    Connections {
        target: SyncManager

        function onFilesChanged(fileUrls: list<url>, filePaths: list<string>): void {
            NoteMetadata.filesChanged(filePaths);
        }

        function onSyncFinished(notebookPath: string, ok: bool, summary: string, errors: list<string>, background: bool, received: int): void {
            const name = notebookPath.split("/").filter(p => p.length > 0).pop() ?? "";
            if (background) {
                // Quiet unless something arrived; failures show on the sync button.
                if (received > 0) {
                    root.showPassiveNotification(i18ncp("@info:status %2 is a notebook", "%2: 1 note updated by sync", "%2: %1 notes updated by sync", received, name));
                }
                return;
            }
            if (ok) {
                root.showPassiveNotification(i18nc("@info:status %1 is a notebook, %2 a summary", "%1: %2", name, summary));
            } else {
                root.showPassiveNotification(i18nc("@info:status %1 is a notebook, %2 the first error", "Sync of %1 failed: %2", name, errors.length > 0 ? errors[0] : summary), "long");
            }
        }
    }

    Connections {
        target: App

        function onNewNotebook(): void {
            const component = Qt.createComponent("org.kde.marknote", "NotebookMetadataDialog");
            const dialog = component.createObject(root, {
                mode: NotebookMetadataDialog.Mode.Add,
                model: noteBooksModel,
            });
            dialog.open();
        }

        function onNewNote(): void {
            if (NavigationController.notebookPath.length === 0) {
                root.showPassiveNotification(
                    i18nc("@info:status", "Unable to create a new note, you need to create a notebook first."),
                                             "long",
                                             i18nc("@action:button", "Create Notebook"),
                                             () => { newNotebookAction.trigger(); });
                return;
            }
        }

        function onPreferences(): void {
            settingsView.open();
        }

        function onImportFromMaildir(): void {
            const component = Qt.createComponent("org.kde.marknote", "ImportMaildirDialog");
            if (component.status !== Component.Ready) {
                console.error(component.errorString());
                return;
            }
            const dialog = component.createObject(root, {
                mode: ImportMaildirDialog.Mode.Maildir,
                model: noteBooksModel,
            });
            dialog.open();
        }

        function onImportFromKNotes(): void {
            const component = Qt.createComponent("org.kde.marknote", "ImportMaildirDialog");
            if (component.status !== Component.Ready) {
                console.error(component.errorString());
                return;
            }
            const dialog = component.createObject(root, {
                mode: ImportMaildirDialog.Mode.KNotes,
                model: noteBooksModel,
            });
            dialog.open();
        }

        function onOpenKCommandBarAction(): void {
            try {
                if (App.actionsModel) {
                    App.actionsModel.filterString = "";
                }
            } catch (e) {
            }
        }
    }

    CommandBarHelper {
        id: commandBarHelper
        application: App
        storagePath: Config.storage

        onNavigateToNote: (notebookPath, notePath) => {
            root.raise();
            root.requestActivate();
            NavigationController.notebookPath = notebookPath;
            NavigationController.notePath = notePath;
        }
    }

    MarkNoteSettings {
        id: settingsView
        window: root
        application: App
    }

    Component.onCompleted: {
        Config.fillWindow = false;
        if (typeof KRunner !== "undefined") {
            KRunner.model = noteBooksModel;
        }

        Kirigami.Settings.isMobile ? drawer.close() : (!isWideScreen ? drawer.close() : drawer.open());
        NavigationController.mobileMode = Kirigami.Settings.isMobile;
        if (noteBooksModel.rowCount() !== 0) {
            NavigationController.notebookPath = noteBooksModel.data(noteBooksModel.index(0, 0), NoteBooksModel.Path);
        } else {
            safePush("org.kde.marknote", "WelcomePage");
        }
    }

    function openBottomDrawer(): void {
        bottomDrawer.open()
    }

    Connections {
        target: Kirigami.Settings
        function onIsMobileChanged(): void {
            NavigationController.mobileMode = Kirigami.Settings.isMobile;
        }
    }

    Connections {
        target: NavigationController

        function onNotebookPathChanged(): void {
            if (NavigationController.notePath.length === 0) {
                while (root.pageStack.depth > 1) {
                    root.closePage();
                }
            }
            // Only clear and push if we aren't already on the NotesPage
            if (root.pageStack.depth === 0 || (root.pageStack.items[0] && root.pageStack.items[0].objectName !== "NotesPage")) {
                root.pageStack.clear();
                safePush("org.kde.marknote", "NotesPage");
            }
        }

        function onNotePathChanged(): void {
            if (NavigationController.notePath.length > 0) {
                const hasEditPage = root.pageStack.items.some(item => item.objectName === "RichEditPage") || root.pageStack.items.some(item => item.objectName === "RawEditPage");

                // If NotesPage is already loading or present, just append the EditPage
                if (!hasEditPage) {
                    safePush("org.kde.marknote", "RichEditPage");
                }
            } else {
                while (root.pageStack.depth > 1) {
                    root.closePage();
                }
            }
        }

        function onSourceModeChanged(): void {
            // when this is called, then navigate to raw/rich edit page with same note path
            if (NavigationController.notebookPath.length > 0 && NavigationController.notePath.length > 0) {
                if (root.pageStack.items[0].objectName === "NotesPage" && root.pageStack.depth === 2){
                    if (root.pageStack.items[1].objectName === "RichEditPage"){
                        root.closePage();
                        safePush("org.kde.marknote", "RawEditPage");
                    } else if (root.pageStack.items[1].objectName === "RawEditPage"){
                        root.closePage();
                        safePush("org.kde.marknote", "RichEditPage");
                    }
                }
            }
        }
    }

    globalDrawer: Kirigami.OverlayDrawer {
        id: drawer

        Behavior on width {
            enabled: !sidebarResizeArea.pressed
            NumberAnimation {
                duration: Kirigami.Units.longDuration * 2
                easing.type: Easing.InOutQuart
            }
        }

        Component.onCompleted: if (Config.fillWindow === true || Kirigami.Settings.isMobile === true || !Config.showNotebooks) { drawer.close() }

        NoteBooksModel {
            id: noteBooksModel
            storagePath: Config.storage
            onNoteBookRenamed: (oldName, newName, path) => {
                if (NavigationController.notebookName === oldName) {
                    NavigationController.notebookPath = path;
                }
            }
        }

        Kirigami.Theme.colorSet: Kirigami.Theme.Window
        modal: Kirigami.Settings.isMobile
        // Drag the right edge to resize (View › Show Notebook Names collapses it to icons).
        property double expandedWidth: Config.sidebarWidth > 0
            ? Math.max(9 * Kirigami.Units.gridUnit, Math.min(Config.sidebarWidth, 24 * Kirigami.Units.gridUnit))
            : 13 * Kirigami.Units.gridUnit
        property double normalWidth: 80
        width: Config.expandedSidebar ? expandedWidth : normalWidth
        leftPadding: 0
        rightPadding: 0
        topPadding: 0
        bottomPadding: 0

        contentItem: ColumnLayout {
            spacing: 0

            Behavior on x {
                NumberAnimation {
                    duration: Kirigami.Units.mediumDuration * 2
                    easing.type: Easing.InOutQuart
                }
            }

            Controls.ToolBar {
                Layout.fillWidth: true
                Layout.preferredHeight: root.pageStack.globalToolBar.preferredHeight
                leftPadding: 0
                rightPadding: 0

                contentItem: Item {
                    Controls.ToolButton {
                        id: menuButton
                        visible: !root.inWindowMenuBar
                        x: Config.expandedSidebar ? Kirigami.Units.smallSpacing : (drawer.normalWidth / 2) - (width / 2)
                        display: Controls.AbstractButton.IconOnly
                        text: i18nc("@action:button", "Show Menu")
                        icon.name: "application-menu-symbolic"
                        anchors.verticalCenter: parent.verticalCenter
                        down: pressed || (menuItem?.visible ?? false)

                        function openMenu(): void {
                            if (!menuItem) {
                                menuItem = optionMenu.createObject(menuButton) as Controls.Menu;
                            }
                            if (!menuItem.visible) {
                                menuItem.open();
                            } else {
                                menuItem.dismiss()
                            }
                        }

                        // (Opened when it was pressed, it closed again when it was let go.)
                        onClicked: openMenu()
                        Keys.onReturnPressed: openMenu()
                        Keys.onEnterPressed: openMenu()
                        Accessible.role: Accessible.ButtonMenu
                        Accessible.onPressAction: openMenu()

                        Controls.ToolTip.visible: hovered && !down
                        Controls.ToolTip.text: text
                        Controls.ToolTip.delay: Kirigami.Units.toolTipDelay

                        Behavior on x {
                            NumberAnimation {
                                duration: Kirigami.Units.longDuration * 2
                                easing.type: Easing.InOutQuart
                            }
                        }

                        property Controls.Menu menuItem: null // made when it is first opened

                        Component {
                            id: optionMenu
                            Controls.Menu {
                                y: menuButton.height
                                closePolicy: Controls.Popup.CloseOnEscape | Controls.Popup.CloseOnPressOutsideParent

                                Kirigami.Action { fromQAction: App.action('add_notebook') }
                                Kirigami.Action { fromQAction: App.action('add_note') }

                                Controls.Menu {
                                    title: i18nc("@title:menu", "Import")
                                    icon.name: "kontact-import-wizard"
                                    Kirigami.Action { fromQAction: App.action('import_maildir') }
                                    Kirigami.Action { fromQAction: App.action('import_knotes') }
                                }

                                Controls.MenuSeparator {}

                                Controls.Menu {
                                    title: i18nc("@title:menu", "Sort Notes List")
                                    icon.name: "view-sort"

                                    Controls.MenuItem {
                                        id: sortName
                                        checkable: true
                                        text: i18n("by Name")
                                        icon.name: "sort-name"
                                        autoExclusive: true
                                        onClicked: {
                                            Config.sortBehaviour = "sort-name";
                                            Config.save();
                                        }
                                        checked: Config.sortBehaviour == "sort-name"
                                    }

                                    Controls.MenuItem {
                                        id: sortDate
                                        checkable: true
                                        text: i18n("by Date")
                                        icon.name: "view-sort-descending"
                                        autoExclusive: true
                                        onClicked: {
                                            Config.sortBehaviour = "sort-date";
                                            Config.save();
                                        }
                                        checked: Config.sortBehaviour == "sort-date"
                                    }

                                    Controls.MenuItem {
                                        checkable: true
                                        text: i18n("Manually (drag to arrange)")
                                        icon.name: "view-sort"
                                        autoExclusive: true
                                        onClicked: {
                                            Config.sortBehaviour = "sort-manual";
                                            Config.save();
                                        }
                                        checked: Config.sortBehaviour == "sort-manual"
                                    }
                                }

                                Kirigami.Action { fromQAction: App.action('open_kcommand_bar') }
                                Kirigami.Action { fromQAction: App.action('options_configure') }
                                Controls.MenuSeparator {}

                                Controls.MenuItem {
                                    text: Config.expandedSidebar ? i18n("Collapse Sidebar") : i18n("Expand Sidebar")
                                    icon.name: Config.expandedSidebar ? "sidebar-collapse-left" : "sidebar-expand-left"
                                    onClicked: root.toggleSidebar()
                                }
                            }
                        }
                    }

                    Kirigami.Heading {
                        text: i18nc("Application name", "Marknote")
                        horizontalAlignment: Qt.AlignHCenter
                        opacity: Config.expandedSidebar ? 1 : 0
                        width: parent.width
                        anchors.verticalCenter: parent.verticalCenter
                        Behavior on opacity {
                            NumberAnimation {
                                duration: Kirigami.Units.longDuration * 2
                                easing.type: Easing.InOutQuart
                            }
                        }
                    }

                    Controls.ToolButton {
                        icon.name: "sidebar-collapse-left"
                        onClicked: root.toggleSidebar()
                        x: drawer.width - width - Kirigami.Units.smallSpacing
                        anchors.verticalCenter: parent.verticalCenter
                        opacity: Config.expandedSidebar ? 1 : 0
                        enabled: Config.expandedSidebar
                        Behavior on opacity {
                            NumberAnimation {
                                duration: Kirigami.Units.longDuration * 2
                                easing.type: Easing.InOutQuart
                            }
                        }
                    }
                }
            }

            Controls.ScrollView {
                Layout.fillHeight: true
                Layout.fillWidth: true
                Controls.ScrollBar.vertical.interactive: false

                ListView {
                    spacing: 0

                    populate: Transition {
                        NumberAnimation {
                            property: "opacity"
                            from: 0.0
                            to: 1.0
                            duration: Kirigami.Units.longDuration
                            easing.type: Easing.OutQuart
                        }
                    }

                    add: Transition {
                        NumberAnimation {
                            property: "opacity"
                            from: 0.0
                            to: 1.0
                            duration: Kirigami.Units.longDuration
                            easing.type: Easing.InOutQuart
                        }
                    }

                    addDisplaced: Transition {
                        NumberAnimation {
                            properties: "x,y"
                            duration: Kirigami.Units.longDuration
                            easing.type: Easing.InOutQuart
                        }
                    }

                    displaced: Transition {
                        NumberAnimation {
                            properties: "x,y"
                            duration: Kirigami.Units.longDuration
                            easing.type: Easing.InOutQuart
                        }
                    }

                    move: Transition {
                        NumberAnimation {
                            properties: "x,y"
                            duration: Kirigami.Units.longDuration
                            easing.type: Easing.InOutQuart
                        }
                    }

                    moveDisplaced: Transition {
                        NumberAnimation {
                            properties: "x,y"
                            duration: Kirigami.Units.longDuration
                            easing.type: Easing.InOutQuart
                        }
                    }

                    remove: Transition {
                        NumberAnimation {
                            property: "opacity"
                            from: 1.0
                            to: 0.0
                            duration: Kirigami.Units.longDuration
                            easing.type: Easing.InQuart
                        }
                    }

                    removeDisplaced: Transition {
                        NumberAnimation {
                            properties: "x,y"
                            duration: Kirigami.Units.longDuration
                            easing.type: Easing.InOutQuart
                        }
                    }

                    id: notebookList
                    clip: true
                    model: noteBooksModel
                    delegate: NotebookDelegate {
                        model: noteBooksModel
                    }

                    // Right-click on empty sidebar space; notebooks have their own menu.
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: (eventPoint) => {
                            const p = eventPoint.position;
                            if (notebookList.indexAt(p.x + notebookList.contentX, p.y + notebookList.contentY) === -1) {
                                sidebarMenu.popup();
                            }
                        }
                    }
                    TapHandler {
                        acceptedDevices: PointerDevice.TouchScreen
                        onLongPressed: {
                            const p = point.position;
                            if (notebookList.indexAt(p.x + notebookList.contentX, p.y + notebookList.contentY) === -1) {
                                sidebarMenu.popup();
                            }
                        }
                    }

                    Controls.Menu {
                        id: sidebarMenu

                        Controls.MenuItem {
                            text: i18nc("@action:inmenu", "New Notebook…")
                            icon.name: "list-add"
                            onTriggered: App.action('add_notebook').trigger()
                        }
                        Controls.Menu {
                            title: i18nc("@title:menu", "Import")
                            icon.name: "document-import"
                            Controls.MenuItem {
                                text: i18nc("@action:inmenu", "Import from KNotes")
                                icon.name: "knotes-symbolic"
                                onTriggered: App.action('import_knotes').trigger()
                            }
                            Controls.MenuItem {
                                text: i18nc("@action:inmenu", "Import from Maildir")
                                icon.name: "folder-mail"
                                onTriggered: App.action('import_maildir').trigger()
                            }
                        }
                        Controls.MenuSeparator {}
                        Controls.MenuItem { action: root.appActions.showSidebar }
                    }
                }
            }

            // Tags of the current notebook; clicking one filters the notes list.
            ColumnLayout {
                id: sidebarTags
                readonly property var tags: NotebookTags.tags
                visible: Config.expandedSidebar && tags.length > 0
                Layout.fillWidth: true
                Layout.maximumHeight: drawer.height * 0.45
                Layout.bottomMargin: Kirigami.Units.smallSpacing
                spacing: 0

                Kirigami.ListSectionHeader {
                    Layout.fillWidth: true
                    text: i18nc("@title sidebar section", "Tags")
                }

                Controls.ScrollView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: Math.min(tagListView.contentHeight, drawer.height * 0.4)

                    ListView {
                        id: tagListView
                        clip: true
                        model: sidebarTags.tags
                        delegate: Delegates.RoundedItemDelegate {
                            id: tagDelegate
                            required property var modelData
                            required property int index
                            width: ListView.view.width
                            text: modelData.name
                            highlighted: FilterState.tags.indexOf(modelData.name) !== -1
                            onClicked: FilterState.toggleTag(modelData.name)
                            Accessible.description: highlighted ? i18nc("@info:accessibility", "Filtering by this tag") : ""

                            contentItem: RowLayout {
                                spacing: Kirigami.Units.smallSpacing
                                Kirigami.Icon {
                                    source: "tag"
                                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                }
                                Controls.Label {
                                    text: tagDelegate.modelData.name
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Controls.Label {
                                    text: tagDelegate.modelData.count
                                    color: Kirigami.Theme.disabledTextColor
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Components.BottomDrawer {
        id: bottomDrawer

        headerContentItem: RowLayout {
            spacing: Kirigami.Units.smallSpacing
            Kirigami.Heading { text: i18n("Your Notebooks") }
            Item { Layout.fillWidth: true }
            Controls.ToolButton {
                icon.name: "list-add"
                onClicked: {
                    newNotebookAction.trigger();
                    bottomDrawer.close()
                }
            }
        }

        drawerContentItem: ColumnLayout {
            Repeater {
                model: noteBooksModel
                delegate: Delegates.RoundedItemDelegate {
                    id: drawerDelegateItem
                    required property int index
                    required property string name
                    required property string path
                    required property string iconName
                    required property string color

                    Layout.fillWidth: true

                    contentItem: RowLayout {
                        Kirigami.Icon {
                            isMask: true
                            source: iconName
                            implicitHeight: Kirigami.Units.gridUnit * 1.2
                        }
                        Controls.Label { text: name; textFormat: Text.PlainText }
                        Item { Layout.fillWidth: true }
                        Controls.ToolButton {
                            display: Controls.AbstractButton.IconOnly
                            action: NotebookDeleteAction {
                                path: drawerDelegateItem.path
                                name: drawerDelegateItem.name
                                model: noteBooksModel
                            }
                        }
                    }

                    onClicked: {
                        bottomDrawer.close()
                        Kirigami.Theme.highlightColor = drawerDelegateItem.color
                        NavigationController.notebookPath = drawerDelegateItem.path
                        pageStack.clear()
                        safePush("org.kde.marknote", "NotesPage");
                    }
                }
            }
            Item { implicitHeight: Kirigami.Units.largeSpacing * 3 }
        }
    }
}
