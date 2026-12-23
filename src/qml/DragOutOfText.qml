// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick

/// In a field for the text of a block: dragging selects text, and blocks once the mouse is in another block.
/// (The field keeps the mouse to itself, so the view does not see this.)
PointHandler {
    acceptedButtons: Qt.LeftButton
    onPointChanged: {
        if (active) {
            EditorActions.viewOf(parent)?.dragOutOfText(point.scenePressPosition, point.scenePosition);
        }
    }
}
