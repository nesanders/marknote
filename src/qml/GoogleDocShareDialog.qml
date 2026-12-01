// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.ki18n

/**
 * A note shared as a Google Doc (docs/gdocs.md): its link, and the way to
 * Google's sharing settings (there is no URL that opens Google's Share dialog
 * itself, so this opens the Doc). Shown after "Share as Google Doc" publishes,
 * and from "Share Linked Google Doc…" and the review panel's "Link and Sharing…".
 * Matches ShareDocDialog in the web app (web/src/ui/dialogs.jsx).
 */
Kirigami.Dialog {
    id: root

    required property string url

    title: KI18n.i18nc("@title:window", "Google Doc")
    preferredWidth: Kirigami.Units.gridUnit * 26
    padding: Kirigami.Units.largeSpacing
    onClosed: destroy()

    customFooterActions: [
        Kirigami.Action {
            text: KI18n.i18nc("@action:button", "Done")
            icon.name: "dialog-ok"
            onTriggered: root.close()
        },
        Kirigami.Action {
            text: KI18n.i18nc("@action:button", "Open Sharing Settings")
            icon.name: "document-share"
            tooltip: KI18n.i18nc("@info:tooltip", "Opens the Doc in Google Docs; choose Share at the top right")
            onTriggered: {
                Qt.openUrlExternally(root.url);
                root.close();
            }
        }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Controls.Label {
            Layout.fillWidth: true
            Layout.preferredWidth: Kirigami.Units.gridUnit * 24
            wrapMode: Text.Wrap
            text: KI18n.i18nc("@info", "This note is shared as a Google Doc. Comments and suggested edits made there sync back here.")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing
            Controls.TextField {
                id: urlField
                Layout.fillWidth: true
                Layout.preferredWidth: Kirigami.Units.gridUnit * 16
                readOnly: true
                text: root.url
                Accessible.name: KI18n.i18nc("@label", "Google Doc link")
                onActiveFocusChanged: if (activeFocus) selectAll()
            }
            Controls.Button {
                id: copyButton
                property bool copied: false
                icon.name: copied ? "checkmark" : "edit-copy"
                text: copied ? KI18n.i18nc("@action:button the link was copied", "Copied") : KI18n.i18nc("@action:button", "Copy")
                onClicked: {
                    urlField.selectAll();
                    urlField.copy();
                    urlField.deselect();
                    copied = true;
                }
            }
        }

        Controls.Label {
            Layout.fillWidth: true
            Layout.preferredWidth: Kirigami.Units.gridUnit * 24
            wrapMode: Text.Wrap
            textFormat: Text.StyledText
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.disabledTextColor
            text: KI18n.i18nc("@info", "Only you can open the Doc until you share it. Open Sharing Settings opens the Doc in Google Docs: choose <b>Share</b> at the top right to add people or let anyone with the link comment.")
        }
    }
}
