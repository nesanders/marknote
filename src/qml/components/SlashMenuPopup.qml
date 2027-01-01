// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.delegates

Popup {
    id: root

    property string filterText: ""
    property int slashPosition: -1
    property alias visibleItemsCount: listView.count

    signal elementSelected(var item)

    readonly property var allItems: [
        { group: i18n("Text"), md: "#", name: i18n("Heading 1"), type: "heading1", iconText: "H1", description: i18n("Large section heading"), keywords: "h1" },
        { group: i18n("Text"), md: "##", name: i18n("Heading 2"), type: "heading2", iconText: "H2", description: i18n("Medium section heading"), keywords: "h2" },
        { group: i18n("Text"), md: "###", name: i18n("Heading 3"), type: "heading3", iconText: "H3", description: i18n("Small section heading"), keywords: "h3" },
        { group: i18n("Text"), md: "####", name: i18n("Heading 4"), type: "heading4", iconText: "H4", description: i18n("Sub-heading 4"), keywords: "h4" },
        { group: i18n("Text"), md: "#####", name: i18n("Heading 5"), type: "heading5", iconText: "H5", description: i18n("Sub-heading 5"), keywords: "h5" },
        { group: i18n("Text"), md: "######", name: i18n("Heading 6"), type: "heading6", iconText: "H6", description: i18n("Sub-heading 6"), keywords: "h6" },
        { group: i18n("Text"), md: "", name: i18n("Paragraph"), type: "paragraph", iconText: "¶", description: i18n("Plain text paragraph"), keywords: "text plain" },
        { group: i18n("Lists"), md: "-", name: i18n("Bullet List"), type: "unordered_list", icon: "format-list-unordered", description: i18n("Unordered bulleted list"), keywords: "bulleted points" },
        { group: i18n("Lists"), md: "1.", name: i18n("Numbered List"), type: "ordered_list", icon: "format-list-ordered", description: i18n("Numbered sequential list") },
        { group: i18n("Lists"), md: "- [ ]", name: i18n("Checklist"), type: "task_list", icon: "view-list-details", description: i18n("Task list with checkboxes"), keywords: "task todo checkbox" },
        { group: i18n("Lists"), md: "todo", name: i18n("To-Do List"), type: "todo", icon: "checkbox", description: i18n("Checklist with due dates and a Done section"), keywords: "todo task done due" },
        { group: i18n("Blocks"), md: ">", name: i18n("Quote"), type: "blockquote", icon: "format-text-blockquote", description: i18n("Quoted text with a bar beside it"), keywords: "citation" },
        { group: i18n("Blocks"), md: "[!toggle]", name: i18n("Toggle"), type: "toggle", icon: "arrow-right", description: i18n("A line that folds what is under it"), keywords: "fold collapse details expand arrow" },
        { group: i18n("Blocks"), md: "[!toggle]", name: i18n("Toggle Heading"), type: "toggle_heading", icon: "arrow-right", description: i18n("A heading that folds what is under it"), keywords: "fold collapse details expand arrow" },
        { group: i18n("Blocks"), md: "```", name: i18n("Code Block"), type: "code", icon: "code-context", description: i18n("Code snippet with syntax") },
        { group: i18n("Blocks"), md: "```mermaid", name: i18n("Mermaid Diagram"), type: "mermaid", icon: "view-preview", description: i18n("Flowchart, sequence, or architecture diagram"), keywords: "chart graph flow" },
        { group: i18n("Blocks"), md: "$$", name: i18n("Math"), type: "math", icon: "insert-math-expression", description: i18n("A formula written in LaTeX"), keywords: "latex formula equation tex" },
        { group: i18n("Blocks"), md: "---", name: i18n("Divider"), type: "divider", icon: "insert-horizontal-rule", description: i18n("Horizontal dividing line"), keywords: "hr rule line" },
        { group: i18n("Blocks"), md: "|", name: i18n("Table"), type: "table", icon: "insert-table", description: i18n("Tabular data grid") },
        { group: i18n("Blocks"), md: "database", name: i18n("Database"), type: "database", icon: "view-table-of-contents-ltr", description: i18n("Table with typed columns, filters, sorts and groups"), keywords: "table notion filter sort group view kanban" },
        { group: i18n("Blocks"), md: "", name: i18n("Page…"), type: "page", icon: "document-new", description: i18n("Link to a note, or to a new sub-page"), keywords: "page link note subpage sub-page child" },
        { group: i18n("Blocks"), md: "", name: i18n("Action…"), type: "action", icon: "checkbox", description: i18n("Capture a task into the Inbox or any to-do list"), keywords: "task todo capture inbox action" },
        { group: i18n("Blocks"), md: "attachment", name: i18n("Attachment"), type: "attachment", icon: "mail-attachment", description: i18n("An empty attachment block to drop a file on"), keywords: "attach file drop empty upload" },
        { group: i18n("Blocks"), md: "file", name: i18n("File…"), type: "file", icon: "mail-attachment", description: i18n("Attach a file to this note"), keywords: "attach attachment upload pdf document download" },
        { group: i18n("Callouts"), md: "[!NOTE]", name: i18n("Note Callout"), type: "callout_NOTE", icon: "documentinfo", description: i18n("A blue box to point something out"), keywords: "info box admonition alert" },
        { group: i18n("Callouts"), md: "[!TIP]", name: i18n("Tip Callout"), type: "callout_TIP", icon: "help-hint", description: i18n("A green box with advice"), keywords: "hint success box admonition alert" },
        { group: i18n("Callouts"), md: "[!IMPORTANT]", name: i18n("Important Callout"), type: "callout_IMPORTANT", icon: "emblem-important", description: i18n("A purple box with what must be known"), keywords: "question box admonition alert" },
        { group: i18n("Callouts"), md: "[!WARNING]", name: i18n("Warning Callout"), type: "callout_WARNING", icon: "dialog-warning", description: i18n("A yellow box for what needs attention"), keywords: "attention box admonition alert" },
        { group: i18n("Callouts"), md: "[!CAUTION]", name: i18n("Caution Callout"), type: "callout_CAUTION", icon: "dialog-error", description: i18n("A red box for what can go wrong"), keywords: "danger error box admonition alert" },
        { group: "", md: "Esc", name: i18n("Close menu"), type: "close", icon: "dialog-close", description: i18n("Dismiss this menu") }
    ]

    /// Whether the item at @p index starts a new group (and gets a heading).
    function startsGroup(index: int): bool {
        const items = root.filteredItems;
        if (root.filterText || index < 0 || index >= items.length || !items[index].group) {
            return false; // (what was found is in order of how well it goes with the text, not by group)
        }
        return index === 0 || items[index - 1].group !== items[index].group;
    }

    readonly property int groupCount: {
        let n = 0;
        for (let i = 0; i < filteredItems.length; i++) {
            if (startsGroup(i)) n++;
        }
        return n;
    }

    /// How well an item goes with what was typed after the "/" (as in the web app's slash.js); 0: not at all.
    function rank(item, query: string): int {
        const plain = text => text.toLowerCase().replace(/[\s_.…()-]+/g, "");
        const starts = text => text.toLowerCase().split(/[\s_.…()-]+/).some(word => word.startsWith(query));
        const name = plain(item.name);
        const keywords = item.type + " " + (item.keywords ?? "");
        if (name.startsWith(query)) return 5;
        if (starts(item.name)) return 4;
        if (starts(keywords)) return 3;
        if (plain(item.name + keywords).includes(query)) return 2;
        return starts(item.description) ? 1 : 0;
    }

    /// What goes best with it is first. Empty when nothing does.
    readonly property var filteredItems: {
        if (!filterText) return allItems;
        const query = filterText.toLowerCase().replace(/[\s_.…()-]+/g, "");
        if (!query) return [];
        const ranked = allItems.map((item, i) => ({ item: item, i: i, rank: item.type === "close" ? 0 : root.rank(item, query) }));
        const best = Math.max(...ranked.map(one => one.rank));
        if (best === 0) return [];
        return ranked.filter(one => one.rank >= Math.min(best, 2))
            .sort((a, b) => b.rank - a.rank || a.i - b.i)
            .map(one => one.item)
            .concat(allItems.filter(item => item.type === "close"));
    }

    function toStart(): void {
        listView.currentIndex = 0;
        listView.positionViewAtIndex(0, ListView.Beginning);
    }
    onFilteredItemsChanged: toStart()
    onAboutToShow: toStart()

    function moveSelectionUp(): void {
        if (listView.currentIndex > 0) {
            listView.currentIndex--;
            listView.positionViewAtIndex(listView.currentIndex, ListView.Contain);
        }
    }

    function moveSelectionDown(): void {
        if (listView.currentIndex < visibleItemsCount - 1) {
            listView.currentIndex++;
            listView.positionViewAtIndex(listView.currentIndex, ListView.Contain);
        }
    }

    function selectCurrent(): void {
        // (Not the item drawn for it: Enter may come before that is made.)
        const item = root.filteredItems[listView.currentIndex];
        if (item) {
            root.elementSelected(item);
        }
    }

    padding: Kirigami.Units.smallSpacing

    contentItem: Item {
        implicitWidth: Kirigami.Units.gridUnit * 19
        implicitHeight: Math.min(Kirigami.Units.gridUnit * 20, Math.max(Kirigami.Units.gridUnit * 4, (listView.count * Kirigami.Units.gridUnit * 2.2) + root.groupCount * Kirigami.Units.gridUnit * 1.4 + Kirigami.Units.smallSpacing * 2))

        ListView {
            id: listView
            anchors.fill: parent
            model: root.filteredItems
            clip: true
            currentIndex: 0

            ScrollBar.vertical: ScrollBar {
                policy: ScrollBar.AsNeeded
            }

            delegate: Column {
                id: delegateWrapper
                required property var modelData
                required property int index
                readonly property bool isCurrent: ListView.isCurrentItem
                width: ListView.view.width

                Kirigami.Heading {
                    visible: root.startsGroup(delegateWrapper.index)
                    width: parent.width
                    height: visible ? Kirigami.Units.gridUnit * 1.4 : 0
                    level: 5
                    text: delegateWrapper.modelData.group
                    color: Kirigami.Theme.disabledTextColor
                    leftPadding: Kirigami.Units.smallSpacing
                    verticalAlignment: Text.AlignBottom
                }

            RoundedItemDelegate {
                id: delegateRoot
                readonly property var modelData: delegateWrapper.modelData
                width: parent.width
                height: Kirigami.Units.gridUnit * 2.2

                padding: Kirigami.Units.smallSpacing
                leftInset: 0
                rightInset: 0
                topInset: 0
                bottomInset: 0

                highlighted: delegateWrapper.isCurrent

                contentItem: RowLayout {
                    spacing: Kirigami.Units.mediumSpacing

                    Item {
                        Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                        Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                        Layout.alignment: Qt.AlignVCenter

                        Kirigami.Icon {
                            anchors.fill: parent
                            source: modelData.icon || ""
                            visible: Boolean(modelData.icon)
                        }

                        Label {
                            anchors.fill: parent
                            text: modelData.iconText || ""
                            visible: Boolean(modelData.iconText)
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            font.bold: true
                            font.pointSize: modelData.iconText === "¶" ? Kirigami.Theme.defaultFont.pointSize * 1.1 : Kirigami.Theme.smallFont.pointSize
                            color: delegateRoot.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                        }
                    }

                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignVCenter

                        Label {
                            text: modelData.name
                            font.bold: true
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        Label {
                            text: modelData.description
                            font.pointSize: Kirigami.Theme.smallFont.pointSize
                            color: Kirigami.Theme.disabledTextColor
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }

                    // Markdown shortcut that creates the same block without the menu.
                    Label {
                        text: modelData.md || ""
                        visible: text.length > 0
                        font.family: "monospace"
                        font.pointSize: Kirigami.Theme.smallFont.pointSize
                        color: delegateRoot.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
                        Layout.alignment: Qt.AlignVCenter
                        Layout.rightMargin: Kirigami.Units.largeSpacing * 2 // clear of the scrollbar
                    }
                }

                function select(): void {
                    root.elementSelected(modelData);
                }

                onClicked: {
                    select();
                }
            }
            }
        }
    }
}
