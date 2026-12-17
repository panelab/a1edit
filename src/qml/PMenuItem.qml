import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A menu row. Give it `command` to take label, shortcut and enabled state
// from the command registry, or plain `text` and onTriggered.
MenuItem {
    id: item
    property string command
    // A dot instead of a check, for the one-of-many rows (the open sequence
    // in a mixer's menu, a radio group).
    property bool bullet: false
    // An icon before the label (tool menus, as Premiere's flyouts show).
    property string iconName
    // Looked up once the menu first opens, not for every row of every
    // menu while the window is built.
    property string shortcut: command && (!menu || menu.measured !== false) ? keymapText : ""
    readonly property string keymapText: { if (!keymap) return ""; keymap.revision; return command ? keymap.shortcutText(command) : "" }
    // A submenu row follows its menu's title, which may arrive after the row exists.
    text: command ? Ui.commandLabel(command) : subMenu ? subMenu.title : ""
    // Evaluated only while the menu shows: each closed menu's rows otherwise
    // re-ran their command checks on every seek and edit.
    enabled: command && (!menu || menu.visible) ? Ui.commandEnabled(command) : true
    onTriggered: if (command) Ui.run(command)
    // Right-click a command's row to give it a shortcut: the Keyboard
    // Shortcuts editor opens on it. Ignore release of the opening right-click (#92).
    TapHandler {
        enabled: item.command !== ""
        acceptedButtons: Qt.RightButton
        onTapped: {
            if (item.menu && item.menu.openedAt && (Date.now() - item.menu.openedAt) < 200)
                return
            if (item.menu)
                item.menu.dismiss()
            Ui.bindCommandRequested(item.command)
        }
    }
    implicitHeight: Style.menuRow
    // Laid out from the row's own edges: the Basic style's 6 px paddings
    // squeezed the label into a 10 px band, pinning it 3 px low in the row
    // and adding to the left gutter.
    padding: 0
    // The same inset from the highlight's edge on both sides: label at the
    // left, shortcut or submenu arrow at the right. The check column is
    // there only when a row of the menu can show a check or an icon, and
    // the arrow's column on every row once one row has a submenu, so a
    // long label never runs under it (as macOS lays out its menus).
    readonly property real edge: Style.menuLabelInset
    readonly property real trail: Style.menuTrailInset
    readonly property bool checkColumn: menu && menu.hasChecks !== undefined ? menu.hasChecks : checkable && checked
    readonly property bool arrowColumn: menu && menu.hasSubmenus !== undefined ? menu.hasSubmenus : subMenu !== null
    readonly property real labelX: checkColumn ? 28 : edge
    // The row layout's own width (its two texts and the gap between them),
    // added up here: the layout updates its implicit width only when it is
    // polished, just before a frame, so a closed menu's rows read stale
    // widths when it opens and the menu measured them again for each one.
    // Each text rounded up to whole pixels, as the layout sizes them.
    implicitWidth: Math.ceil(labelText.implicitWidth) + (shortcutText.text !== "" ? rowSpacing + Math.ceil(shortcutText.implicitWidth) : 0)
                   + (arrowColumn && !shortcut ? 18 : 0) + trail
    readonly property real rowSpacing: 24
    // The menu measures its rows again while it's open.
    function remeasure() { if (menu && menu.opened && menu.rowChanged) menu.rowChanged(item) }
    onImplicitWidthChanged: remeasure()
    onVisibleChanged: remeasure()
    onCheckedChanged: remeasure()
    onIconNameChanged: remeasure()
    // The font comes from the PMenu (Style.font at Style.body); setting it
    // again on every row relaid each row's texts at creation.
    arrow: Icon {
        // Its glyph sits 4 px inside the icon, so its tip is `trail` from
        // the highlight's right.
        x: item.width - width - item.trail + 4
        anchors.verticalCenter: parent.verticalCenter
        visible: item.subMenu
        name: "chevronRight"
        size: 12
        color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.menuSecondary
    }
    indicator: Icon {
        x: 9
        anchors.verticalCenter: parent.verticalCenter
        visible: item.checkable && item.checked
        name: item.bullet ? "dot" : "check"
        size: item.bullet ? 16 : 13
        color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.strong
    }
    Icon {
        visible: item.iconName !== ""
        x: item.labelX
        anchors.verticalCenter: parent.verticalCenter
        name: item.iconName
        size: 15
        color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.text
    }
    contentItem: RowLayout {
        spacing: item.rowSpacing
        Text {
            id: labelText
            Layout.fillWidth: true
            leftPadding: item.labelX + (item.iconName !== "" ? 22 : 0)
            text: item.text
            font: item.font
            color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.strong
            elide: Text.ElideRight
            renderType: Text.NativeRendering
        }
        // Only rows with a shortcut give it room, so a narrow menu keeps
        // its labels whole.
        Text {
            id: shortcutText
            visible: text !== ""
            rightPadding: item.trail + (item.arrowColumn ? 18 : 0)
            text: item.shortcut
            font: item.font
            color: !item.enabled ? Style.menuDisabled : item.highlighted ? Qt.rgba(1, 1, 1, 0.85) : Style.menuSecondary
            renderType: Text.NativeRendering
        }
    }
    background: Rectangle {
        color: item.highlighted && item.enabled ? Style.accent : "transparent"
        radius: Style.menuRowRadius
    }
}
