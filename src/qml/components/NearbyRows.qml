// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick

/// A long list inside a block of a note. All its rows (NearbyRow, in a
/// Repeater) are there with their place and height, but only what is in the
/// ones near the seen part of the note is made: a to-do list of 150 items took
/// most of a second to open. Rows in sight are made at once, those a screen
/// further up and down one at a time while nothing else is to do.
Column {
    id: column

    /// The note's blocks, the view that scrolls.
    property Flickable view: null
    property Repeater rows: null
    /// About how high a plain row is…
    property real plainHeight: 24
    onPlainHeightChanged: {
        measured = false;
        rowHeight = plainHeight;
    }
    /// …and how high the first one made was.
    property real rowHeight: plainHeight
    property bool measured: false

    property int firstSeen: 0
    property int lastSeen: -1
    property int firstMade: 0
    property int lastMade: -1

    /// The row at @p y (the nearest one, outside the list).
    function rowAt(y: real): int {
        let low = 0;
        let high = column.rows.count - 1;
        if (high > 0 && !(column.rows.itemAt(high)?.y > 0)) {
            return Math.max(0, Math.min(high, Math.floor(y / column.rowHeight))); // (not laid out yet)
        }
        while (low < high) {
            const middle = Math.floor((low + high) / 2);
            const row = column.rows.itemAt(middle);
            if (!row || row.y + row.height > y) {
                high = middle;
            } else {
                low = middle + 1;
            }
        }
        return low;
    }

    function look(): void {
        if (!column.view || !column.rows || column.view.height <= 0) {
            return;
        }
        const top = column.mapFromItem(column.view, 0, 0).y;
        const first = column.rowAt(top);
        const around = Math.ceil(column.view.height / column.rowHeight);
        // (Rows just added are not in their place yet: never more than fit.)
        const last = Math.min(column.rowAt(top + column.view.height), first + 2 * around);
        column.firstMade = first - around;
        column.lastMade = last + around;
        column.firstSeen = first;
        column.lastSeen = last;
    }

    onViewChanged: look()
    onRowsChanged: look()
    onHeightChanged: look()
    Component.onCompleted: look()

    Connections {
        target: column.view
        function onContentYChanged(): void { column.look(); }
        function onHeightChanged(): void { column.look(); }
        function onContentHeightChanged(): void { column.look(); }
    }
}
