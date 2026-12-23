// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.kirigami as Kirigami
import org.kde.marknote
import "components"

/// An action card (docs/todo.md, "Actions"): a live view of a row in a to-do
/// list of another note (or this one): its checkbox, text, due date, where
/// it is now (a dropdown that moves it) and a link to open the list. Ticking
/// or editing here edits the row in that note, and what changes in the list
/// shows here. Click the card to select it; Delete removes the card (the row
/// stays in its list).
BlockTemplate {
    id: root

    isFinalBlock: true

    topMargin: Kirigami.Units.smallSpacing
    bottomMargin: Kirigami.Units.smallSpacing

    readonly property string actionMd: root.block.data.action ?? ""
    readonly property bool readOnly: EditorActions.viewing
    readonly property bool found: card.status === "ok"

    ActionCard {
        id: card
        model: root.cppModel
        commands: CommandManager
        notePath: NavigationController.absoluteNotePath
        notebookPath: NavigationController.notebookPath
        block: root.block
        markdown: root.actionMd
    }

    function select(): void {
        if (root.cppModel) {
            root.cppModel.clearFocus();
            root.cppModel.selectBlock(root.block);
        }
        root.forceActiveFocus();
    }

    function tell(message: string): void {
        if (message.length > 0) {
            applicationWindow().showPassiveNotification(message, "long");
        }
    }

    function openList(): void {
        const path = card.listPath();
        if (path.length > 0) {
            NavigationController.notePath = path;
        }
    }

    blockComponent: Item {
        implicitHeight: box.implicitHeight

        // The due-date menu and the destination list are made when first used (a note can hold many cards).
        Loader {
            id: dueLoader
            active: false
            sourceComponent: TodoDueDialog {
                onPicked: (date) => root.tell(card.setDue(date))
            }
        }
        Loader {
            id: destLoader
            active: false
            sourceComponent: ActionDestinationPopup {
                model: root.cppModel
                notePath: NavigationController.absoluteNotePath
                notebookPath: NavigationController.notebookPath
                currentFile: card.targetFile
                currentBlock: card.blockIndex
                currentInbox: card.inbox
                onChosen: (entry) => {
                    if (root.isCurrentPlace(entry)) {
                        return;
                    }
                    const r = card.moveTo(entry);
                    root.tell(r.ok ? (r.warning ?? "") : r.error);
                }
            }
        }

        QQC2.Control {
            id: box

            width: Math.min(parent.width, Kirigami.Units.gridUnit * 40)
            leftPadding: Kirigami.Units.smallSpacing * 2
            rightPadding: Kirigami.Units.smallSpacing
            topPadding: Kirigami.Units.smallSpacing
            bottomPadding: Kirigami.Units.smallSpacing
            hoverEnabled: true

            Accessible.role: Accessible.ListItem
            Accessible.name: card.text

            background: Rectangle {
                radius: Kirigami.Units.cornerRadius * 2
                color: root.isSelected ? "transparent" : Qt.alpha(Kirigami.Theme.textColor, box.hovered ? 0.07 : 0.04)
                border.width: 1
                border.color: root.isSelected ? Kirigami.Theme.highlightColor : Qt.alpha(Kirigami.Theme.textColor, 0.15)
                Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }

                TapHandler {
                    acceptedButtons: Qt.LeftButton
                    onTapped: root.select()
                }
            }

            contentItem: RowLayout {
                spacing: Kirigami.Units.smallSpacing

                // The row, found.
                TaskCheckBox {
                    id: tick
                    visible: root.found
                    enabled: !root.readOnly
                    checked: card.checked
                    onToggled: {
                        const error = card.setChecked(checked);
                        if (error.length > 0) {
                            checked = Qt.binding(() => card.checked);
                            root.tell(error);
                        }
                    }
                }

                QQC2.Label {
                    id: label
                    visible: root.found && !editor.visible
                    Layout.fillWidth: true
                    text: card.text.length > 0 ? card.text : i18nc("@info empty to-do item", "(empty)")
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    font.strikeout: card.checked
                    opacity: card.checked || card.text.length === 0 ? 0.55 : 1

                    TapHandler {
                        enabled: !root.readOnly
                        acceptedButtons: Qt.LeftButton
                        onTapped: {
                            if (root.cppModel) {
                                root.cppModel.clearFocus();
                            }
                            editor.text = card.text;
                            editor.visible = true;
                            Qt.callLater(() => {
                                editor.forceActiveFocus();
                                editor.selectAll();
                            });
                        }
                    }
                }

                QQC2.TextField {
                    id: editor
                    DragOutOfText {}
                    visible: false
                    Layout.fillWidth: true
                    padding: Kirigami.Units.smallSpacing
                    onAccepted: finish(true)
                    onActiveFocusChanged: if (!activeFocus && visible) finish(true)
                    Keys.onEscapePressed: finish(false)

                    function finish(save: bool): void {
                        if (!visible) {
                            return;
                        }
                        visible = false;
                        if (save && text !== card.text) {
                            root.tell(card.setText(text));
                        }
                    }
                }

                QQC2.AbstractButton {
                    id: dueChip
                    visible: root.found && (card.due.length > 0 || box.hovered || root.isSelected) && !editor.visible
                    enabled: !root.readOnly
                    readonly property string state_: card.checked || card.due.length === 0 ? "" : TodoHelper.dueState(card.due)
                    readonly property color tint: state_ === "overdue" ? Kirigami.Theme.negativeTextColor
                                                : state_ === "today" ? Kirigami.Theme.neutralTextColor
                                                : Kirigami.Theme.disabledTextColor
                    leftPadding: Kirigami.Units.smallSpacing * 1.5
                    rightPadding: Kirigami.Units.smallSpacing * 1.5
                    topPadding: Kirigami.Units.smallSpacing / 2
                    bottomPadding: Kirigami.Units.smallSpacing / 2
                    hoverEnabled: true
                    onClicked: {
                        dueLoader.active = true;
                        dueLoader.item.openAt(dueChip, card.due);
                    }

                    contentItem: QQC2.Label {
                        text: card.due.length > 0 ? "📅 " + TodoHelper.dateLabel(card.due) : i18nc("@action:button add a due date", "📅 Date")
                        color: dueChip.state_ === "" ? Kirigami.Theme.textColor : dueChip.tint
                        opacity: card.due.length === 0 || card.checked ? 0.6 : 1
                        font: Kirigami.Theme.smallFont
                    }
                    background: Rectangle {
                        radius: height / 2
                        color: Qt.alpha(dueChip.tint, dueChip.hovered ? 0.25 : 0.12)
                        border.width: dueChip.state_ === "" ? 0 : 1
                        border.color: Qt.alpha(dueChip.tint, 0.4)
                    }
                }

                // Where the row is now; a dropdown that moves it.
                QQC2.AbstractButton {
                    id: placeChip
                    visible: root.found && !editor.visible
                    enabled: !root.readOnly
                    Layout.maximumWidth: box.width * 0.42
                    leftPadding: Kirigami.Units.smallSpacing * 1.5
                    rightPadding: Kirigami.Units.smallSpacing
                    topPadding: Kirigami.Units.smallSpacing / 2
                    bottomPadding: Kirigami.Units.smallSpacing / 2
                    hoverEnabled: true
                    onClicked: {
                        destLoader.active = true;
                        destLoader.item.openAt(placeChip);
                    }

                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.text: i18nc("@info:tooltip", "Move to another list")
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.smallSpacing / 2
                        Kirigami.Icon {
                            source: card.inbox ? "mail-folder-inbox" : "view-list-details"
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: Kirigami.Units.iconSizes.small
                            opacity: 0.7
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: card.place
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            font: Kirigami.Theme.smallFont
                        }
                        Kirigami.Icon {
                            source: "arrow-down"
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: Kirigami.Units.iconSizes.small
                            opacity: 0.7
                        }
                    }
                    background: Rectangle {
                        radius: height / 2
                        color: Qt.alpha(Kirigami.Theme.textColor, placeChip.hovered ? 0.12 : 0.06)
                    }
                }

                QQC2.ToolButton {
                    visible: root.found && !editor.visible
                    icon.name: "go-next"
                    text: i18nc("@action:button open the list the action is in", "Open List")
                    display: QQC2.AbstractButton.IconOnly
                    onClicked: root.openList()

                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }

                // The row or its note is gone.
                Kirigami.Icon {
                    visible: !root.found
                    source: card.status === "locked" ? "lock" : "dialog-warning"
                    implicitWidth: Kirigami.Units.iconSizes.smallMedium
                    implicitHeight: Kirigami.Units.iconSizes.smallMedium
                    opacity: 0.7
                }
                QQC2.Label {
                    visible: !root.found
                    Layout.fillWidth: true
                    text: card.status === "locked" ? i18nc("@info action card", "Locked note: unlock to edit") : i18nc("@info action card", "Action not found")
                    color: card.status === "locked" ? Kirigami.Theme.disabledTextColor : Kirigami.Theme.negativeTextColor
                    elide: Text.ElideRight
                }
                QQC2.ToolButton {
                    visible: card.status === "no-note" || card.status === "no-row"
                    enabled: !root.readOnly
                    icon.name: "edit-delete"
                    text: i18nc("@action:button remove the card", "Remove")
                    onClicked: card.removeCard()
                }
            }
        }
    }

    function isCurrentPlace(entry: var): bool {
        if (entry.inbox) {
            return card.inbox;
        }
        return !card.inbox && entry.file === card.targetFile && entry.block === card.blockIndex;
    }

    Keys.onPressed: (event) => {
        if ((event.key === Qt.Key_Delete || event.key === Qt.Key_Backspace) && root.isSelected && !root.readOnly) {
            CommandManager.removeBlocks([root.block]);
            event.accepted = true;
        } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && root.isSelected && root.found) {
            root.openList();
            event.accepted = true;
        }
    }
}
