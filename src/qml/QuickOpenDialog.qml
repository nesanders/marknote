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
 * Quick open (Ctrl+P): some letters of a note's name, and Enter. Before anything
 * is typed, the notes opened last. In all notebooks, the open one first.
 */
Kirigami.Dialog {
    id: root

    /// A note was chosen: its path.
    signal notePicked(string path)

    readonly property string query: searchField.text.trim()
    property bool ready: false
    readonly property var entries: root.ready ? QuickOpenHelper.find(root.query) : []

    title: KI18n.i18nc("@title:window", "Quick Open")
    standardButtons: QQC2.Dialog.Cancel
    preferredWidth: Kirigami.Units.gridUnit * 26
    preferredHeight: Kirigami.Units.gridUnit * 24
    padding: Kirigami.Units.smallSpacing

    // (Before it is shown: what is typed right after Ctrl+P is for the field.)
    onAboutToShow: {
        QuickOpenHelper.look(Config.storage.toString(), NavigationController.notebookPath);
        root.ready = true;
        list.currentIndex = 0;
    }
    onOpened: searchField.forceActiveFocus()
    /// Takes the keyboard at once, not only when it is all there: what is typed right after Ctrl+P is not for the note.
    function takeKeys(): void {
        searchField.forceActiveFocus();
    }
    onClosed: root.destroy(1000)

    function choose(index: int): void {
        const entry = root.entries[index];
        if (!entry) {
            return;
        }
        root.close();
        root.notePicked(entry.path);
    }

    ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Kirigami.SearchField {
            id: searchField
            focus: true
            Layout.fillWidth: true
            placeholderText: KI18n.i18nc("@info:placeholder", "Part of a note’s name…")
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
                                visible: entry.modelData.isEmoji
                                text: entry.modelData.icon ?? ""
                                textFormat: Text.PlainText
                            }
                            Kirigami.Icon {
                                anchors.fill: parent
                                visible: (!entry.modelData.isEmoji && (entry.modelData.icon ?? "").length > 0)
                                source: (entry.modelData.icon ?? "")
                            }
                            // A note without an icon: the plain square of the note list.
                            Rectangle {
                                anchors.centerIn: parent
                                visible: (entry.modelData.icon ?? "").length === 0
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
                                text: entry.modelData.title
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                visible: text.length > 0
                                text: entry.modelData.location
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
                    visible: root.ready && root.entries.length === 0
                    text: KI18n.i18nc("@info:placeholder", "No notes match")
                }
            }
        }
    }
}
