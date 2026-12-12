// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.kirigami as Kirigami
import org.kde.marknote

/// Where an action goes (docs/todo.md, "Actions"): every to-do list of the
/// notebook, "Inbox" first, with a search box. The list is built when the
/// popup opens (the notes are read in the background first), not before.
QQC2.Popup {
    id: root

    /// The note being edited (its model, file and notebook): it counts as it is now.
    property var model: null
    property string notePath
    property string notebookPath
    /// What is chosen now (a card's place): the note file and the list's number, or the Inbox.
    property string currentFile: ""
    property int currentBlock: -1
    property bool currentInbox: false

    /// An entry of the list was chosen: {label, open, inbox, file, block, key}.
    signal chosen(var entry)

    property var entries: []
    property int skipped: 0
    property bool loading: false

    readonly property string query: searchField.text.trim().toLowerCase()
    readonly property var shown: root.query.length === 0 ? root.entries : root.entries.filter(e => e.label.toLowerCase().indexOf(root.query) !== -1)

    function openAt(anchor: Item): void {
        root.parent = anchor;
        // Under the anchor, its right edge in line with the anchor's; inside the window.
        const overlay = QQC2.Overlay.overlay;
        const gap = Kirigami.Units.smallSpacing;
        const p = anchor.mapToItem(overlay, 0, 0);
        let x = anchor.width - root.implicitWidth;
        if (p.x + x < gap) {
            x = gap - p.x;
        }
        if (p.x + x + root.implicitWidth > overlay.width - gap) {
            x = overlay.width - gap - root.implicitWidth - p.x;
        }
        let y = anchor.height + gap;
        if (p.y + y + root.implicitHeight > overlay.height - gap && p.y - gap - root.implicitHeight > 0) {
            y = -root.implicitHeight - gap; // no room below: above
        }
        root.x = x;
        root.y = y;
        root.reload();
        root.open();
    }

    function reload(): void {
        if (ActionHelper.prepare(root.notebookPath)) {
            root.load();
        } else {
            root.loading = true;
        }
    }

    function load(): void {
        const r = ActionHelper.destinations(root.model, root.notePath, root.notebookPath);
        root.entries = r.entries;
        root.skipped = r.skipped;
        root.loading = false;
    }

    function isCurrent(entry: var): bool {
        if (entry.inbox) {
            return root.currentInbox;
        }
        return !root.currentInbox && entry.file === root.currentFile && entry.block === root.currentBlock;
    }

    function choose(index: int): void {
        const entry = root.shown[index];
        if (entry) {
            root.close();
            root.chosen(entry);
        }
    }

    Connections {
        target: ActionHelper
        function onReady(notebook: string): void {
            if (root.loading && notebook === root.notebookPath) {
                root.load();
            }
        }
    }

    onOpened: {
        searchField.text = "";
        list.currentIndex = 0;
        searchField.forceActiveFocus();
    }

    modal: false
    focus: true
    closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutside
    padding: Kirigami.Units.smallSpacing
    implicitWidth: Kirigami.Units.gridUnit * 24
    implicitHeight: Math.min(Kirigami.Units.gridUnit * 22, contentItem.implicitHeight + topPadding + bottomPadding)

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Kirigami.SearchField {
            id: searchField
            Layout.fillWidth: true
            visible: root.entries.length > 6 || root.query.length > 0
            placeholderText: i18nc("@info:placeholder", "Find a list…")
            focusSequences: []
            onTextChanged: list.currentIndex = 0
            Keys.onDownPressed: list.currentIndex = Math.min(list.currentIndex + 1, list.count - 1)
            Keys.onUpPressed: list.currentIndex = Math.max(list.currentIndex - 1, 0)
            Keys.onReturnPressed: root.choose(list.currentIndex)
            Keys.onEnterPressed: root.choose(list.currentIndex)
        }

        QQC2.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: root.loading
            running: visible
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Math.min(contentHeight, Kirigami.Units.gridUnit * 17)
            visible: !root.loading
            clip: true
            rightMargin: contentHeight > height ? Kirigami.Units.gridUnit : 0 // room for the scroll bar
            model: root.shown
            currentIndex: 0
            highlightMoveDuration: 0
            reuseItems: true
            onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
            QQC2.ScrollBar.vertical: QQC2.ScrollBar {}

            delegate: QQC2.ItemDelegate {
                id: entry
                required property var modelData
                required property int index
                width: ListView.view.width
                highlighted: ListView.isCurrentItem
                onClicked: root.choose(index)
                hoverEnabled: true
                onHoveredChanged: if (hovered) list.currentIndex = index

                contentItem: RowLayout {
                    spacing: Kirigami.Units.smallSpacing

                    // A fixed column for the check mark, so labels line up whether chosen or not.
                    Item {
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                        Kirigami.Icon {
                            anchors.fill: parent
                            source: "checkmark"
                            visible: root.isCurrent(entry.modelData)
                            isMask: true
                            color: entry.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                        }
                    }
                    Kirigami.Icon {
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                        source: entry.modelData.inbox ? "mail-folder-inbox" : "view-list-details"
                        opacity: 0.7
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: entry.modelData.label
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        color: entry.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                    }
                }
            }
        }

        QQC2.Label {
            Layout.fillWidth: true
            visible: !root.loading && root.skipped > 0
            text: i18ncp("@info", "%1 note is locked or could not be read, so its lists are not shown.", "%1 notes are locked or could not be read, so their lists are not shown.", root.skipped)
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.disabledTextColor
            wrapMode: Text.WordWrap
        }

        QQC2.Label {
            Layout.fillWidth: true
            visible: !root.loading && root.shown.length === 0
            text: i18nc("@info:placeholder", "No list matches")
            horizontalAlignment: Text.AlignHCenter
            color: Kirigami.Theme.disabledTextColor
        }
    }
}
