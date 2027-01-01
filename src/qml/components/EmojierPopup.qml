// SPDX-FileCopyrightText: 2026 Siddharth Chopra <contact.sid.chopra@gmail.com>
// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier:  GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.delegates

/// The ":" emoji pop-up (docs/pages.md): up to 8 matches, emoji, :shortcode: and name.
Popup {
    id: root
    /// [{emoji, code, name}] (EmojiHelper.match)
    property var matches: []
    property alias visibleItemsCount: listView.count

    signal emojiSelected(string emoji)

    onMatchesChanged: listView.currentIndex = 0
    onAboutToShow: listView.currentIndex = 0

    function moveSelectionUp(): void {
        if (listView.currentIndex > 0) {
            listView.currentIndex--;
        }
    }

    function moveSelectionDown(): void {
        if (listView.currentIndex < visibleItemsCount - 1) {
            listView.currentIndex++;
        }
    }

    function selectCurrent(): void {
        const m = root.matches[listView.currentIndex];
        if (m) {
            root.emojiSelected(m.emoji);
        }
    }

    padding: Kirigami.Units.smallSpacing
    // The editor keeps the keyboard; Up/Down/Enter/Tab/Escape come as shortcuts.
    focus: false
    closePolicy: Popup.CloseOnPressOutside

    contentItem: ListView {
        id: listView
        implicitWidth: Kirigami.Units.gridUnit * 18
        implicitHeight: contentHeight
        model: root.matches
        interactive: false
        currentIndex: 0

        delegate: RoundedItemDelegate {
            id: entry
            required property var modelData
            required property int index
            width: ListView.view.width
            highlighted: ListView.isCurrentItem
            padding: Kirigami.Units.smallSpacing
            topInset: 0
            bottomInset: 0
            onClicked: root.emojiSelected(modelData.emoji)

            contentItem: RowLayout {
                spacing: Kirigami.Units.mediumSpacing

                Label {
                    text: entry.modelData.emoji
                    textFormat: Text.PlainText
                    font.pointSize: Math.round(Kirigami.Theme.defaultFont.pointSize * 1.4)
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 1.5
                    horizontalAlignment: Text.AlignHCenter
                }
                Label {
                    text: ":" + entry.modelData.code + ":"
                    textFormat: Text.PlainText
                    font.family: Kirigami.Theme.fixedWidthFont.family
                }
                Label {
                    Layout.fillWidth: true
                    text: entry.modelData.name
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: entry.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
                    horizontalAlignment: Text.AlignRight
                }
            }
        }
    }
}
