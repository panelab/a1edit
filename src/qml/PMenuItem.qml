import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
MenuItem {
    id: item
    property string command
    property bool bullet: false
    property string iconName
    property string shortcut: command && (!menu || menu.measured !== false) ? keymapText : ""
    readonly property string keymapText: { if (!keymap) return ""; keymap.revision; return command ? keymap.shortcutText(command) : "" }
    text: command ? Ui.commandLabel(command) : subMenu ? subMenu.title : ""; enabled: command && (!menu || menu.visible) ? Ui.commandEnabled(command) : true
    onTriggered: if (command) Ui.run(command)
    TapHandler {
        enabled: item.command !== ""; acceptedButtons: Qt.RightButton
        onTapped: {
            if (item.menu && item.menu.openedAt && (Date.now() - item.menu.openedAt) < 200) return
            if (item.menu) item.menu.dismiss()
            Ui.bindCommandRequested(item.command)
        }
    }
    implicitHeight: Style.menuRow; padding: 0
    readonly property real edge: Style.menuLabelInset
    readonly property real trail: Style.menuTrailInset
    readonly property bool checkColumn: menu && menu.hasChecks !== undefined ? menu.hasChecks : checkable && checked
    readonly property bool arrowColumn: menu && menu.hasSubmenus !== undefined ? menu.hasSubmenus : subMenu !== null
    readonly property real labelX: checkColumn ? 28 : edge
    implicitWidth: Math.ceil(labelText.implicitWidth) + (shortcutText.text !== "" ? rowSpacing + Math.ceil(shortcutText.implicitWidth) : 0)
                   + (arrowColumn && !shortcut ? 18 : 0) + trail
    readonly property real rowSpacing: 24
    function remeasure() { if (menu && menu.opened && menu.rowChanged) menu.rowChanged(item) }
    onImplicitWidthChanged: remeasure()
    onVisibleChanged: remeasure()
    onCheckedChanged: remeasure()
    onIconNameChanged: remeasure()
    arrow: Icon {
        x: item.width - width - item.trail + 4; anchors.verticalCenter: parent.verticalCenter; visible: item.subMenu; name: "chevronRight"; size: 12
        color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.menuSecondary
    }
    indicator: Icon {
        x: 9; anchors.verticalCenter: parent.verticalCenter; visible: item.checkable && item.checked; name: item.bullet ? "dot" : "check"
        size: item.bullet ? 16 : 13; color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.strong
    }
    Icon {
        visible: item.iconName !== ""; x: item.labelX; anchors.verticalCenter: parent.verticalCenter; name: item.iconName; size: 15
        color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.text
    }
    contentItem: RowLayout {
        spacing: item.rowSpacing
        Text {
            id: labelText; Layout.fillWidth: true; leftPadding: item.labelX + (item.iconName !== "" ? 22 : 0); text: item.text; font: item.font
            color: !item.enabled ? Style.menuDisabled : item.highlighted ? "white" : Style.strong; elide: Text.ElideRight; renderType: Text.NativeRendering
        }
        Text {
            id: shortcutText; visible: text !== ""; rightPadding: item.trail + (item.arrowColumn ? 18 : 0); text: item.shortcut; font: item.font
            color: !item.enabled ? Style.menuDisabled : item.highlighted ? Qt.rgba(1, 1, 1, 0.85) : Style.menuSecondary; renderType: Text.NativeRendering
        }
    }
    background: Rectangle {
        color: item.highlighted && item.enabled ? Style.accent : "transparent"; radius: Style.menuRowRadius
    }
}
