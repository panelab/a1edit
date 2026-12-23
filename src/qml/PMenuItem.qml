import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Templates as T

// A menu row. Give it `command` to take label, shortcut and enabled state
// from the command registry, or plain `text` and onTriggered.
// On the template itself: the style's MenuItem added its own sizes, icon
// and paddings (all set again here) to each of the window's ~1600 rows.
T.MenuItem {
    id: menuEntry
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
    implicitWidth: visuals.implicitWidth + (arrowColumn && !shortcut ? 18 : 0) + trail
    readonly property real rowSpacing: 24
    // The menu's window for the icons, when the menu knows it.
    readonly property var hostWindow: menu && menu.hostWindow !== undefined ? menu.hostWindow : undefined
    // The menu measures its rows again while it's open.
    function remeasure() { if (menu && menu.opened && menu.rowChanged) menu.rowChanged(menuEntry) }
    onImplicitWidthChanged: remeasure()
    onVisibleChanged: remeasure()
    onCheckedChanged: remeasure()
    onIconNameChanged: remeasure()
    // Search and shortcuts can inspect a closed menu without constructing
    // its icons and text layouts. PMenu sets measured before the first
    // opening, then keeps the same visuals for subsequent openings.
    arrow: null
    indicator: null
    contentItem: Loader {
        id: visuals
        active: menuEntry.menu ? menuEntry.menu.measured !== false : menuEntry.visible && menuEntry.Window.window !== null
        sourceComponent: Item {
            // RowLayout updates its width at polish time, after menu measurement.
            implicitWidth: Math.ceil(labelText.implicitWidth) + (shortcutText.text !== ""
                           ? menuEntry.rowSpacing + Math.ceil(shortcutText.implicitWidth) : 0)
            // Right-click a command's row to give it a shortcut: the Keyboard
            // Shortcuts editor opens on it. Ignore release of the opening
            // right-click (#92). Made with the row's visuals, which fill it.
            TapHandler {
                enabled: menuEntry.command !== ""
                acceptedButtons: Qt.RightButton
                onTapped: {
                    if (menuEntry.menu && menuEntry.menu.openedAt && (Date.now() - menuEntry.menu.openedAt) < 200)
                        return
                    if (menuEntry.menu)
                        menuEntry.menu.dismiss()
                    Ui.bindCommandRequested(menuEntry.command)
                }
            }
            Icon {
                hostWindow: menuEntry.hostWindow
                // Its glyph sits 4 px inside the icon, so its tip is `trail` from
                // the highlight's right.
                x: menuEntry.width - width - menuEntry.trail + 4
                anchors.verticalCenter: parent.verticalCenter
                visible: menuEntry.subMenu
                name: "chevronRight"
                size: 12
                color: !menuEntry.enabled ? Style.menuDisabled : menuEntry.highlighted ? Style.accentText : Style.menuSecondary
            }
            Icon {
                hostWindow: menuEntry.hostWindow
                x: 9
                anchors.verticalCenter: parent.verticalCenter
                visible: menuEntry.checkable && menuEntry.checked
                name: menuEntry.bullet ? "dot" : "check"
                size: menuEntry.bullet ? 16 : 13
                color: !menuEntry.enabled ? Style.menuDisabled : menuEntry.highlighted ? Style.accentText : Style.strong
            }
            Icon {
                hostWindow: menuEntry.hostWindow
                visible: menuEntry.iconName !== ""
                x: menuEntry.labelX
                anchors.verticalCenter: parent.verticalCenter
                name: menuEntry.iconName
                size: 15
                color: !menuEntry.enabled ? Style.menuDisabled : menuEntry.highlighted ? Style.accentText : Style.text
            }
            RowLayout {
                anchors.fill: parent
                spacing: menuEntry.rowSpacing
                Text {
                    id: labelText
                    Layout.fillWidth: true
                    leftPadding: menuEntry.labelX + (menuEntry.iconName !== "" ? 22 : 0)
                    text: menuEntry.text
                    font: menuEntry.font
                    color: !menuEntry.enabled ? Style.menuDisabled : menuEntry.highlighted ? Style.accentText : Style.strong
                    elide: Text.ElideRight
                    renderType: Text.NativeRendering
                }
                // Only rows with a shortcut give it room, so a narrow menu keeps
                // its labels whole.
                Text {
                    id: shortcutText
                    visible: text !== ""
                    rightPadding: menuEntry.trail + (menuEntry.arrowColumn ? 18 : 0)
                    text: menuEntry.shortcut
                    font: menuEntry.font
                    color: !menuEntry.enabled ? Style.menuDisabled : menuEntry.highlighted ? Qt.alpha(Style.accentText, 0.85) : Style.menuSecondary
                    renderType: Text.NativeRendering
                }
            }
        }
    }
    background: Rectangle {
        color: menuEntry.highlighted && menuEntry.enabled ? Style.accent : "transparent"
        radius: Style.menuRowRadius
    }
}
