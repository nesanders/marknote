// SPDX-FileCopyrightText: 2026 Prayag Jain <prayagjain2@gmail.com>
// SPDX-License-Identifier: LGPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Window

import org.kde.kirigami as Kirigami
import org.kde.marknote
import org.kde.ki18n

Item {
    id: root

    implicitHeight: editing && field ? field.implicitHeight : pictureLoader.item ? pictureLoader.item.implicitHeight : textView.implicitHeight
    implicitWidth: editing && field ? field.implicitWidth : textView.implicitWidth

    /// Where the text is edited. Made when editing first starts: a note has many
    /// blocks, and only one is edited at a time.
    property TextArea field: null
    onEditingChanged: {
        if (editing && !field) {
            field = fieldComponent.createObject(root) as TextArea;
        }
    }

    required property var block
    required property var html
    /// What was shown when editing began.
    property string lastHtml: ""
    onHtmlChanged: if (!root.editing) root.lastHtml = root.html ?? ""
    required property var md
    required property var blockType
    required property var delegateModel
    required property var index

    onMdChanged: {
        if (field) {
            if (field.text !== root.md) {
                // Changed under the caret (a Google Docs sync): it stays by the text it was at.
                const was = field.text;
                const now = root.md;
                const pos = field.cursorPosition;
                field.internalSet = true;
                field.text = now;
                field.internalSet = false;
                if (root.editing) {
                    field.cursorPosition = root.caretAfter(was, now, pos);
                    field.lastSavedTextParsed = false; // parsed when it is left
                }
            }
            field.suggestShadow = root.md;
            field.lastSavedText = root.md;
        }
    }

    /// Where the caret at @p pos of @p was is in @p now.
    function caretAfter(was: string, now: string, pos: int): int {
        const least = Math.min(was.length, now.length);
        let pre = 0;
        while (pre < least && was[pre] === now[pre]) ++pre;
        if (pos <= pre) {
            return pos;
        }
        let suf = 0;
        while (suf < least - pre && was[was.length - 1 - suf] === now[now.length - 1 - suf]) ++suf;
        return pos >= was.length - suf ? now.length - (was.length - pos) : Math.min(pos, now.length - suf);
    }

    readonly property var model: delegateModel.model
    readonly property var modelIndex: delegateModel.modelIndex(index)

    /// The text of a ticked item of a checklist: muted and struck through, as in a to-do block.
    readonly property bool ticked: {
        const item = root.block?.parent ?? null;
        return item !== null && item.type === MDOptions.ElementType.ListItem && item.data.isChecked === true;
    }
    property var color: root.ticked ? Kirigami.Theme.disabledTextColor : Kirigami.Theme.textColor
    property int padding: 0
    property int fontBold: Kirigami.Theme.defaultFont.bold
    property int fontSize: Math.max(4, Math.round(Config.editorFont.pointSize * Config.editorZoom / 100)) // View › Zoom
    property string fontFamily: Config.editorFont.family

    property bool editing: false
    property int wrapMode: TextEdit.Wrap
    // No wrapping until the block has its width: a block created inside a list
    // is 0 wide at first, and would lay its text out a character per line
    // (slow, and a list view would take that height as its items' size).
    readonly property int effectiveWrapMode: root.width > 1 ? root.wrapMode : TextEdit.NoWrap

    function headingLevel(): int {
        let t = root.md;
        if (!t) return 0;
        let match = t.match(/^\s*(#{1,6}) /);
        return match ? match[1].length : 0;
    }

    function isHeading(): bool {
        return headingLevel() > 0;
    }

    /// Whether there is room left of it (the gutter) for a heading's "## " while it is edited.
    property bool hangsMark: false
    /// Shown where there is no text (the title of a callout or toggle), also while it is edited.
    property string emptyText: ""
    /// The note's first heading, its title: larger than any other heading.
    property bool isTitle: false

    // Notion's type scale: 1.875 / 1.5 / 1.25 × the body text.
    function getFontPointSize(arg): real {
        let level = headingLevel(arg);
        switch (level) {
        case 1: return root.fontSize * (root.isTitle ? 2.5 : 1.875);
        case 2: return root.fontSize * 1.5;
        case 3: return root.fontSize * 1.25;
        case 4: return root.fontSize * 1.0;
        case 5: return root.fontSize * 1.0;
        case 6: return root.fontSize * 1.0;
        default: return root.fontSize;
        }
    }

    // Inline code: the fixed-width font on a light tint (Qt's own <code> style
    // asks for "Courier New", which often falls back to a proportional font).
    readonly property string codeStyle: "font-family:'" + Kirigami.Theme.fixedWidthFont.family + "','Hack','DejaVu Sans Mono',monospace; color:" + Kirigami.Theme.negativeTextColor + "; background-color:"
        + Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.09)) + ";"
    // Comments and suggested edits (docs/review.md): markers drawn as styled text.
    // Coloured text (docs/colors.md) in the shades of the theme.
    readonly property bool dark: Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor) === Kirigami.ColorUtils.Dark
    readonly property string reviewedHtml: {
        const h = ColorHelper.renderHtml(root.html ?? "", root.dark);
        if (!ReviewHelper.hasMarkers(h)) {
            return h;
        }
        return ReviewHelper.renderHtml(h, root.model ? (root.model.resolvedComments ?? []) : [],
                                       Kirigami.Theme.positiveTextColor.toString(),
                                       Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.neutralTextColor.r, Kirigami.Theme.neutralTextColor.g, Kirigami.Theme.neutralTextColor.b, 0.35)).toString(),
                                       Kirigami.Theme.negativeTextColor.toString()) // deletions red, insertions green;
    }
    // Links to notes as page chips (docs/pages.md): the note's icon, no underline.
    readonly property string notePath: NavigationController.noteFullPath.toString()
    readonly property string chippedHtml: root.reviewedHtml.indexOf(".md") === -1 ? root.reviewedHtml
        : PageLinkHelper.renderHtml(root.reviewedHtml, root.notePath, Kirigami.Theme.textColor.toString(), Kirigami.Theme.disabledTextColor.toString())
    /// Height of the lines of its text, in percent of the font's own (a heading's are close already).
    readonly property int lineSpacing: root.isHeading() ? 100 : EditorActions.lineSpacing
    // Formulas as pictures, once they are drawn (src/math).
    readonly property string mathHtml: MathHelper.hasMath(root.chippedHtml) && MathHelper.revision >= 0
        ? MathHelper.renderHtml(root.chippedHtml, root.fontFamily, root.getFontPointSize(), root.color, Screen.devicePixelRatio) : root.chippedHtml
    // Headings in the rendered text: the same type scale and weight as while editing.
    readonly property string styledHtml: root.mathHtml.replace(/<p(?=[ >])([^>]*?)(?: style="([^"]*)")?([^>]*)>/g, (m, before, style, after) => "<p" + before + " style=\"" + (style ? style.replace(/;?$/, "; ") : "") + "line-height:" + root.lineSpacing + "%;\"" + after + ">")
        .replace(/<code>/g, "<code style=\"" + codeStyle + "\">")
        // (A paragraph: Qt's own heading sizes win over any size given to a heading;
        // the block's margins, not the heading's, space it.)
        .replace(/<h([1-6])([^>]*)>/g, (m, level, attrs) => {
            const size = Math.round(root.getFontPointSize() * 10) / 10;
            const weight = root.getFontWeight() >= Font.Bold ? 700 : root.getFontWeight() >= Font.DemiBold ? 600 : 400;
            return "<p" + attrs + " style=\"margin-top:0; margin-bottom:0;\"><span style=\"font-size:" + size + "pt; font-weight:" + weight + ";\">";
        })
        .replace(/<\/h[1-6]>/g, "</span></p>")

    function getFontWeight(arg): int {
        let level = headingLevel(arg);
        switch (level) {
        case 1:
            return root.isTitle ? Font.Bold : Font.DemiBold;
        case 2:
        case 3:
        case 4:
        case 5:
            return Font.DemiBold;
        case 6:
            return Font.Normal;
        default:
            return root.fontBold ? Font.Bold : Font.Normal;
        }
    }

    PageChips {
        id: pageChips
        textDocument: textView.textDocument
        notePath: root.notePath
    }

    // The chips' rounded backgrounds (behind the text) and theme icons.
    Loader {
        anchors.fill: textView
        z: -1
        active: !root.editing && pageChips.chips.length > 0
        sourceComponent: PageChipLayer {
            view: textView
            chips: pageChips.chips
        }
    }

    /// The picture that is all there is in the block (docs/images.md), or null.
    readonly property var picture: {
        const md = root.md ?? "";
        const picture = md.startsWith("![") ? CommandManager.pictureOf(md) : null;
        return picture?.caption !== undefined ? picture : null;
    }
    Loader {
        id: pictureLoader
        width: root.width
        active: root.picture !== null
        visible: !root.editing
        z: 1 // (above the text's mouse area)
        sourceComponent: BlockPicture {
            block: root.block
            picture: root.picture
            source: /<img[^>]*? src="([^"]*)"/.exec(root.html ?? "")?.[1].replace(/&amp;/g, "&") ?? ""
            fontSize: root.fontSize
        }
    }

    TextEdit {
        id: textView

        anchors.fill: parent
        text: root.picture === null ? root.styledHtml : ""
        textFormat: Text.RichText
        color: root.color
        wrapMode: root.effectiveWrapMode
        visible: !root.editing && root.picture === null
        readOnly: true
        selectByMouse: false
        persistentSelection: true // Find shows its match here
        selectionColor: Kirigami.Theme.highlightColor
        selectedTextColor: Kirigami.Theme.highlightedTextColor
        padding: root.padding
        font.pointSize: root.fontSize
        font.bold: root.fontBold
        font.strikeout: root.ticked
        font.family: root.fontFamily
    }

    Label {
        visible: root.emptyText.length > 0 && !root.editing && (root.md ?? "").replace(/^#{1,6}\s*/, "").trim().length === 0
        anchors.fill: textView
        verticalAlignment: Text.AlignVCenter
        text: root.emptyText
        font.pointSize: root.getFontPointSize()
        font.weight: root.getFontWeight()
        color: Kirigami.Theme.disabledTextColor
    }

    MouseArea {
        anchors.fill: textView
        enabled: !root.editing
        hoverEnabled: true
        cursorShape: hoveringLink ? Qt.PointingHandCursor : Qt.IBeamCursor

        property bool hoveringLink: false
        // A page chip under the mouse: a click opens its note (no Ctrl needed).
        property string hoveredPage: ""
        property bool hoveredPageMissing: false

        onPositionChanged: (mouse) => {
            let link = textView.linkAt(mouse.x, mouse.y);
            const page = link.length > 0 && PageLinkHelper.isPageLink(link);
            hoveredPage = page ? link : "";
            hoveredPageMissing = page && !PageLinkHelper.exists(link, root.notePath);
            hoveringLink = (link.length > 0) && ((mouse.modifiers & Qt.ControlModifier) || (page && !hoveredPageMissing));
        }

        onExited: {
            hoveringLink = false;
            hoveredPage = "";
        }

        ToolTip.visible: hoveredPage.length > 0 && hoveredPageMissing
        ToolTip.text: KI18n.i18nc("@info:tooltip a link to a note that does not exist", "Note not found")
        ToolTip.delay: Kirigami.Units.toolTipDelay

        onClicked: (mouse) => {
            if (root.picture) {
                root.model.requestFocus(root.block, root.md.length); // (its Markdown)
                return;
            }
            let link = textView.linkAt(mouse.x, mouse.y);
            if (link.length > 0 && PageLinkHelper.isPageLink(link) && EditorActions.openPageLink(link)) {
                return;
            }
            if (link.startsWith("#") && (mouse.modifiers & Qt.ControlModifier)) {
                EditorActions.openBlockLink(link); // (of this note)
                return;
            }
            if (link.length > 0 && (mouse.modifiers & Qt.ControlModifier)) {
                CommandManager.handleLink(link);
                return;
            }

            // The chips' icons are not in the Markdown.
            const shown = pageChips.withoutIcons(textView.getText(0, textView.text.length), textView.positionAt(mouse.x, mouse.y));
            const cursorPosition = CommandManager.getCursorInMdString(shown.text, root.md, shown.index);

            model.requestFocus(root.block, cursorPosition);
        }
    }

    Component {
        id: fieldComponent

        TextArea {
            id: textEdit

            text: root.md
            readOnly: EditorActions.viewing // Viewing mode: select and copy only
            anchors.fill: parent
            anchors.leftMargin: -textEdit.markWidth
            visible: root.editing
            wrapMode: root.effectiveWrapMode
            background: null
            padding: root.padding
            font.pointSize: root.editing ? root.getFontPointSize() : root.fontSize
            font.bold: root.editing ? (root.isHeading() ? (root.getFontWeight() >= Font.Bold) : Boolean(root.fontBold)) : Boolean(root.fontBold)
            font.weight: root.editing ? root.getFontWeight() : (root.fontBold ? Font.Bold : Font.Normal)
            font.family: root.fontFamily
            font.strikeout: root.ticked
            color: root.color
            selectionColor: Kirigami.ColorUtils.tintWithAlpha(EditorActions.accent, Kirigami.Theme.backgroundColor, 0.4)

            DragOutOfText {}

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                cursorShape: Qt.IBeamCursor
                onClicked: (mouse) => {
                    textEdit.noteSpelling(textEdit.positionAt(mouse.x, mouse.y));
                    textEdit.flushTimer(); // the note as shown, for the menu's review actions
                    textEdit.reportReviewSelection(); // for Add Comment / Suggest Edit in the menu
                    let p = root;
                    while (p) {
                        if (p.openContextMenu) {
                            p.openContextMenu(textEdit, mouse.x, mouse.y);
                            break;
                        }
                        p = p.parent;
                    }
                }
            }

            placeholderText: {
                if (!root.block) {
                    return "";
                }
                if (root.emptyText.length > 0) {
                    return root.emptyText;
                }

                let currentType = root.block.type;
                let parentType = root.block.parent ? root.block.parent.type : -1;

                if (currentType === MDOptions.ElementType.Heading) {
                    return "Heading";
                } else if (parentType === MDOptions.ElementType.ListItem) {
                    return "List item";
                } else if (parentType === MDOptions.ElementType.Blockquote) {
                    // (Text in a callout or toggle is text as anywhere.)
                    return root.block.parent.data.callout === undefined ? "Quote" : "Start typing or press '/' for commands";
                } else {
                    return "Start typing or press '/' for commands";
                }
            }

            // Review markers styled in the raw text, their syntax hidden (the
            // caret steps over it, edits never cut it: directReplace).
            ReviewHighlighter {
                textDocument: textEdit.textDocument
                hideSyntax: true
                dark: root.dark
                insertColor: Kirigami.Theme.positiveTextColor
                deleteColor: Kirigami.Theme.negativeTextColor
                // Opaque, as in the rendered view (a translucent background did not show while editing).
                anchorColor: Qt.tint(Kirigami.Theme.backgroundColor, Qt.rgba(Kirigami.Theme.neutralTextColor.r, Kirigami.Theme.neutralTextColor.g, Kirigami.Theme.neutralTextColor.b, 0.35))
                syntaxColor: Kirigami.Theme.disabledTextColor
            }

            LineSpacing {
                textDocument: textEdit.textDocument
                percent: root.lineSpacing
                hang: textEdit.markWidth
            }
            // A heading's "## " is left of the column, in the block's gutter: its text stays
            // where it is (and wraps as it did) when it is clicked.
            property string headingMark: "" // (not a binding to the text: LineSpacing changes its format)
            function readMark(): void {
                headingMark = root.hangsMark ? /^#{1,6} (?=.)/.exec(textEdit.text)?.[0] ?? "" : "";
            }
            readonly property real markWidth: headingMark.length > 0 && fieldMetrics.height > 0 /* (another font: measured again) */ ? Math.ceil(fieldMetrics.advanceWidth(headingMark)) : 0
            FontMetrics {
                id: fieldMetrics
                font: textEdit.font
            }

            // Misspelled words underlined (the "Check spelling" setting). Only
            // in the block being edited: a Shape in every block makes each move
            // of a block notify everything inside it, which made long lists
            // take minutes to show.
            Loader {
                active: Config.checkSpelling && root.editing
                sourceComponent: SpellUnderlines {
                    target: textEdit
                    active: true
                }
            }

            // Suggesting mode: the edit "replace [from, to) with insert" becomes
            // suggestions (Review::suggestEdit); typing then coalesces as usual.
            function suggestReplace(from: int, to: int, insert: string, forward: bool): void {
                const r = ReviewHelper.suggestInBlock(textEdit.text, root.model.reviewData(), from, to, insert, forward);
                if (!r.ok) {
                    return;
                }
                textEdit.internalSet = true;
                textEdit.text = r.text;
                textEdit.internalSet = false;
                textEdit.suggestShadow = r.text;
                textEdit.cursorPosition = Math.min(r.cursor, textEdit.length);
                if (r.newId.length > 0) {
                    // Who made it: in the note's data from now on (rebuilding the
                    // review block now would end this block's editing).
                    root.model.addPendingSuggestion(r.newId, r.author, r.time);
                }
            }

            // Editing mode in a block with review markers, whose syntax is hidden:
            // the edit "replace [from, to) with insert" made to the text people
            // see (Review::directEdit, docs/review.md "Editing around markers").
            function directReplace(from: int, to: int, insert: string, forward: bool): void {
                const r = ReviewHelper.directInBlock(textEdit.text, from, to, insert, forward);
                if (r.text !== textEdit.text) {
                    textEdit.internalSet = true;
                    textEdit.text = r.text;
                    textEdit.internalSet = false;
                }
                textEdit.caretSnapping = true;
                textEdit.cursorPosition = Math.min(r.cursor, textEdit.length);
                textEdit.caretSnapping = false;
                textEdit.lastCaret = textEdit.cursorPosition;
            }
            // Replaces [from, to) as the mode wants (a spelling correction).
            function replaceRange(from: int, to: int, insert: string): void {
                if (EditorActions.viewing) {
                    return;
                }
                if (EditorActions.suggesting) {
                    suggestReplace(from, to, insert, false);
                } else if (textEdit.hasMarkers) {
                    directReplace(from, to, insert, false);
                } else {
                    textEdit.remove(from, to);
                    textEdit.insert(from, insert);
                    textEdit.cursorPosition = from + insert.length;
                }
            }

            // Whether the block has review markers, or coloured text (their syntax is hidden).
            readonly property bool hasMarkers: ReviewHelper.hasHidden(textEdit.text)
            // The caret never rests inside hidden syntax: it moves on in the
            // direction it was going (a click or a word jump landing there too).
            property int lastCaret: 0
            property bool caretSnapping: false
            function snapCaret(): void {
                if (textEdit.caretSnapping || !textEdit.hasMarkers) {
                    textEdit.lastCaret = textEdit.cursorPosition;
                    return;
                }
                const pos = textEdit.cursorPosition;
                if (ReviewHelper.inSyntax(textEdit.text, pos)) {
                    const to = ReviewHelper.skipSyntax(textEdit.text, pos, pos >= textEdit.lastCaret);
                    textEdit.caretSnapping = true;
                    if (textEdit.selectionStart !== textEdit.selectionEnd) {
                        textEdit.moveCursorSelection(to, TextEdit.SelectCharacters);
                    } else {
                        textEdit.cursorPosition = to;
                    }
                    textEdit.caretSnapping = false;
                }
                textEdit.lastCaret = textEdit.cursorPosition;
            }
            // Left/Right (with Shift: the selection) one character people see at a
            // time, and copying a selection without cutting markers; any mode.
            function handleHiddenSyntax(event): bool {
                if (!textEdit.hasMarkers) {
                    return false;
                }
                const sel = textEdit.selectionStart !== textEdit.selectionEnd;
                if (event.matches(StandardKey.Copy)) {
                    if (sel) {
                        ReviewHelper.copyToClipboard(textEdit.text, textEdit.selectionStart, textEdit.selectionEnd);
                    }
                    return true;
                }
                if (event.key !== Qt.Key_Left && event.key !== Qt.Key_Right) {
                    return false;
                }
                if (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier)) {
                    return false; // word jumps: Qt's, then snapCaret
                }
                const shift = (event.modifiers & Qt.ShiftModifier) !== 0;
                if (!shift && sel) {
                    return false; // collapses the selection
                }
                const pos = textEdit.cursorPosition;
                const next = ReviewHelper.stepCaret(textEdit.text, pos, event.key === Qt.Key_Right);
                if (next === pos) {
                    return false;
                }
                textEdit.caretSnapping = true;
                if (shift) {
                    textEdit.moveCursorSelection(next, TextEdit.SelectCharacters);
                } else {
                    textEdit.cursorPosition = next;
                }
                textEdit.caretSnapping = false;
                textEdit.lastCaret = next;
                return true;
            }
            // Editing mode, a block with markers: deletions, and typing over a
            // selection or inside syntax, go through directReplace. Typing at a
            // plain caret is Qt's own (the same result).
            function handleDirect(event): bool {
                if (EditorActions.suggesting || EditorActions.viewing || !textEdit.hasMarkers) {
                    return false;
                }
                const ctrl = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
                const sel = textEdit.selectionStart !== textEdit.selectionEnd;
                const a = textEdit.selectionStart;
                const b = textEdit.selectionEnd;
                const pos = textEdit.cursorPosition;
                if (event.key === Qt.Key_Backspace) {
                    if (sel) {
                        directReplace(a, b, "", false);
                        return true;
                    }
                    if (!ReviewHelper.hasVisible(textEdit.text, 0, pos)) {
                        textEdit.cursorPosition = 0; // the start of the block: merges, as usual
                        return false;
                    }
                    directReplace(ctrl ? wordBefore(pos) : ReviewHelper.stepCaret(textEdit.text, pos, false), pos, "", false);
                    return true;
                }
                if (event.key === Qt.Key_Delete) {
                    if (sel) {
                        directReplace(a, b, "", true);
                        return true;
                    }
                    if (!ReviewHelper.hasVisible(textEdit.text, pos, textEdit.length)) {
                        textEdit.cursorPosition = textEdit.length; // the end of the block: merges, as usual
                        return false;
                    }
                    directReplace(pos, ctrl ? wordAfter(pos) : ReviewHelper.stepCaret(textEdit.text, pos, true), "", true);
                    return true;
                }
                if (event.matches(StandardKey.Cut)) {
                    smartCut();
                    return true;
                }
                if (!ctrl && !(event.modifiers & Qt.AltModifier) && event.text.length > 0 && event.text.charCodeAt(0) >= 32 && event.text.charCodeAt(0) !== 127
                        && (sel || ReviewHelper.inSyntax(textEdit.text, pos))) {
                    directReplace(a, b, event.text, false);
                    return true;
                }
                return false;
            }

            function extendAcrossBlocks(event): bool {
                const ctrl = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
                const pos = textEdit.cursorPosition;
                const firstLine = textEdit.cursorRectangle.y <= textEdit.positionToRectangle(0).y + 1;
                const lastLine = textEdit.cursorRectangle.y >= textEdit.positionToRectangle(textEdit.length).y - 1;
                const atStart = pos === 0 || (textEdit.hasMarkers && !ReviewHelper.hasVisible(textEdit.text, 0, pos));
                const atEnd = pos === textEdit.length || (textEdit.hasMarkers && !ReviewHelper.hasVisible(textEdit.text, pos, textEdit.length));
                let delta = 0;
                if (event.key === Qt.Key_Up && !ctrl && firstLine) delta = -1;
                else if (event.key === Qt.Key_Down && !ctrl && lastLine) delta = 1;
                else if (event.key === Qt.Key_Left && !ctrl && atStart) delta = -1;
                else if (event.key === Qt.Key_Right && !ctrl && atEnd) delta = 1;
                else if (event.key === Qt.Key_PageUp) delta = -1e6;
                else if (event.key === Qt.Key_PageDown) delta = 1e6;
                else if (event.key === Qt.Key_Home && ctrl) delta = -1e6;
                else if (event.key === Qt.Key_End && ctrl) delta = 1e6;
                if (delta === 0) {
                    return false;
                }
                if (Math.abs(delta) > 1 && event.key !== Qt.Key_Home && event.key !== Qt.Key_End) {
                    delta = 0; // PageUp/PageDown: set below from the view's page size
                }
                let p = root;
                while (p) {
                    if (p.extendBlockSelection) {
                        if (delta === 0) {
                            delta = (event.key === Qt.Key_PageUp ? -1 : 1) * p.pageRows;
                        }
                        flushTimer();
                        return p.extendBlockSelection(root.block, pos, delta);
                    }
                    p = p.parent;
                }
                return false;
            }

            // Right-click: the misspelled word there, for the context menu's suggestions.
            function noteSpelling(pos: int): void {
                EditorActions.spellTarget = null;
                if (!Config.checkSpelling || pos < 0) {
                    return;
                }
                const w = SpellChecker.wordAt(textEdit.text, pos);
                if (w.word && w.misspelled) {
                    EditorActions.spellTarget = { block: root.block, start: w.start, end: w.end, word: w.word,
                                                  suggestions: SpellChecker.suggestions(w.word) };
                }
            }

            // Set while the text is changed on purpose (not by typing): the
            // suggesting safety net in onTextChanged leaves those changes alone.
            property bool internalSet: false
            // The text as last seen, to turn any other change made while
            // suggesting (an input method's commit, a drop, a word deleted with
            // Ctrl+Backspace) into a suggestion.
            property string suggestShadow: root.md

            // Paste: images on the clipboard go in as images (saved like Insert ›
            // Image); text pastes as usual, or as a suggestion while suggesting.
            // Ctrl+V, Edit › Paste and the global menu all come here.
            function smartPaste(): void {
                if (EditorActions.viewing) {
                    return;
                }
                if (NavigationController.noteFullPath.toString().length > 0) {
                    const images = NoteMetadata.pastedImages(NavigationController.noteFullPath, NavigationController.notebookPath);
                    if (images.length > 0 && textEdit.hasMarkers && !EditorActions.suggesting) {
                        const at0 = textEdit.selectionStart;
                        const pre = at0 > 0 && !/\s/.test(textEdit.text.charAt(at0 - 1)) ? " " : "";
                        directReplace(at0, textEdit.selectionEnd, pre + images, false);
                        flushTimer();
                        return;
                    }
                    if (images.length > 0) {
                        if (textEdit.selectedText.length > 0) {
                            textEdit.remove(textEdit.selectionStart, textEdit.selectionEnd);
                        }
                        const at = textEdit.cursorPosition;
                        const before = at > 0 && !/\s/.test(textEdit.text.charAt(at - 1)) ? " " : "";
                        textEdit.insert(at, before + images);
                        textEdit.suggestShadow = textEdit.text;
                        flushTimer();
                        return;
                    }
                }
                // A copied link to a block, as it is from here.
                const link = EditorActions.pastedLink(ReviewHelper.clipboardText());
                if (EditorActions.suggesting) {
                    const t = link || ReviewHelper.clipboardText();
                    if (t.length > 0) suggestReplace(textEdit.selectionStart, textEdit.selectionEnd, t, false);
                    return;
                }
                if (link) {
                    if (textEdit.hasMarkers) {
                        directReplace(textEdit.selectionStart, textEdit.selectionEnd, link, false);
                    } else {
                        textEdit.remove(textEdit.selectionStart, textEdit.selectionEnd);
                        textEdit.insert(textEdit.cursorPosition, link);
                    }
                    flushTimer();
                    return;
                }
                // Blocks copied from a note go in as blocks, not as their Markdown.
                const blocks = ReviewHelper.clipboardText();
                if (CommandManager.isCopiedBlocks(blocks)) {
                    const a = textEdit.selectionStart;
                    const b = textEdit.selectionEnd;
                    flushTimer();
                    if (CommandManager.pasteBlocks(root.block, textEdit.text.slice(0, a), textEdit.text.slice(b), blocks)) {
                        return;
                    }
                }
                if (textEdit.hasMarkers) {
                    const c = ReviewHelper.clipboardText();
                    if (c.length > 0) directReplace(textEdit.selectionStart, textEdit.selectionEnd, c, false);
                    return;
                }
                textEdit.paste();
            }
            /// Ctrl+J: makes one line of the lines of the text, or of those selected. One step to undo.
            function joinLines(): void {
                const selected = textEdit.selectionStart !== textEdit.selectionEnd;
                const r = CommandManager.joinedLines(textEdit.text, selected ? textEdit.selectionStart : textEdit.cursorPosition, selected ? textEdit.selectionEnd : textEdit.cursorPosition);
                setOnPurpose(r);
            }
            /// Another case for what is selected, or for the word at the caret (BlockView.changeCase).
            function changeCase(how: int): void {
                setOnPurpose(CommandManager.changedCase(textEdit.text, textEdit.selectionStart, textEdit.selectionEnd, how, true));
            }
            /// Colours what is selected, or the word at the caret (BlockView.colorText).
            function colorText(look: var): void {
                setOnPurpose(ColorHelper.paint(textEdit.text, textEdit.selectionStart, textEdit.selectionEnd, ColorHelper.choose(look, lookNow())));
            }
            function lookNow(): var {
                return ColorHelper.lookOf(textEdit.text, textEdit.selectionStart, textEdit.selectionEnd);
            }
            /// Changes all of the text to @p r.text, with @p r.from to @p r.to selected. One step to undo.
            function setOnPurpose(r: var): void {
                if (r.text === textEdit.text) {
                    return;
                }
                flushTimer();
                noteCaret();
                textEdit.internalSet = true;
                textEdit.text = r.text;
                textEdit.internalSet = false;
                textEdit.select(r.from, r.to);
                flushTimer();
            }
            // Cut: a suggested deletion while suggesting.
            function smartCut(): void {
                if (EditorActions.viewing) {
                    textEdit.copy();
                    return;
                }
                if (EditorActions.suggesting) {
                    if (textEdit.selectionStart !== textEdit.selectionEnd) {
                        textEdit.copy();
                        suggestReplace(textEdit.selectionStart, textEdit.selectionEnd, "", false);
                    }
                    return;
                }
                if (textEdit.hasMarkers) {
                    if (textEdit.selectionStart !== textEdit.selectionEnd) {
                        ReviewHelper.copyToClipboard(textEdit.text, textEdit.selectionStart, textEdit.selectionEnd);
                        directReplace(textEdit.selectionStart, textEdit.selectionEnd, "", false);
                    }
                    return;
                }
                textEdit.cut();
            }
            // Ctrl+Backspace / Ctrl+Delete: the word before / after the cursor.
            function wordBefore(pos: int): int {
                const m = /\S*\s*$/.exec(textEdit.text.slice(0, pos));
                return Math.max(0, pos - Math.max(1, m ? m[0].length : 1));
            }
            function wordAfter(pos: int): int {
                const m = /^\s*\S*/.exec(textEdit.text.slice(pos));
                return Math.min(textEdit.length, pos + Math.max(1, m ? m[0].length : 1));
            }

            // The keys suggesting mode takes over; true when handled.
            function handleSuggesting(event): bool {
                if (!EditorActions.suggesting) {
                    return false;
                }
                const ctrl = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
                const sel = textEdit.selectionStart !== textEdit.selectionEnd;
                const a = textEdit.selectionStart;
                const b = textEdit.selectionEnd;
                const pos = textEdit.cursorPosition;
                if (event.key === Qt.Key_Backspace) {
                    if (sel) suggestReplace(a, b, "", false);
                    else if (pos > 0) suggestReplace(ctrl ? wordBefore(pos) : pos - 1, pos, "", false);
                    return true; // never merges blocks while suggesting
                }
                if (event.key === Qt.Key_Delete) {
                    if (sel) suggestReplace(a, b, "", true);
                    else if (pos < textEdit.length) suggestReplace(pos, ctrl ? wordAfter(pos) : pos + 1, "", true);
                    return true;
                }
                if (event.matches(StandardKey.Cut)) {
                    smartCut();
                    return true;
                }
                if (!ctrl && !(event.modifiers & Qt.AltModifier) && event.text.length > 0 && event.text.charCodeAt(0) >= 32 && event.text.charCodeAt(0) !== 127) {
                    suggestReplace(a, b, event.text, false);
                    return true;
                }
                return false;
            }

            property string lastSavedText: root.md
            property int lastSavedCursorPos: 0
            property bool lastSavedTextParsed: true

            Timer {
                id: editTimer
                interval: 500
                repeat: false
                onTriggered: {
                    if (textEdit.lastSavedText !== textEdit.text && !textEdit.gone()) {
                        CommandManager.editText(root.block, textEdit.lastSavedText, textEdit.text, textEdit.lastSavedCursorPos, textEdit.cursorPosition);
                        textEdit.lastSavedText = textEdit.text;
                        textEdit.lastSavedCursorPos = textEdit.cursorPosition;
                        textEdit.lastSavedTextParsed = false
                    }
                }
            }

            /// Whether the block has left the note (merged, split, replaced by a sync):
            /// this field goes too, and what still happens in it is no edit.
            function gone(): bool {
                return !root.block || !CommandManager.isInNote(root.block);
            }
            /// Before a key that may edit: where undoing the edit puts the caret.
            function noteCaret(): void {
                if (!editTimer.running) {
                    textEdit.lastSavedCursorPos = textEdit.cursorPosition;
                }
            }
            /// How much of the text is a heading's "## ".
            function markLength(): int {
                return /^#{1,6} +/.exec(textEdit.text)?.[0].length ?? 0;
            }
            /// Removes what is selected, as the mode and the block's review markers want.
            function removeSelection(): void {
                const a = textEdit.selectionStart;
                const b = textEdit.selectionEnd;
                if (EditorActions.suggesting) {
                    textEdit.suggestReplace(a, b, "", false);
                } else if (textEdit.hasMarkers) {
                    textEdit.directReplace(a, b, "", false);
                } else {
                    textEdit.remove(a, b);
                }
            }

            function flushTimer() {
                if (editTimer.running) {
                    editTimer.stop();
                    editTimer.triggered();
                }
            }

            property bool made: false // (its first text is no edit)
            Component.onCompleted: {
                made = true;
                textEdit.readMark();
            }
            onTextChanged: {
                textEdit.readMark();
                if (!textEdit.made) {
                    return;
                }
                // Suggesting: a change that did not go through suggestReplace (an
                // input method's commit, a drop, a menu action) becomes a suggestion.
                if (EditorActions.suggesting && root.editing && !textEdit.internalSet && textEdit.text !== textEdit.suggestShadow) {
                    const was = textEdit.suggestShadow;
                    const now = textEdit.text;
                    let pre = 0;
                    while (pre < was.length && pre < now.length && was[pre] === now[pre]) ++pre;
                    let suf = 0;
                    while (suf < was.length - pre && suf < now.length - pre && was[was.length - 1 - suf] === now[now.length - 1 - suf]) ++suf;
                    textEdit.internalSet = true;
                    textEdit.text = was;
                    textEdit.internalSet = false;
                    textEdit.cursorPosition = pre;
                    textEdit.suggestReplace(pre, was.length - suf, now.slice(pre, now.length - suf), false);
                    return;
                }
                if (!EditorActions.suggesting || textEdit.internalSet) {
                    textEdit.suggestShadow = textEdit.text;
                }
                if (root.editing && textEdit.text !== textEdit.lastSavedText) {
                    editTimer.restart();
                }
            }

            // Comments and suggested edits act on the last selection (or cursor)
            // in the block being edited: remember it as offsets into the note.
            Timer {
                id: reviewSelectionTimer
                interval: 150
                onTriggered: textEdit.reportReviewSelection()
            }
            function reportReviewSelection(): void {
                reviewSelectionTimer.stop();
                if (root.editing && root.model && root.block) {
                    root.model.holdReviewSelection(root.block, textEdit.text, textEdit.selectionStart, textEdit.selectionEnd);
                }
            }
            onSelectionStartChanged: textEdit.caretMoved()
            onSelectionEndChanged: textEdit.caretMoved()
            onCursorPositionChanged: {
                // Later: while typing, the caret moves before the text property follows.
                if (textEdit.hasMarkers && !textEdit.caretSnapping) {
                    Qt.callLater(textEdit.snapCaret);
                } else {
                    textEdit.lastCaret = textEdit.cursorPosition;
                }
                textEdit.caretMoved();
            }
            onPressed: EditorActions.caretX = -1
            function caretMoved(): void {
                if (!root.editing) {
                    return;
                }
                if (textEdit.activeFocus && root.model?.focusedBlock() === root.block) {
                    root.model.setFocusedBlock(root.block, textEdit.cursorPosition); // (the toolbar's actions keep the caret)
                }
                reviewSelectionTimer.restart();
                if (textEdit.activeFocus) {
                    EditorActions.clipboardTarget = { block: root.block, start: textEdit.selectionStart, end: textEdit.selectionEnd };
                }
            }
            // Edit › Cut/Copy/Paste chosen while this block was being edited (see EditorActions.clipboardTarget).
            function runPendingClipboard(): void {
                const t = EditorActions.clipboardTarget;
                const what = EditorActions.pendingClipboard;
                if (!what || !t || t.block !== root.block) {
                    return;
                }
                EditorActions.pendingClipboard = "";
                textEdit.select(Math.min(t.start, textEdit.length), Math.min(t.end, textEdit.length));
                if (what === "spell") {
                    textEdit.replaceRange(Math.min(t.start, textEdit.length), Math.min(t.end, textEdit.length), EditorActions.pendingSpelling);
                    return;
                }
                if (what === "run") {
                    const run = EditorActions.pendingRun;
                    EditorActions.pendingRun = null;
                    if (run) Qt.callLater(run); // (once the whole window knows where the focus is)
                    return;
                }
                if (what === "paste") textEdit.smartPaste();
                else if (what === "cut") textEdit.smartCut();
                else textEdit.copy();
            }

            Keys.onShortcutOverride: (event) => {
                if (event.key === Qt.Key_Escape) {
                    event.accepted = true;
                }
            }

            // Viewing mode: the keys that would change the note do nothing.
            function viewingBlocks(event): bool {
                if (!EditorActions.viewing) {
                    return false;
                }
                const ctrl = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0;
                if ([Qt.Key_Return, Qt.Key_Enter, Qt.Key_Backspace, Qt.Key_Delete, Qt.Key_Tab, Qt.Key_Backtab].includes(event.key)) {
                    return true;
                }
                if (event.matches(StandardKey.Paste) || event.matches(StandardKey.Cut) || event.matches(StandardKey.Undo) || event.matches(StandardKey.Redo)) {
                    return true;
                }
                return !ctrl && !(event.modifiers & Qt.AltModifier) && event.text.length > 0 && event.text.charCodeAt(0) >= 32;
            }

            Keys.onReturnPressed: event => {
                if (textEdit.gone()) {
                    event.accepted = true;
                    return;
                }
                EditorActions.caretX = -1;
                textEdit.noteCaret();
                // Ctrl+Enter: folds the toggle around, or opens it.
                if ((event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) && CommandManager.toggleFold(root.block)) {
                    event.accepted = true;
                    return;
                }
                if (EditorActions.handleKeyEvent(event)) {
                    return;
                }
                if (textEdit.viewingBlocks(event)) {
                    event.accepted = true;
                    return;
                }

                // Inside a formula over several lines: a new line of it.
                if ((textEdit.text.slice(0, textEdit.selectionStart).match(/\$\$/g) ?? []).length % 2 === 1) {
                    if (textEdit.selectedText.length > 0) {
                        textEdit.remove(textEdit.selectionStart, textEdit.selectionEnd);
                    }
                    textEdit.insert(textEdit.cursorPosition, "\n");
                    event.accepted = true;
                    return;
                }

                // A line break never splits a review marker (markers are one line,
                // docs/review.md): one it falls inside is closed before it and
                // reopened after it, or the break moves just outside it.
                if ((event.modifiers & Qt.ShiftModifier) && CommandManager.calloutOfTitle(root.block) === null) {
                    // Two spaces before it: a line break alone is none in Markdown (the lines
                    // are shown as one). A heading is one line.
                    const lineBreak = root.isHeading() ? "\n" : "  \n";
                    if (textEdit.hasMarkers && !EditorActions.suggesting) {
                        textEdit.directReplace(textEdit.selectionStart, textEdit.selectionEnd, lineBreak, false);
                        event.accepted = true;
                        return;
                    }
                    if (EditorActions.suggesting) {
                        textEdit.suggestReplace(textEdit.selectionStart, textEdit.selectionEnd, "\n", false);
                        event.accepted = true;
                        return;
                    }
                    const soft = ReviewHelper.lineBreakAt(textEdit.text, textEdit.cursorPosition);
                    if (textEdit.selectedText.length > 0 || (soft.text === textEdit.text && soft.at === textEdit.cursorPosition)) {
                        if (textEdit.selectedText.length > 0) {
                            textEdit.remove(textEdit.selectionStart, textEdit.selectionEnd);
                        }
                        textEdit.insert(textEdit.cursorPosition, lineBreak);
                        event.accepted = true;
                        return;
                    }
                    textEdit.text = soft.text.slice(0, soft.at) + lineBreak + soft.text.slice(soft.at);
                    textEdit.cursorPosition = soft.at + lineBreak.length;
                    event.accepted = true;
                    return;
                }

                // Enter over a selection: it goes first (one undo step with the split).
                const over = textEdit.selectionStart !== textEdit.selectionEnd;
                if (over) {
                    CommandManager.beginMacro("Split");
                    textEdit.removeSelection();
                }
                flushTimer();
                const br = ReviewHelper.lineBreakAt(textEdit.text, textEdit.cursorPosition);
                const blockText = br.text;
                const cursorPos = br.at;

                if (CommandManager.calloutOfTitle(root.block) !== null) {
                    // The title of a callout or toggle is one line: on to its content.
                    textEdit.lastSavedTextParsed = true;
                    CommandManager.splitCalloutTitle(root.block, blockText, cursorPos);
                } else if (root.block.parent.type === MDOptions.ElementType.ListItem) {
                    if (textEdit.text == "" && !over) {
                        if (!CommandManager.deIndentListItem(root.block, cursorPos)) {
                            CommandManager.convertToParagraph(root.block, cursorPos);
                        }
                    } else {
                        textEdit.lastSavedTextParsed = true;
                        CommandManager.splitListItem(root.block, blockText, cursorPos);
                    }
                } else if (root.block.parent.type === MDOptions.ElementType.Blockquote) {
                    if (textEdit.text !== "" || over || !CommandManager.moveOutsideBlockquote(root.block, cursorPos)) {
                        textEdit.lastSavedTextParsed = true;
                        CommandManager.splitBlock(root.block, blockText, cursorPos);
                    }
                } else {
                    textEdit.lastSavedTextParsed = true;
                    CommandManager.splitBlock(root.block, blockText, cursorPos);
                }

                if (over) {
                    CommandManager.endMacro();
                }
                root.editing = false;
                event.accepted = true
            }

            Keys.onPressed: (event) => {
                if (textEdit.gone() && !(event.modifiers & Qt.ControlModifier)) {
                    event.accepted = true;
                    return;
                }
                EditorActions.noteKey(event);
                if (EditorActions.handleKeyEvent(event)) {
                    return;
                }
                textEdit.noteCaret();
                const selected = textEdit.selectionStart !== textEdit.selectionEnd;

                if (textEdit.viewingBlocks(event)) {
                    event.accepted = true;
                    return;
                }

                if (event.key === Qt.Key_Escape) {
                    model.clearFocus();
                    model.clearSelection();
                    textEdit.focus = false;
                    event.accepted = true;
                    return;
                }

                // A line, table … that Backspace or Delete selected next to the text: either of them takes it out, and
                // it can be copied and cut.
                const cuts = event.matches(StandardKey.Cut);
                if (!selected && model.hasSelection && (cuts || event.matches(StandardKey.Copy))) {
                    EditorActions.copyAction.trigger();
                    if (!cuts || EditorActions.suggesting) {
                        event.accepted = true;
                        return;
                    }
                }
                if ((cuts || event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete) && !selected && model.hasSelection && !EditorActions.suggesting) {
                    const at = textEdit.cursorPosition;
                    CommandManager.removeBlocks(model.selectedBlocks());
                    model.requestFocus(root.block, at);
                    event.accepted = true;
                    return;
                }

                // Ctrl+V: images as images, text as text (or a suggestion); see smartPaste.
                if (event.matches(StandardKey.Paste)) {
                    textEdit.smartPaste();
                    event.accepted = true;
                    return;
                }

                // Hidden review marker syntax: the caret steps over it, copying keeps markers whole.
                if (textEdit.handleHiddenSyntax(event)) {
                    event.accepted = true;
                    return;
                }

                // Editing a block with markers: edits never cut their syntax.
                if (textEdit.handleDirect(event)) {
                    event.accepted = true;
                    return;
                }

                // Suggesting mode: text edits become suggestions (images pasted above are inserted as usual).
                if (textEdit.handleSuggesting(event)) {
                    event.accepted = true;
                    return;
                }

                if (event.matches(StandardKey.SelectAll)) {
                    // (A heading's text first, without its "## ": typing over that keeps the heading.)
                    const mark = textEdit.markLength();
                    if (textEdit.length <= mark || textEdit.selectionEnd - textEdit.selectionStart >= textEdit.length - mark) {
                        event.accepted = true;
                        EditorActions.viewOf(root)?.selectAllBlocks(root.isTitle); // from the title itself, all of it
                        return;
                    }
                    textEdit.select(mark, textEdit.length);
                    event.accepted = true;
                    return;
                }

                // Home in a heading: before its text, then before its "## ".
                if (event.matches(StandardKey.MoveToStartOfLine) || event.matches(StandardKey.SelectStartOfLine)) {
                    const mark = textEdit.markLength();
                    if (mark > 0 && textEdit.cursorPosition > mark && EditorActions.onFirstLine(textEdit)) {
                        if (event.modifiers & Qt.ShiftModifier) {
                            textEdit.moveCursorSelection(mark, TextEdit.SelectCharacters);
                        } else {
                            textEdit.cursorPosition = mark;
                        }
                        event.accepted = true;
                        return;
                    }
                }

                if (event.key === Qt.Key_Space && !selected) {
                    if (CommandManager.autoTransform(root.block, textEdit.text, textEdit.cursorPosition, index)) {
                        textEdit.internalSet = true;
                        textEdit.text = root.md;
                        textEdit.internalSet = false;
                        event.accepted = true;
                        flushTimer();
                        return;
                    }
                }

                if (event.key === Qt.Key_Z && (event.modifiers & Qt.ControlModifier)) {
                    flushTimer();
                    textEdit.lastSavedTextParsed = true;
                    if (event.modifiers & Qt.ShiftModifier) {
                        CommandManager.redo();
                    } else {
                        CommandManager.undo();
                    }
                    event.accepted = true;
                    return;
                }

                // Backspace at the start: a heading becomes text; text leaves its list or quote, or joins the block above.
                // (With something selected it only deletes that, wherever the caret is.)
                if (event.key === Qt.Key_Backspace && !selected) {
                    const mark = textEdit.markLength();
                    if (textEdit.cursorPosition === 0 || (mark > 0 && textEdit.cursorPosition === mark)) {
                        event.accepted = true;
                        if (mark > 0 && !CommandManager.isEmptyAbove(root.block)) {
                            textEdit.remove(0, mark);
                            flushTimer(); // (as text right away)
                            return;
                        }
                        flushTimer();
                        // (An item of a list in a list goes out one level first.)
                        const nested = root.block.parent.type === MDOptions.ElementType.ListItem && root.index === 0 && CommandManager.canDeIndentListItem(root.block);
                        if (nested) {
                            CommandManager.deIndentListItem(root.block, 0);
                        } else if (!CommandManager.convertToParagraph(root.block, 0)) {
                            CommandManager.mergeWithPreviousBlock(root.block, textEdit.text);
                        }
                        return;
                    }
                }

                // Delete at the end pulls the next block's text up (a list item: its sub-items too).
                if (event.key === Qt.Key_Delete && !(event.modifiers & Qt.ControlModifier) && textEdit.selectedText.length === 0
                        && textEdit.cursorPosition === textEdit.length) {
                    flushTimer();
                    if (CommandManager.mergeWithNextBlock(root.block, textEdit.text)) {
                        event.accepted = true;
                        return;
                    }
                }

                // Shift+arrows past the block's first/last line or its start/end
                // (and Shift+PageUp/PageDown, Ctrl+Shift+Home/End) select whole
                // blocks from this one on (BlockView.extendBlockSelection).
                if ((event.modifiers & Qt.ShiftModifier) && !(event.modifiers & Qt.AltModifier) && textEdit.extendAcrossBlocks(event)) {
                    event.accepted = true;
                    return;
                }

                if (event.key === Qt.Key_Backtab) {
                    if (root.block.parent.type === MDOptions.ElementType.ListItem) {
                        flushTimer();
                        CommandManager.deIndentListItem(root.block, textEdit.cursorPosition)
                    }
                    event.accepted = true; // (never away from the text)
                    return;
                }

                if (event.key === Qt.Key_Tab) {
                    if (root.block.parent.type === MDOptions.ElementType.ListItem) {
                        flushTimer();
                        CommandManager.indentListItem(root.block, textEdit.cursorPosition)
                        event.accepted = true
                        return;
                    }
                    // Elsewhere no text gives way to a tab, and none begins with one (it would be code in Markdown).
                    if (selected || textEdit.text.slice(textEdit.markLength(), textEdit.cursorPosition).trim().length === 0) {
                        event.accepted = true;
                        return;
                    }
                }

                // Left at the very start goes to the end of the previous block, Right at the end to the start of the next.
                if (!(event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier)) && textEdit.selectedText.length === 0) {
                    const p = textEdit.cursorPosition;
                    if (event.key === Qt.Key_Left && (p === 0 || (textEdit.hasMarkers && !ReviewHelper.hasVisible(textEdit.text, 0, p)))) {
                        flushTimer();
                        CommandManager.moveToPreviousBlock(root.block, "", 1000000);
                        event.accepted = true;
                        return;
                    }
                    if (event.key === Qt.Key_Right && (p === textEdit.length || (textEdit.hasMarkers && !ReviewHelper.hasVisible(textEdit.text, p, textEdit.length)))) {
                        flushTimer();
                        CommandManager.moveToNextBlock(root.block, "", 0);
                        event.accepted = true;
                        return;
                    }
                }

                // Up from the first line as shown, Down from the last one.
                if ((event.key === Qt.Key_Up || event.key === Qt.Key_Down) && !(event.modifiers & (Qt.ShiftModifier | Qt.AltModifier))) {
                    const up = event.key === Qt.Key_Up;
                    if (up ? EditorActions.onFirstLine(textEdit) : EditorActions.onLastLine(textEdit)) {
                        flushTimer();
                        EditorActions.leaveLine(root.block, textEdit, up);
                        event.accepted = true;
                    }
                }
            }

            /// The focus went to nothing in particular (the window lost it, or an item around took it): back here.
            function regainFocus(): void {
                // (Another window has it: it comes back with this one.)
                if (typeof root === "undefined" || !root) {
                    return; // (this field is going)
                }
                if (root.editing && !textEdit.gone() && textEdit.Window.active && !textEdit.activeFocus && root.model?.focusedBlock() === root.block) {
                    textEdit.forceActiveFocus();
                }
            }

            onActiveFocusChanged: {
                if (!activeFocus) {
                    if (model.focusedBlock() === root.block) {
                        let activeItem = textEdit.Window.activeFocusItem;
                        let isFallback = !activeItem;
                        let p = root.parent;
                        while (p && !isFallback) {
                            if (activeItem === p) isFallback = true;
                            p = p.parent;
                        }

                        if (!isFallback) {
                            model.setFocusedBlock(null, -1);
                        } else {
                            // (A function of the field: not called when it is gone by then.)
                            Qt.callLater(textEdit.regainFocus);
                            return;
                        }
                    }

                    root.editing = false;
                
                    flushTimer();
                
                    // (Typed here, or in a field this block had before; never after an undo, which could not be redone then.)
                    if (!textEdit.gone() && root.block.hasUnparsedMarkdown() && !CommandManager.canRedo) {
                        CommandManager.parseBlock(root.block, textEdit.text);
                        lastSavedTextParsed = true;
                    }
                } else {
                    // No longer bound: a text set from outside keeps the caret (root.onMdChanged).
                    textEdit.internalSet = true;
                    textEdit.text = textEdit.text;
                    textEdit.internalSet = false;
                    textEdit.lastSavedCursorPos = textEdit.cursorPosition;
                    model.setFocusedBlock(root.block, textEdit.cursorPosition);
                    if (EditorActions.pendingClipboard) {
                        Qt.callLater(textEdit.runPendingClipboard);
                    }
                }
            }
        }
    }

    // Find in the note: the current match, selected where it shows (the
    // rendered text, or the Markdown while the block is being edited).
    function showSearchMatch(): void {
        const m = root.model ? root.model.searchMatch : null;
        if (!m || !m.term || m.row >= 0 || root.model.searchMatchedBlock !== root.block) {
            textView.deselect();
            return;
        }
        if (root.editing) {
            field.select(Math.min(m.mdStart, field.length), Math.min(m.mdEnd, field.length));
            return;
        }
        const plain = textView.getText(0, textView.length).replace(/\u2028|\u2029|\n/g, " ").toLowerCase();
        const term = m.term.toLowerCase();
        let at = -1;
        let from = 0;
        for (let k = 0; k <= m.occurrence; ++k) {
            at = plain.indexOf(term, from);
            if (at < 0) {
                break;
            }
            from = at + term.length;
        }
        if (at < 0) {
            at = plain.indexOf(term); // the rendering differs: the first one
        }
        if (at >= 0) {
            textView.select(at, at + term.length);
        } else {
            textView.deselect();
        }
    }

    Connections {
        target: model

        function onSearchMatchedBlockChanged() {
            root.showSearchMatch();
        }

        function onEditsFlushRequested() {
            if (root.editing) {
                field.flushTimer();
            }
        }

        function onReviewSelectionFlushRequested() {
            if (root.editing && field.activeFocus) {
                field.reportReviewSelection();
            }
        }

        function onFocusRequested(requestedBlock, cursorPosition) {
            // (Not behind the unlock form: the empty note there took what was typed.)
            if (requestedBlock === root.block && root.visible) {
                root.editing = true;

                if (cursorPosition >= 0) {
                    field.cursorPosition = Math.min(cursorPosition, field.length);
                }
                EditorActions.arrive(field);

                field.forceActiveFocus();
            }
        }
    }

    Component.onCompleted: {
        Qt.callLater(() => {
            if (typeof root === "undefined") {
                return; // (the block went meanwhile)
            }
            if (root && root.visible && root.block && root.block === model.focusedBlock()) {
                root.editing = true;
                if (!field) {
                    return; // (this block is going: its note was left meanwhile)
                }

                field.cursorPosition = model.focusedBlockCursorPos();

                field.forceActiveFocus();
            }
            if (root && root.block && root.model && root.model.searchMatchedBlock === root.block) {
                root.showSearchMatch();
            }
        })
    }
}
