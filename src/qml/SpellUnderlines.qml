// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

import QtQuick
import QtQuick.Shapes

import org.kde.kirigami as Kirigami
import org.kde.marknote

// Red wavy lines under the misspelled words of a text editor (SpellChecker;
// the "Check spelling" setting). Drawn here because Qt Quick text renders
// neither wavy nor coloured underlines from a QTextCharFormat. Put it inside
// the editor: it uses the editor's coordinates.
Shape {
    id: root

    required property Item target
    // A whole note's Markdown (code blocks and front matter skipped) rather than one block.
    property bool source: false
    property bool active: Config.checkSpelling
    property color color: Kirigami.Theme.negativeTextColor

    property string svg: ""

    x: 0
    y: 0
    width: target ? target.width : 0
    height: target ? target.height : 0
    visible: active && svg.length > 0
    enabled: false
    preferredRendererType: Shape.GeometryRenderer

    function wave(x0: real, x1: real, y: real): string {
        let s = "M " + x0.toFixed(1) + " " + y.toFixed(1);
        let up = true;
        for (let x = x0 + 2; x < x1 + 1.9; x += 2) {
            s += " L " + Math.min(x, x1).toFixed(1) + " " + (up ? y - 1.5 : y).toFixed(1);
            up = !up;
        }
        return s + " ";
    }

    function refresh(): void {
        if (!root.active || !root.target || !root.target.visible) {
            root.svg = "";
            return;
        }
        const t = root.target;
        const r = SpellChecker.misspelledIn(t.text, root.source);
        let path = "";
        for (let i = 0; i + 1 < r.length; i += 2) {
            const a = t.positionToRectangle(r[i]);
            let b = t.positionToRectangle(r[i + 1]);
            if (Math.abs(b.y - a.y) > 1) {
                // The word ends a wrapped line: measure its last character instead.
                const c = t.positionToRectangle(r[i + 1] - 1);
                b = Qt.rect(c.x + Math.max(4, c.x - t.positionToRectangle(Math.max(r[i], r[i + 1] - 2)).x), c.y, 0, c.height);
                if (Math.abs(c.y - a.y) > 1) {
                    continue;
                }
            }
            if (b.x - a.x < 2) {
                continue;
            }
            path += root.wave(a.x, b.x, a.y + a.height - 1);
        }
        root.svg = path;
    }

    Timer {
        id: refreshTimer
        interval: 150
        onTriggered: root.refresh()
    }
    function schedule(): void {
        refreshTimer.restart();
    }

    onActiveChanged: refresh()
    Component.onCompleted: schedule()
    Connections {
        target: root.target
        function onTextChanged() { root.schedule() }
        function onWidthChanged() { root.schedule() }
        function onContentHeightChanged() { root.schedule() }
        function onVisibleChanged() { root.schedule() }
        function onFontChanged() { root.schedule() }
    }
    Connections {
        target: SpellChecker
        function onDictionaryChanged() { root.schedule() }
    }

    ShapePath {
        strokeColor: root.color
        strokeWidth: 1
        fillColor: "transparent"
        PathSvg { path: root.svg }
    }
}
