// SPDX-FileCopyrightText: 2026 Valentyn Bondarenko <bondarenko@vivaldi.net>
// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts

import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.delegates as Delegates
import org.kde.marknote
import org.kde.ki18n

/**
 * Link to a page (docs/pages.md; Insert › Note Link and "/page"): the
 * notebook's notes, filtered as you type by title and path, and last
 * "New sub-page “…”", a new note under the current one.
 */
Kirigami.Dialog {
    id: root

    /// The note the link goes into (absolute path or file URL).
    property string notePath
    property string notebookPath
    /// Offer "New sub-page “…”" as the last entry.
    property bool allowCreate: true

    /// A note was chosen: its path.
    signal notePicked(string path)
    /// "New sub-page “title”" was chosen.
    signal createRequested(string title)

    readonly property string query: searchField.text.trim()
    readonly property string newTitle: query.length > 0 ? query : KI18n.i18nc("@item a new note's name", "Untitled")
    readonly property var notes: root.visible ? PageLinkHelper.notes(root.notebookPath, root.notePath, root.query, 200) : []
    readonly property var entries: root.allowCreate ? root.notes.concat([{ create: true }]) : root.notes

    title: KI18n.i18nc("@title:window", "Link to a Page")
    standardButtons: QQC2.Dialog.Cancel
    preferredWidth: Kirigami.Units.gridUnit * 26
    preferredHeight: Kirigami.Units.gridUnit * 24
    padding: Kirigami.Units.smallSpacing

    onOpened: {
        searchField.text = "";
        list.currentIndex = 0;
        searchField.forceActiveFocus();
    }

    function choose(index: int): void {
        const entry = root.entries[index];
        if (!entry) {
            return;
        }
        root.close();
        if (entry.create) {
            root.createRequested(root.newTitle);
        } else {
            root.notePicked(entry.path);
        }
    }

    ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Kirigami.SearchField {
            id: searchField
            Layout.fillWidth: true
            placeholderText: root.allowCreate ? KI18n.i18nc("@info:placeholder", "Find a note, or name a new sub-page…") : KI18n.i18nc("@info:placeholder", "Find a note…")
            focusSequences: []
            onTextChanged: list.currentIndex = 0
            Keys.onDownPressed: list.currentIndex = Math.min(list.currentIndex + 1, list.count - 1)
            Keys.onUpPressed: list.currentIndex = Math.max(list.currentIndex - 1, 0)
            Keys.onReturnPressed: root.choose(list.currentIndex)
            Keys.onEnterPressed: root.choose(list.currentIndex)
        }

        QQC2.ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Kirigami.Units.gridUnit * 18

            ListView {
                id: list
                model: root.entries
                clip: true
                currentIndex: 0
                highlightMoveDuration: 0
                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

                delegate: Delegates.RoundedItemDelegate {
                    id: entry
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    highlighted: ListView.isCurrentItem
                    onClicked: root.choose(index)

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.mediumSpacing

                        Item {
                            Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                            Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                            QQC2.Label {
                                anchors.centerIn: parent
                                visible: !entry.modelData.create && entry.modelData.isEmoji
                                text: entry.modelData.icon ?? ""
                                textFormat: Text.PlainText
                            }
                            Kirigami.Icon {
                                anchors.fill: parent
                                visible: entry.modelData.create || (!entry.modelData.isEmoji && (entry.modelData.icon ?? "").length > 0)
                                source: entry.modelData.create ? "list-add" : (entry.modelData.icon ?? "")
                            }
                            // A note without an icon: the plain square of the note list.
                            Rectangle {
                                anchors.centerIn: parent
                                visible: !entry.modelData.create && (entry.modelData.icon ?? "").length === 0
                                width: Math.round(parent.width * 0.7)
                                height: width
                                radius: Math.max(2, width / 5)
                                color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.12)
                                border.width: 1
                                border.color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.25)
                            }
                        }

                        ColumnLayout {
                            spacing: 0
                            Layout.fillWidth: true
                            QQC2.Label {
                                Layout.fillWidth: true
                                text: entry.modelData.create ? KI18n.i18nc("@action:button %1 is a note title", "New sub-page “%1”", root.newTitle) : entry.modelData.title
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                visible: text.length > 0
                                text: entry.modelData.create
                                    ? KI18n.i18nc("@info %1 is the open note's title", "Under “%1”", NavigationController.noteName)
                                    : entry.modelData.location
                                elide: Text.ElideMiddle
                                textFormat: Text.PlainText
                                font: Kirigami.Theme.smallFont
                                color: entry.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
                            }
                        }
                    }
                }

                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.gridUnit * 2
                    visible: root.notes.length === 0 && !root.allowCreate
                    text: KI18n.i18nc("@info:placeholder", "No notes match")
                }
            }
        }
    }
}
