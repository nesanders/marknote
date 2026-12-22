// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick

/// A row of NearbyRows: a place in the list, and what is in it once it is near.
Item {
    id: row

    required property int index
    required property NearbyRows list
    property alias content: loader.sourceComponent
    /// What is in the row (null while the row is far away).
    readonly property Item item: loader.item
    /// Kept wherever the note is scrolled to: it has the caret, or is being dragged.
    property bool held: false
    /// How much higher than a plain row it is (its notes), while it is not made.
    property real extraHeight: 0

    readonly property bool seen: index >= list.firstSeen && index <= list.lastSeen
    readonly property bool near: index >= list.firstMade && index <= list.lastMade
    property real knownHeight: -1
    readonly property real plainHeight: list.plainHeight
    onPlainHeightChanged: knownHeight = -1 // (another font size)

    width: list.width
    height: loader.item ? loader.item.implicitHeight : knownHeight >= 0 ? knownHeight : list.rowHeight + extraHeight

    Loader {
        id: loader
        width: row.width
        active: row.near || row.held
        asynchronous: !row.seen && !row.held
    }

    onHeightChanged: row.measure()
    onItemChanged: row.measure()
    function measure(): void {
        if (!loader.item) {
            return;
        }
        row.knownHeight = row.height;
        if (!row.list.measured && row.extraHeight === 0 && row.height > 0) {
            row.list.measured = true;
            row.list.rowHeight = row.height;
        }
    }
}
