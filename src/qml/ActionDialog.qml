// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.kirigami as Kirigami
import org.kde.ki18n
import org.kde.marknote

/// "/action" (docs/todo.md, "Actions"): capture a task. What to do, an
/// optional due date, and where it goes (the Inbox, or any to-do list). The
/// task is added as a row at the bottom of that list and a card for it goes
/// into the note.
Kirigami.Dialog {
    id: root

    /// The note being edited (its model, file and notebook).
    property var model: null
    property string notePath
    property string notebookPath

    /// The task, its due date (YYYY-MM-DD or empty) and the destination entry (see ActionHelper.destinations()).
    signal captured(string text, string due, var destination)

    property string due: ""
    property var destination: ({ label: i18nc("@item the notebook's Inbox", "Inbox"), inbox: true, file: "", block: 0 })
    readonly property bool valid: textField.text.trim().length > 0

    title: KI18n.i18nc("@title:window", "Add Action")
    standardButtons: QQC2.Dialog.Cancel
    preferredWidth: Kirigami.Units.gridUnit * 28
    padding: Kirigami.Units.largeSpacing

    customFooterActions: [
        Kirigami.Action {
            text: KI18n.i18nc("@action:button", "Add")
            icon.name: "list-add"
            enabled: root.valid
            onTriggered: root.submit()
        }
    ]

    function submit(): void {
        if (!root.valid) {
            return;
        }
        const text = textField.text.trim().replace(/\s+/g, " ");
        const due = root.due;
        const destination = root.destination;
        root.close();
        root.captured(text, due, destination);
    }

    onOpened: {
        textField.text = "";
        root.due = "";
        root.destination = { label: i18nc("@item the notebook's Inbox", "Inbox"), inbox: true, file: "", block: 0 };
        // Read the notebook's notes now, so the destination list is ready when it is asked for.
        ActionHelper.prepare(root.notebookPath);
        textField.forceActiveFocus();
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            QQC2.Label {
                text: i18nc("@label:textbox what the task is", "Task")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }
            QQC2.TextField {
                id: textField
                Layout.fillWidth: true
                placeholderText: i18nc("@info:placeholder", "What needs doing?")
                onAccepted: root.submit()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.largeSpacing

            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                spacing: Kirigami.Units.smallSpacing

                QQC2.Label {
                    text: i18nc("@label due date of a task", "Due date")
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
                RowLayout {
                    spacing: 0
                    QQC2.Button {
                        id: dueButton
                        icon.name: "view-calendar"
                        text: root.due.length > 0 ? TodoHelper.dateLabel(root.due) : i18nc("@action:button no due date", "No date")
                        onClicked: dueDialog.openAt(dueButton, root.due)
                    }
                    QQC2.ToolButton {
                        visible: root.due.length > 0
                        icon.name: "edit-clear"
                        text: i18nc("@action:button", "Clear Date")
                        display: QQC2.AbstractButton.IconOnly
                        onClicked: root.due = ""
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                spacing: Kirigami.Units.smallSpacing

                QQC2.Label {
                    text: i18nc("@label where the task goes", "Destination")
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
                QQC2.Button {
                    id: destButton
                    Layout.fillWidth: true
                    icon.name: root.destination.inbox ? "mail-folder-inbox" : "view-list-details"
                    text: root.destination.label
                    rightPadding: Kirigami.Units.iconSizes.small + Kirigami.Units.largeSpacing * 2
                    Kirigami.Icon {
                        anchors.right: parent.right
                        anchors.rightMargin: Kirigami.Units.largeSpacing
                        anchors.verticalCenter: parent.verticalCenter
                        source: "arrow-down"
                        width: Kirigami.Units.iconSizes.small
                        height: width
                        opacity: 0.7
                    }
                    onClicked: destPopup.openAt(destButton)
                }
            }
        }

        TodoDueDialog {
            id: dueDialog
            visible: false
            onPicked: (date) => root.due = date
        }

        ActionDestinationPopup {
            id: destPopup
            model: root.model
            notePath: root.notePath
            notebookPath: root.notebookPath
            currentInbox: root.destination.inbox
            currentFile: root.destination.file ?? ""
            currentBlock: root.destination.block ?? -1
            onChosen: (entry) => root.destination = entry
        }
    }
}
