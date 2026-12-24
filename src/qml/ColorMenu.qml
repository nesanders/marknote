// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami
import org.kde.ki18n
import org.kde.marknote

/// The colors for text, or for highlights (docs/colors.md), as a menu.
Controls.Menu {
    id: root

    property bool highlight: false
    /// @p look: {color} or {back}, a name of the palette or "" for none.
    signal picked(var look)

    title: root.highlight ? KI18n.i18nc("@title:menu", "Highlight") : KI18n.i18nc("@title:menu", "Text Color")
    icon.name: root.highlight ? "draw-highlight" : "format-text-color"

    function pick(name: string): void {
        root.picked(root.highlight ? { back: name } : { color: name });
    }

    BlockMenuItem {
        text: ColorHelper.label("")
        icon.name: "edit-none"
        onTriggered: root.pick("")
    }
    Controls.MenuSeparator {}
    Instantiator {
        model: ColorHelper.names()
        delegate: BlockMenuItem {
            required property string modelData
            text: ColorHelper.label(modelData)
            colorName: modelData
            highlightName: root.highlight
            onTriggered: root.pick(modelData)
        }
        onObjectAdded: (index, object) => root.insertItem(index + 2, object)
        onObjectRemoved: (index, object) => root.removeItem(object)
    }
}
