// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.ki18n
import org.kde.marknote

/**
 * Version History… of a note: the versions kept on this computer and, for a
 * notebook synced with Google Drive, the ones Drive keeps. Newest first, with
 * what restoring one would change. Restore is one undo step when the note is
 * open (and the replaced text is kept as a version either way); Save as Copy
 * makes a new note next to it.
 */
Kirigami.Dialog {
    id: root

    required property string notePath
    property string noteName: ""

    readonly property int current: versionList.currentIndex
    property var diffRows: []
    property var stats: ({ added: 0, removed: 0 })
    property bool showWhole: false
    property string versionText: ""

    title: noteName.length > 0
        ? KI18n.i18nc("@title:window %1 is a note name", "Version History of “%1”", noteName)
        : KI18n.i18nc("@title:window", "Version History")
    preferredWidth: Math.min(Kirigami.Units.gridUnit * 56, (applicationWindow()?.width ?? 1200) - Kirigami.Units.gridUnit * 4)
    preferredHeight: Math.min(Kirigami.Units.gridUnit * 36, (applicationWindow()?.height ?? 800) - Kirigami.Units.gridUnit * 4)
    padding: 0
    onClosed: destroy()

    NoteHistoryModel {
        id: history
        notePath: root.notePath
        onTextLoaded: row => {
            if (row === versionList.currentIndex) {
                root.refreshPreview();
            }
        }
        onCountChanged: {
            if (versionList.currentIndex < 0 && count > 0) {
                versionList.currentIndex = 0;
            }
            root.refreshPreview();
        }
    }

    /// Diff rows for display: changes with two lines of context around them,
    /// longer unchanged stretches folded into one "…" row.
    function compact(rows: var): var {
        const keep = new Array(rows.length).fill(false);
        for (let i = 0; i < rows.length; ++i) {
            if (rows[i].kind !== " ") {
                for (let j = Math.max(0, i - 2); j <= Math.min(rows.length - 1, i + 2); ++j) {
                    keep[j] = true;
                }
            }
        }
        const out = [];
        let skipped = 0;
        for (let i = 0; i < rows.length; ++i) {
            if (keep[i]) {
                if (skipped > 0) {
                    out.push({ kind: "…", text: KI18n.i18ncp("@info", "1 unchanged line", "%1 unchanged lines", skipped) });
                    skipped = 0;
                }
                out.push(rows[i]);
            } else {
                ++skipped;
            }
        }
        if (skipped > 0 && out.length > 0) {
            out.push({ kind: "…", text: KI18n.i18ncp("@info", "1 unchanged line", "%1 unchanged lines", skipped) });
        }
        return out;
    }

    function refreshPreview(): void {
        const row = versionList.currentIndex; // not root.current: may not be updated yet
        if (row < 0 || row >= history.count) {
            root.diffRows = [];
            root.versionText = "";
            return;
        }
        root.versionText = history.text(row);
        const rows = history.diff(row);
        root.diffRows = root.compact(rows);
        let added = 0, removed = 0;
        for (const r of rows) {
            if (r.kind === "+") ++added;
            else if (r.kind === "-") ++removed;
        }
        root.stats = { added: added, removed: removed };
    }

    function restoreSelected(): void {
        const row = root.current;
        if (row < 0 || root.versionText.length === 0) {
            return;
        }
        const body = history.body(row);
        history.snapshotCurrent(); // the text now stays in the history
        if (CommandManager.restoreNote(root.notePath, body)) {
            applicationWindow().showPassiveNotification(KI18n.i18nc("@info", "Version restored. Undo brings the previous text back."));
        } else if (history.restore(row)) {
            applicationWindow().showPassiveNotification(KI18n.i18nc("@info", "Version restored. The previous text is in Version History."));
        } else {
            return;
        }
        root.close();
    }

    function saveCopy(): void {
        const path = history.saveAsCopy(root.current);
        if (path.length > 0) {
            const name = path.split("/").pop().replace(/\.md$/, "");
            applicationWindow().showPassiveNotification(KI18n.i18nc("@info %1 a note", "Saved as “%1”", name));
            root.close();
        }
    }

    customFooterActions: [
        Kirigami.Action {
            text: KI18n.i18nc("@action:button", "Save as Copy")
            icon.name: "document-save-as"
            tooltip: KI18n.i18nc("@info:tooltip", "A new note next to this one, with this version's text")
            enabled: root.current >= 0 && root.versionText.length > 0
            onTriggered: root.saveCopy()
        },
        Kirigami.Action {
            text: KI18n.i18nc("@action:button", "Restore")
            icon.name: "edit-undo-history"
            tooltip: KI18n.i18nc("@info:tooltip", "Replace the note's text with this version. The text it has now is kept as a version.")
            enabled: root.current >= 0 && root.versionText.length > 0
            onTriggered: root.restoreSelected()
        }
    ]

    RowLayout {
        spacing: 0
        implicitWidth: Math.min(Kirigami.Units.gridUnit * 56, (applicationWindow()?.width ?? 1200) - Kirigami.Units.gridUnit * 4)
        implicitHeight: Math.min(Kirigami.Units.gridUnit * 34, (applicationWindow()?.height ?? 800) - Kirigami.Units.gridUnit * 6)

        // Versions, newest first.
        Controls.ScrollView {
            Layout.preferredWidth: Kirigami.Units.gridUnit * 17
            Layout.fillHeight: true
            Layout.minimumHeight: Kirigami.Units.gridUnit * 24

            ListView {
                id: versionList
                clip: true
                model: history
                currentIndex: -1
                onCurrentIndexChanged: root.refreshPreview()

                delegate: Controls.ItemDelegate {
                    id: versionDelegate
                    required property int index
                    required property string timeText
                    required property string source
                    required property string sourceText
                    required property string reasonText

                    width: ListView.view.width
                    highlighted: ListView.isCurrentItem
                    onClicked: versionList.currentIndex = index

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing
                        Kirigami.Icon {
                            source: versionDelegate.source === "drive" ? "folder-gdrive" : "computer"
                            Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                            Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                            Layout.alignment: Qt.AlignTop
                        }
                        ColumnLayout {
                            spacing: 0
                            Layout.fillWidth: true
                            Controls.Label {
                                Layout.fillWidth: true
                                text: versionDelegate.timeText
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            Controls.Label {
                                Layout.fillWidth: true
                                text: versionDelegate.sourceText
                                font: Kirigami.Theme.smallFont
                                elide: Text.ElideRight
                            }
                            Controls.Label {
                                Layout.fillWidth: true
                                text: versionDelegate.reasonText
                                font: Kirigami.Theme.smallFont
                                color: versionDelegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
                                opacity: versionDelegate.highlighted ? 0.8 : 1
                                elide: Text.ElideRight
                            }
                        }
                    }
                }

                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.gridUnit * 2
                    visible: versionList.count === 0 && !history.loadingRemote
                    icon.name: history.error.length > 0 ? "object-locked" : "view-history"
                    text: history.error.length > 0 ? history.error : KI18n.i18nc("@info", "No earlier versions yet")
                    explanation: history.error.length > 0 ? "" : KI18n.i18nc("@info", "Marknote keeps the text a note had before each change: your edits, syncs and restores. Up to 50 versions from the last 30 days.")
                }
            }
        }

        Kirigami.Separator {
            Layout.fillHeight: true
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // What restoring this version changes.
            RowLayout {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.largeSpacing

                Controls.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: {
                        if (root.current < 0) {
                            return "";
                        }
                        if (root.versionText.length === 0) {
                            return KI18n.i18nc("@info", "Loading this version…");
                        }
                        if (root.stats.added === 0 && root.stats.removed === 0) {
                            return KI18n.i18nc("@info", "Same text as now.");
                        }
                        if (root.stats.removed === 0) {
                            return KI18n.i18ncp("@info", "Restoring brings back 1 line.", "Restoring brings back %1 lines.", root.stats.added);
                        }
                        if (root.stats.added === 0) {
                            return KI18n.i18ncp("@info", "Restoring removes 1 line.", "Restoring removes %1 lines.", root.stats.removed);
                        }
                        return KI18n.i18nc("@info %1 and %2 are counts of lines", "Restoring brings back %1 and removes %2.",
                                           KI18n.i18ncp("@info", "1 line", "%1 lines", root.stats.added),
                                           KI18n.i18ncp("@info", "1 line", "%1 lines", root.stats.removed));
                    }
                }

                Controls.ButtonGroup { id: viewGroup }
                Controls.ToolButton {
                    text: KI18n.i18nc("@option:radio show the differences", "Changes")
                    checkable: true
                    checked: !root.showWhole
                    Controls.ButtonGroup.group: viewGroup
                    onClicked: root.showWhole = false
                }
                Controls.ToolButton {
                    text: KI18n.i18nc("@option:radio show the whole version", "Whole Version")
                    checkable: true
                    checked: root.showWhole
                    Controls.ButtonGroup.group: viewGroup
                    onClicked: root.showWhole = true
                }
            }

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.largeSpacing
                Layout.rightMargin: Kirigami.Units.largeSpacing
                Layout.bottomMargin: Kirigami.Units.smallSpacing
                type: Kirigami.MessageType.Warning
                text: history.remoteError
                visible: history.remoteError.length > 0
            }

            Controls.ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: !root.showWhole

                ListView {
                    id: diffView
                    clip: true
                    model: root.diffRows
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        readonly property bool added: modelData.kind === "+"
                        readonly property bool removed: modelData.kind === "-"
                        readonly property bool folded: modelData.kind === "…"
                        width: ListView.view.width
                        height: line.implicitHeight + Kirigami.Units.smallSpacing
                        color: added ? Qt.rgba(Kirigami.Theme.positiveTextColor.r, Kirigami.Theme.positiveTextColor.g, Kirigami.Theme.positiveTextColor.b, 0.15)
                             : removed ? Qt.rgba(Kirigami.Theme.negativeTextColor.r, Kirigami.Theme.negativeTextColor.g, Kirigami.Theme.negativeTextColor.b, 0.15)
                             : "transparent"

                        Controls.Label {
                            id: sign
                            x: Kirigami.Units.largeSpacing
                            anchors.verticalCenter: parent.verticalCenter
                            width: Kirigami.Units.gridUnit
                            text: row.added ? "+" : row.removed ? "−" : ""
                            color: row.added ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.negativeTextColor
                            font.weight: Font.Bold
                        }
                        Controls.Label {
                            id: line
                            anchors.left: sign.right
                            anchors.right: parent.right
                            anchors.rightMargin: Kirigami.Units.largeSpacing
                            anchors.verticalCenter: parent.verticalCenter
                            text: row.modelData.text.length > 0 ? row.modelData.text : " "
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            font.italic: row.folded
                            font.strikeout: row.removed
                            color: row.folded ? Kirigami.Theme.disabledTextColor : Kirigami.Theme.textColor
                        }
                    }
                }
            }

            Controls.ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: root.showWhole

                Controls.TextArea {
                    readOnly: true
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    text: root.versionText
                    background: null
                }
            }
        }
    }
}
