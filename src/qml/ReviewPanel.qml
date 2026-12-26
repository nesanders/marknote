// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.kirigami as Kirigami
import org.kde.ki18n
import org.kde.marknote

/**
 * Comments and suggested edits (docs/review.md), beside the editor: the
 * note's comment threads and suggestions in note order, a composer for a new
 * comment or suggestion, and Accept all / Reject all.
 */
QQC2.Pane {
    id: root

    /// The note's MDTreeModel.
    property var treeModel: null
    /// The note's GoogleDocLink (docs/gdocs.md), or null.
    property var docLink: null

    /// Scroll the editor to a top-level block.
    signal showRow(int row)

    /// {comments, suggestions} of the note (Review::overview).
    property var overview: ({ comments: [], suggestions: [] })
    property bool showResolved: false
    /// "comment" or "suggest" while the composer is open, else "".
    property string composing: ""
    property string composeQuote: ""

    readonly property var openComments: overview.comments.filter((c) => c.status !== "resolved")
    /// Open threads plus suggestions: the count shown on the toolbar button.
    readonly property int count: openComments.length + overview.suggestions.length
    /// The same in note order, each with its kind.
    property var ordered: []
    property string orderedKey: "[]"
    readonly property var items: root.ordered.filter((x) => x.kind === "suggestion" || root.showResolved || x.status !== "resolved")
    /// Replies being typed, by comment: they stay when the list is made again.
    property var drafts: ({})

    // After an edit, a sync or an undo, which often say so more than once: looked at once, when they are done.
    function refresh(): void {
        Qt.callLater(root.refreshNow);
    }
    function refreshNow(): void {
        const overview = root.treeModel ? ReviewHelper.overview(root.treeModel.toMarkdown()) : { comments: [], suggestions: [] };
        const list = overview.comments.map((c) => Object.assign({ kind: "comment" }, c))
            .concat(overview.suggestions.map((s) => Object.assign({ kind: "suggestion" }, s)));
        list.sort((a, b) => a.start - b.start);
        // Typing moves them all; nothing of that shows here, and the cards stay as they are.
        const key = JSON.stringify(list, (name, value) => name === "start" ? undefined : value);
        if (key === root.orderedKey) {
            return;
        }
        root.orderedKey = key;
        root.overview = overview;
        root.ordered = list;
    }

    function compose(kind: string, quote: string): void {
        root.composing = kind;
        root.composeQuote = quote;
        composerText.text = kind === "suggest" ? quote : "";
        Qt.callLater(() => {
            composerText.forceActiveFocus();
            composerText.selectAll();
        });
    }

    /// Asks before unlinking the note from its Google Doc.
    function confirmStopSyncing(): void {
        stopDialog.open();
    }

    function notify(message: string): void {
        const w = QQC2.ApplicationWindow.window;
        if (w && w.showPassiveNotification) {
            w.showPassiveNotification(message);
        }
    }

    function submit(): void {
        const text = composerText.text;
        let ok = false;
        if (root.composing === "comment") {
            if (!text.trim()) {
                return;
            }
            ok = CommandManager.applyReview({ type: "comment", id: ReviewHelper.newId("c"), author: ReviewHelper.authorName(), time: ReviewHelper.now(), text: text.trim() });
            if (!ok) {
                root.notify(KI18n.i18nc("@info", "Could not add the comment here. Select text on one line, outside code and other comments."));
            }
        } else if (root.composing === "suggest") {
            ok = CommandManager.applyReview({ type: "suggest", id: ReviewHelper.newId("s"), insert: text.replace(/[\r\n]+/g, " "), author: ReviewHelper.authorName(), time: ReviewHelper.now() });
            if (!ok) {
                root.notify(KI18n.i18nc("@info", "Could not suggest an edit here. Select text on one line, outside code and other suggestions."));
            }
        }
        if (ok) {
            root.composing = "";
        }
    }

    function act(op: var): void {
        if (!CommandManager.applyReview(op)) {
            root.notify(KI18n.i18nc("@info", "That change no longer applies."));
        }
    }

    // The suggestion as rich text: deletions struck through in red, insertions underlined in green.
    function describeRich(s: var): string {
        const esc = (t) => String(t).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
        const del = (t) => "<font color=\"" + Kirigami.Theme.negativeTextColor + "\"><s>" + esc(t) + "</s></font>";
        const ins = (t) => "<font color=\"" + Kirigami.Theme.positiveTextColor + "\"><u>" + esc(t) + "</u></font>";
        if (s.deleted && s.inserted) {
            return KI18n.i18nc("@info suggested edit, rich text", "Replace %1 with %2", del(s.deleted), ins(s.inserted));
        }
        if (s.inserted) {
            return KI18n.i18nc("@info suggested edit, rich text", "Insert %1", ins(s.inserted));
        }
        return KI18n.i18nc("@info suggested edit, rich text", "Delete %1", del(s.deleted));
    }

    function describe(s: var): string {
        if (s.deleted && s.inserted) {
            return KI18n.i18nc("@info suggested edit", "Replace “%1” with “%2”", s.deleted, s.inserted);
        }
        if (s.inserted) {
            return KI18n.i18nc("@info suggested edit", "Insert “%1”", s.inserted);
        }
        return KI18n.i18nc("@info suggested edit", "Delete “%1”", s.deleted);
    }

    onTreeModelChanged: refresh()
    onVisibleChanged: if (visible) refresh()
    Component.onCompleted: refresh()

    Connections {
        target: CommandManager
        function onContentChanged(): void {
            root.refresh();
        }
    }
    Connections {
        target: root.treeModel
        function onReviewChanged(): void {
            root.refresh();
        }
        function onModelReset(): void {
            root.composing = "";
            root.refresh();
        }
    }

    padding: 0
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    background: Rectangle {
        color: Kirigami.Theme.backgroundColor
        Kirigami.Separator {
            anchors {
                left: parent.left
                top: parent.top
                bottom: parent.bottom
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            Layout.leftMargin: Kirigami.Units.largeSpacing

            Kirigami.Heading {
                level: 4
                text: KI18n.i18nc("@title the review panel", "Comments")
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            // How to add one, right here (they act on the selected text).
            QQC2.ToolButton {
                icon.name: "edit-comment"
                display: QQC2.AbstractButton.IconOnly
                text: KI18n.i18nc("@action:button", "Comment")
                QQC2.ToolTip.text: KI18n.i18nc("@info:tooltip", "Comment on the selected text (Ctrl+Alt+M)")
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: EditorActions.startReview("comment")
            }
            QQC2.ToolButton {
                icon.name: "document-edit"
                display: QQC2.AbstractButton.IconOnly
                text: KI18n.i18nc("@action:button", "Suggest Edit")
                enabled: !EditorActions.viewing
                QQC2.ToolTip.text: KI18n.i18nc("@info:tooltip", "Suggest a change to the selected text, for someone to accept or reject (Ctrl+Alt+E)")
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: EditorActions.startReview("suggest")
            }
            QQC2.ToolButton {
                icon.name: "overflow-menu"
                display: QQC2.AbstractButton.IconOnly
                text: KI18n.i18nc("@action:button", "More Comment Actions")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: moreMenu.popup(this, 0, height)
                QQC2.Menu {
                    id: moreMenu
                    QQC2.MenuItem {
                        text: KI18n.i18nc("@action:inmenu", "Show Resolved Comments")
                        checkable: true
                        checked: root.showResolved
                        onTriggered: root.showResolved = !root.showResolved
                    }
                    QQC2.MenuSeparator {}
                    QQC2.MenuItem {
                        text: KI18n.i18nc("@action:inmenu", "Accept All Suggestions")
                        icon.name: "dialog-ok-apply"
                        enabled: root.overview.suggestions.length > 0 && !EditorActions.viewing
                        onTriggered: root.act({ type: "acceptAll" })
                    }
                    QQC2.MenuItem {
                        text: KI18n.i18nc("@action:inmenu", "Reject All Suggestions")
                        icon.name: "dialog-cancel"
                        enabled: root.overview.suggestions.length > 0 && !EditorActions.viewing
                        onTriggered: root.act({ type: "rejectAll" })
                    }
                }
            }
            QQC2.ToolButton {
                icon.name: "dialog-close"
                display: QQC2.AbstractButton.IconOnly
                text: KI18n.i18nc("@action:button", "Hide Comments")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: {
                    Config.showReview = false;
                    Config.save();
                }
            }
        }

        Kirigami.Separator {
            Layout.fillWidth: true
        }

        // The Google Docs link (docs/gdocs.md): publish, or its sync state.
        ColumnLayout {
            visible: root.docLink !== null
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.largeSpacing
            Layout.rightMargin: Kirigami.Units.smallSpacing
            Layout.topMargin: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.smallSpacing

            QQC2.Button {
                visible: root.docLink && !root.docLink.linked
                enabled: root.docLink && !root.docLink.busy && root.docLink.publishBlocked.length === 0
                icon.name: "document-share"
                text: root.docLink && root.docLink.busy ? KI18n.i18nc("@action:button", "Publishing…") : KI18n.i18nc("@action:button", "Share as Google Doc")
                QQC2.ToolTip.text: root.docLink && root.docLink.publishBlocked.length > 0 ? root.docLink.publishBlocked
                    : KI18n.i18nc("@info:tooltip", "Publish this note as a Google Doc; text, comments and suggested edits sync both ways while it is open")
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: root.docLink.publish()
            }
            QQC2.Label {
                visible: root.docLink && !root.docLink.linked && root.docLink.publishBlocked.length > 0
                Layout.fillWidth: true
                text: root.docLink ? root.docLink.publishBlocked : ""
                wrapMode: Text.Wrap
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }

            RowLayout {
                visible: root.docLink && root.docLink.linked
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                QQC2.ToolButton {
                    icon.name: "text-x-generic"
                    text: KI18n.i18nc("@action:button a linked Google Doc", "Google Doc")
                    font.bold: true
                    QQC2.ToolTip.text: KI18n.i18nc("@info:tooltip", "Open the linked Google Doc (a formatted copy of this note, kept in sync)")
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    onClicked: Qt.openUrlExternally(root.docLink.url)
                }
                QQC2.Label {
                    // Short enough for the panel's width ("Synced · 2m"); the full time in the tooltip.
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    font: Kirigami.Theme.smallFont
                    HoverHandler { id: statusHover }
                    QQC2.ToolTip.text: root.docLink && root.docLink.syncedAt && !isNaN(root.docLink.syncedAt.getTime()) ? KI18n.i18nc("@info:tooltip", "Last synced %1", ReviewHelper.relativeTime(root.docLink.syncedAt.toISOString())) : ""
                    QQC2.ToolTip.visible: statusHover.hovered && QQC2.ToolTip.text.length > 0
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    color: root.docLink && root.docLink.status === "error" ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor
                    text: {
                        if (!root.docLink) {
                            return "";
                        }
                        switch (root.docLink.status) {
                        case "syncing": return KI18n.i18nc("@info:status", "Syncing…");
                        case "synced": return root.docLink.syncedAt && !isNaN(root.docLink.syncedAt.getTime()) ? KI18n.i18nc("@info:status synced, and how long ago (now, 5m, 2h)", "Synced · %1", ReviewHelper.shortAge(root.docLink.syncedAt.toISOString())) : KI18n.i18nc("@info:status", "Synced");
                        case "pending": return KI18n.i18nc("@info:status", "Waiting for the Doc");
                        case "error": return KI18n.i18nc("@info:status", "Not synced");
                        case "offline": return KI18n.i18nc("@info:status", "Offline");
                        default: return KI18n.i18nc("@info:status", "Syncing…");
                        }
                    }
                }
                QQC2.ToolButton {
                    icon.name: "view-refresh"
                    display: QQC2.AbstractButton.IconOnly
                    enabled: root.docLink && root.docLink.status !== "syncing"
                    text: KI18n.i18nc("@action:button", "Sync Now")
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    onClicked: root.docLink.syncNow()
                }
                QQC2.ToolButton {
                    icon.name: "overflow-menu"
                    display: QQC2.AbstractButton.IconOnly
                    text: KI18n.i18nc("@action:button", "Google Doc Actions")
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    onClicked: docMenu.popup(this, 0, height)
                    QQC2.Menu {
                        id: docMenu
                        QQC2.MenuItem {
                            text: KI18n.i18nc("@action:inmenu", "Open Linked Google Doc")
                            icon.name: "internet-services"
                            onTriggered: Qt.openUrlExternally(root.docLink.url)
                        }
                        QQC2.MenuItem {
                            text: KI18n.i18nc("@action:inmenu", "Copy Link")
                            icon.name: "edit-copy"
                            onTriggered: applicationWindow().copyGoogleDocLink(root.docLink.url)
                        }
                        QQC2.MenuItem {
                            text: KI18n.i18nc("@action:inmenu", "Link and Sharing…")
                            icon.name: "document-share"
                            onTriggered: applicationWindow().openGoogleDocShare(root.docLink.url)
                        }
                        QQC2.MenuItem {
                            text: KI18n.i18nc("@action:inmenu", "Stop Syncing…")
                            icon.name: "edit-delete-remove"
                            onTriggered: stopDialog.open()
                        }
                    }
                }
            }
            QQC2.Label {
                visible: root.docLink && root.docLink.linked && root.docLink.error.length > 0
                Layout.fillWidth: true
                text: root.docLink ? root.docLink.error : ""
                wrapMode: Text.Wrap
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.negativeTextColor
            }
            Kirigami.Separator {
                Layout.fillWidth: true
                Layout.leftMargin: -Kirigami.Units.largeSpacing
                Layout.rightMargin: -Kirigami.Units.smallSpacing
            }
        }

        Kirigami.PromptDialog {
            id: stopDialog
            title: KI18n.i18nc("@title:dialog", "Stop Syncing with Google Docs?")
            subtitle: KI18n.i18nc("@info", "The note and its Google Doc will no longer be kept in sync. The Doc stays as it is.")
            standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
            onAccepted: root.docLink.unlink()
        }

        // The composer: a new comment, or the replacement text of a suggestion.
        Kirigami.AbstractCard {
            visible: root.composing !== ""
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                QQC2.Label {
                    Layout.fillWidth: true
                    text: root.composing === "comment" ? KI18n.i18nc("@label", "Comment on “%1”", root.composeQuote)
                        : root.composeQuote ? KI18n.i18nc("@label", "Suggest a replacement for “%1”", root.composeQuote)
                        : KI18n.i18nc("@label", "Suggest text to insert")
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
                QQC2.TextArea {
                    id: composerText
                    Layout.fillWidth: true
                    Layout.minimumHeight: Kirigami.Units.gridUnit * 3
                    wrapMode: TextEdit.Wrap
                    placeholderText: root.composing === "comment" ? KI18n.i18nc("@info:placeholder", "Add a comment") : KI18n.i18nc("@info:placeholder", "Leave empty to suggest deleting it")
                    Keys.onPressed: (event) => {
                        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier || root.composing === "suggest")) {
                            root.submit();
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Escape) {
                            root.composing = "";
                            event.accepted = true;
                        }
                    }
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    QQC2.Button {
                        text: KI18n.i18nc("@action:button", "Cancel")
                        onClicked: root.composing = ""
                    }
                    QQC2.Button {
                        text: root.composing === "comment" ? KI18n.i18nc("@action:button", "Comment") : KI18n.i18nc("@action:button", "Suggest")
                        icon.name: root.composing === "comment" ? "edit-comment" : "document-edit"
                        enabled: root.composing === "suggest" ? (composerText.text !== root.composeQuote) : composerText.text.trim().length > 0
                        onClicked: root.submit()
                    }
                }
            }
        }

        QQC2.ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff

            ListView {
                id: list
                // (Hidden, the list has no height of its own, and would make all of them.)
                model: root.visible ? root.items.length : 0
                spacing: Kirigami.Units.smallSpacing
                topMargin: Kirigami.Units.smallSpacing
                bottomMargin: Kirigami.Units.smallSpacing
                clip: true

                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.gridUnit * 2
                    visible: list.count === 0 && root.composing === ""
                    icon.name: "edit-comment"
                    text: KI18n.i18nc("@info:placeholder", "No comments")
                    explanation: KI18n.i18nc("@info:placeholder", "To comment, select text and choose Comment (Ctrl+Alt+M).\nTo suggest a change, select the text to change and choose Suggest Edit (Ctrl+Alt+E): the change shows for others to accept or reject.\nBoth are in the Edit menu, the Review toolbar group and the right-click menu.")
                }

                delegate: Kirigami.AbstractCard {
                    id: card
                    required property int index
                    readonly property var modelData: root.items[card.index] ?? ({ kind: "", posts: [] })
                    readonly property bool isComment: modelData.kind === "comment"
                    readonly property bool resolved: isComment && modelData.status === "resolved"

                    width: ListView.view.width - Kirigami.Units.smallSpacing * 2
                    x: Kirigami.Units.smallSpacing
                    opacity: resolved ? 0.6 : 1
                    showClickFeedback: true
                    onClicked: {
                        if (card.modelData.id && root.treeModel) {
                            const row = root.treeModel.rowOfReviewId(card.modelData.id);
                            if (row >= 0) {
                                root.treeModel.revealReviewId(card.modelData.id);
                                root.showRow(row);
                            }
                        }
                    }

                    contentItem: ColumnLayout {
                        spacing: Kirigami.Units.smallSpacing

                        // What the thread is on, or what the suggestion does.
                        RowLayout {
                            Layout.fillWidth: true
                            Rectangle {
                                Layout.fillHeight: true
                                Layout.preferredWidth: 3
                                color: card.isComment ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.positiveTextColor
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                text: card.isComment ? (card.modelData.quote || KI18n.i18nc("@info", "(no text)")) : root.describeRich(card.modelData)
                                textFormat: card.isComment ? Text.PlainText : Text.StyledText
                                wrapMode: Text.Wrap
                                maximumLineCount: 3
                                elide: Text.ElideRight
                                font.italic: card.isComment
                            }
                        }
                        QQC2.Label {
                            visible: card.isComment && !card.modelData.anchored
                            text: KI18n.i18nc("@info the commented text was deleted", "Text removed")
                            font: Kirigami.Theme.smallFont
                            color: Kirigami.Theme.negativeTextColor
                        }

                        // Posts (comments), or who suggested it.
                        Repeater {
                            model: card.isComment ? card.modelData.posts : [{ author: card.modelData.author, time: card.modelData.time, text: "" }]
                            delegate: ColumnLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 0
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    text: (modelData.author || KI18n.i18nc("@info unknown author", "Someone"))
                                          + (modelData.time ? "  ·  " + ReviewHelper.relativeTime(modelData.time) : "")
                                    font.bold: true
                                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                                    elide: Text.ElideRight
                                }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    visible: text.length > 0
                                    text: modelData.text
                                    wrapMode: Text.Wrap
                                }
                            }
                        }

                        // Reply (comments with a thread).
                        QQC2.TextField {
                            id: replyField
                            Layout.fillWidth: true
                            visible: card.isComment && !!card.modelData.id && card.modelData.posts.length > 0 && !card.resolved
                            placeholderText: KI18n.i18nc("@info:placeholder", "Reply")
                            readonly property string draftOf: card.isComment ? card.modelData.id ?? "" : ""
                            onDraftOfChanged: text = root.drafts[draftOf] ?? ""
                            onTextEdited: root.drafts[draftOf] = text
                            onAccepted: {
                                delete root.drafts[draftOf];
                                if (text.trim()) {
                                    root.act({ type: "reply", id: card.modelData.id, author: ReviewHelper.authorName(), time: ReviewHelper.now(), text: text.trim() });
                                    text = "";
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Item { Layout.fillWidth: true }
                            QQC2.ToolButton {
                                visible: card.isComment && !!card.modelData.id && card.modelData.posts.length > 0
                                text: card.resolved ? KI18n.i18nc("@action:button", "Reopen") : KI18n.i18nc("@action:button", "Resolve")
                                icon.name: card.resolved ? "edit-undo" : "dialog-ok"
                                onClicked: root.act({ type: card.resolved ? "reopen" : "resolve", id: card.modelData.id })
                            }
                            QQC2.ToolButton {
                                visible: card.isComment
                                icon.name: "edit-delete"
                                display: QQC2.AbstractButton.IconOnly
                                text: KI18n.i18nc("@action:button", "Delete Comment")
                                QQC2.ToolTip.text: text
                                QQC2.ToolTip.visible: hovered
                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                onClicked: root.act({ type: "deleteComment", id: card.modelData.ref })
                            }
                            QQC2.ToolButton {
                                visible: !card.isComment
                                icon.name: "dialog-ok-apply"
                                text: KI18n.i18nc("@action:button", "Accept")
                                enabled: !EditorActions.viewing
                                onClicked: root.act({ type: "accept", id: card.modelData.ref })
                            }
                            QQC2.ToolButton {
                                visible: !card.isComment
                                icon.name: "dialog-cancel"
                                text: KI18n.i18nc("@action:button", "Reject")
                                enabled: !EditorActions.viewing
                                onClicked: root.act({ type: "reject", id: card.modelData.ref })
                            }
                        }
                    }
                }
            }
        }
    }
}
