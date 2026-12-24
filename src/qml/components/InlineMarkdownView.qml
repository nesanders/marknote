// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls as QQC2

import org.kde.kirigami as Kirigami
import org.kde.marknote

/// One line of inline Markdown (a database cell, a to-do item) shown rendered,
/// with page links as chips (docs/pages.md). A click on a chip opens its note;
/// a click elsewhere asks to edit the text (clicked, with the place in the Markdown).
Item {
    id: root

    property string markdown: ""
    property alias font: textView.font
    property alias color: textView.color
    property alias horizontalAlignment: textView.horizontalAlignment
    property alias verticalAlignment: textView.verticalAlignment
    property alias leftPadding: textView.leftPadding
    property alias rightPadding: textView.rightPadding
    property alias topPadding: textView.topPadding
    property alias bottomPadding: textView.bottomPadding
    property alias wrapMode: textView.wrapMode
    readonly property alias contentHeight: textView.contentHeight

    /// A click outside the chips: @p index is the place in the Markdown.
    signal clicked(int index)

    /// Whether @p text has anything to render (else a plain text field shows it as well).
    function hasMarkup(text: string): bool {
        return EditorActions.hasMarkup(text);
    }

    readonly property string notePath: NavigationController.noteFullPath.toString()
    readonly property string codeStyle: "font-family:'" + Kirigami.Theme.fixedWidthFont.family + "','Hack','DejaVu Sans Mono',monospace; background-color:"
        + Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.09)) + ";"
    readonly property string html: {
        const h = ColorHelper.renderHtml(PageLinkHelper.inlineHtml(root.markdown, root.notePath), Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor) === Kirigami.ColorUtils.Dark);
        const chipped = h.indexOf(".md") === -1 ? h
            : PageLinkHelper.renderHtml(h, root.notePath, Kirigami.Theme.textColor.toString(), Kirigami.Theme.disabledTextColor.toString());
        return chipped.replace(/<code>/g, "<code style=\"" + root.codeStyle + "\">");
    }

    clip: true

    PageChips {
        id: pageChips
        textDocument: textView.textDocument
        notePath: root.notePath
    }

    PageChipLayer {
        id: chipLayer
        anchors.fill: textView
        z: -1
        view: textView
        chips: root.visible ? pageChips.chips : []
    }

    TextEdit {
        id: textView
        anchors.fill: parent
        text: root.html
        textFormat: Text.RichText
        color: Kirigami.Theme.textColor
        wrapMode: TextEdit.NoWrap
        readOnly: true
        selectByMouse: false
        activeFocusOnPress: false
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: hoveredPage.length > 0 && !hoveredPageMissing ? Qt.PointingHandCursor : Qt.IBeamCursor

        property string hoveredPage: ""
        property bool hoveredPageMissing: false

        function linkAt(x: real, y: real): string {
            const p = mapToItem(textView, x, y);
            return chipLayer.linkAt(p.x, p.y);
        }

        onPositionChanged: (event) => {
            const link = linkAt(event.x, event.y);
            const page = link.length > 0 && PageLinkHelper.isPageLink(link);
            hoveredPage = page ? link : "";
            hoveredPageMissing = page && !PageLinkHelper.exists(link, root.notePath);
        }
        onExited: hoveredPage = ""

        QQC2.ToolTip.visible: hoveredPage.length > 0 && hoveredPageMissing
        QQC2.ToolTip.text: i18nc("@info:tooltip a link to a note that does not exist", "Note not found")
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

        onClicked: (event) => {
            const link = linkAt(event.x, event.y);
            if (link.length > 0 && PageLinkHelper.isPageLink(link) && EditorActions.openPageLink(link)) {
                return;
            }
            const p = mapToItem(textView, event.x, event.y);
            const shown = pageChips.withoutIcons(textView.getText(0, textView.length), textView.positionAt(p.x, p.y));
            root.clicked(CommandManager.getCursorInMdString(shown.text, root.markdown, shown.index));
        }
    }
}
