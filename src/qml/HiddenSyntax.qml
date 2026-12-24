// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.marknote

/// Hides review markers (docs/review.md) and the tags of colors (docs/colors.md) in a
/// text being edited: the caret steps over them, and no edit cuts one. (BlockText does
/// the same for a block of text.)
Item {
    id: root

    required property TextEdit field
    readonly property bool any: ReviewHelper.hasHidden(root.field.text)
    property int lastCaret: 0
    property bool snapping: false

    visible: false

    ReviewHighlighter {
        textDocument: root.field.textDocument
        hideSyntax: true
        dark: Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor) === Kirigami.ColorUtils.Dark
        insertColor: Kirigami.Theme.positiveTextColor
        deleteColor: Kirigami.Theme.negativeTextColor
        anchorColor: Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.neutralTextColor.r, Kirigami.Theme.neutralTextColor.g, Kirigami.Theme.neutralTextColor.b, 0.35))
        syntaxColor: Kirigami.Theme.disabledTextColor
    }

    Connections {
        target: root.field
        function onCursorPositionChanged(): void {
            if (root.any && !root.snapping) {
                Qt.callLater(root.snap); // (while typing, the caret moves before the text follows)
            } else {
                root.lastCaret = root.field.cursorPosition;
            }
        }
    }
    function moveTo(pos: int, select: bool): void {
        root.snapping = true;
        if (select) {
            root.field.moveCursorSelection(pos, TextEdit.SelectCharacters);
        } else {
            root.field.cursorPosition = pos;
        }
        root.snapping = false;
        root.lastCaret = root.field.cursorPosition;
    }
    /// Out of hidden text, the way the caret was going.
    function snap(): void {
        if (typeof root === "undefined" || !root || !root.field) {
            return; // (the field is going)
        }
        const pos = root.field.cursorPosition;
        if (ReviewHelper.inSyntax(root.field.text, pos)) {
            root.moveTo(ReviewHelper.skipSyntax(root.field.text, pos, pos >= root.lastCaret), root.field.selectionStart !== root.field.selectionEnd);
        }
        root.lastCaret = root.field.cursorPosition;
    }
    /// The edit "replace [from, to) with insert", made to the text people see.
    function replace(from: int, to: int, insert: string, forward: bool): void {
        const r = ReviewHelper.directInBlock(root.field.text, from, to, insert, forward);
        root.snapping = true;
        if (r.text !== root.field.text) {
            root.field.text = r.text;
        }
        root.field.cursorPosition = Math.min(r.cursor, root.field.length);
        root.snapping = false;
        root.lastCaret = root.field.cursorPosition;
    }
    /// Whether nothing people see is before the caret (forward: after it).
    function atEdge(forward: bool): bool {
        const f = root.field;
        return forward ? !ReviewHelper.hasVisible(f.text, f.cursorPosition, f.length) : !ReviewHelper.hasVisible(f.text, 0, f.cursorPosition);
    }
    /// The keys this takes over; true when handled. @p edits: also those that change the text.
    function handle(event, edits: bool): bool {
        const f = root.field;
        if (!root.any) {
            return false;
        }
        const ctrl = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
        const alt = (event.modifiers & Qt.AltModifier) !== 0;
        const a = f.selectionStart;
        const b = f.selectionEnd;
        const pos = f.cursorPosition;
        if (event.matches(StandardKey.Copy) || (edits && event.matches(StandardKey.Cut))) {
            if (a !== b) {
                ReviewHelper.copyToClipboard(f.text, a, b);
                if (event.matches(StandardKey.Cut)) root.replace(a, b, "", false);
            }
            return true;
        }
        if ((event.key === Qt.Key_Left || event.key === Qt.Key_Right) && !ctrl && !alt) {
            const shift = (event.modifiers & Qt.ShiftModifier) !== 0;
            const next = ReviewHelper.stepCaret(f.text, pos, event.key === Qt.Key_Right);
            if ((!shift && a !== b) || root.atEdge(event.key === Qt.Key_Right)) {
                return false;
            }
            root.moveTo(next, shift);
            return true;
        }
        if (!edits) {
            return false;
        }
        if (event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete) {
            const forward = event.key === Qt.Key_Delete;
            if (a !== b) {
                root.replace(a, b, "", forward);
            } else if (!root.atEdge(forward)) {
                let to = ReviewHelper.stepCaret(f.text, pos, forward);
                if (ctrl) {
                    const word = (forward ? /^\s*\S*/ : /\S*\s*$/).exec(forward ? f.text.slice(pos) : f.text.slice(0, pos))[0].length;
                    to = forward ? Math.max(to, pos + word) : Math.min(to, pos - word);
                }
                root.replace(Math.min(pos, to), Math.max(pos, to), "", forward);
            }
            return true;
        }
        if (event.matches(StandardKey.Paste)) {
            const text = ReviewHelper.clipboardText().replace(/\s*\n\s*/g, " ");
            if (text.length > 0) root.replace(a, b, text, false);
            return true;
        }
        if (!ctrl && !alt && event.text.length > 0 && event.text.charCodeAt(0) >= 32 && event.text.charCodeAt(0) !== 127 && (a !== b || ReviewHelper.inSyntax(f.text, pos))) {
            root.replace(a, b, event.text, false);
            return true;
        }
        return false;
    }
}
