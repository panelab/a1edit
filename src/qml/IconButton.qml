import QtQuick
Item {
    id: button
    property string icon
    property string text
    property string tip
    property string shortcut
    property bool checked: false
    property real iconSize: 16
    property color tint: Style.text
    property bool flat: true
    property bool chip: false
    property bool segment: false
    property bool selected: false
    property int clickModifiers: 0
    readonly property bool hovered: mouse.containsMouse
    readonly property bool pressed: mouse.pressed
    signal clicked()
    signal rightClicked()
    signal pressAndHold()
    Accessible.role: Accessible.Button; Accessible.name: tip !== "" ? tip : text !== "" ? text : icon; Accessible.checkable: chip || segment
    Accessible.checked: checked
    Accessible.onPressAction: clicked()
    activeFocusOnTab: true
    Keys.onSpacePressed: (event) => { if (enabled) clicked(); event.accepted = true }
    Keys.onReturnPressed: (event) => { if (enabled) clicked(); event.accepted = true }
    Keys.onEnterPressed: (event) => { if (enabled) clicked(); event.accepted = true }
    implicitWidth: text ? label.implicitWidth + (icon ? iconSize + 5 : 0) + 20 : (chip ? 28 : 26); implicitHeight: chip ? 28 : 24; opacity: enabled ? 1 : 0.35
    readonly property color ink: selected ? Style.accentText
                               : chip && checked ? Style.strong
                               : segment && checked ? Style.strong
                               : checked ? Style.accent
                               : mouse.containsMouse ? Style.strong : tint
    Rectangle {
        anchors.fill: parent; radius: button.chip || button.selected ? 6 : button.segment ? 4 : Math.max(3, Style.radius)
        color: button.selected ? (mouse.pressed ? Qt.darker(Style.accent, 1.15) : mouse.containsMouse ? Qt.lighter(Style.accent, 1.12) : Style.accent)
               : button.segment && button.checked ? (mouse.pressed ? Style.gray(0.26) : mouse.containsMouse ? Style.gray(0.36) : Style.gray(0.32))
               : button.chip
               ? (button.checked ? (mouse.pressed ? Style.gray(0.30) : mouse.containsMouse ? Style.gray(0.40) : Style.gray(0.35))
                                 : (mouse.pressed ? Style.pressed : mouse.containsMouse ? Style.hover : "transparent"))
               : mouse.pressed ? Style.pressed
               : mouse.containsMouse ? Style.hover
               : button.flat ? "transparent" : Style.raised
        border.width: button.flat || button.chip ? 0 : 1; border.color: Style.fieldBorder
        Behavior on color { ColorAnimation { duration: Style.motion(80) } }
    }
    Row {
        x: Math.round((button.width - width) / 2); y: Math.round((button.height - height) / 2); spacing: 5
        Icon { visible: button.icon !== ""; anchors.verticalCenter: parent.verticalCenter; name: button.icon; size: button.iconSize; color: button.ink }
        Text {
            id: label; visible: button.text !== ""; anchors.verticalCenter: parent.verticalCenter; text: button.text; color: button.ink; font.family: Style.font
            font.pixelSize: Style.body; renderType: Text.NativeRendering
        }
    }
    MouseArea {
        id: mouse; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton; pressAndHoldInterval: 350
        property bool held: false
        onPressed: (event) => {
            held = false
            if (event.button === Qt.RightButton) {
                button.clickModifiers = event.modifiers
                button.rightClicked()
            }
        }
        onPressAndHold: { held = true; button.pressAndHold() }
        onClicked: (event) => {
            if (held) return
            button.clickModifiers = event.modifiers
            if (event.button !== Qt.RightButton) button.clicked()
        }
    }
    Loader {
        active: mouse.containsMouse && button.tip !== ""
        sourceComponent: PTip {
            visible: mouse.containsMouse && !mouse.pressed && (typeof prefs === "undefined" || prefs.generalTooltips)
            text: button.tip + (button.shortcut !== "" && typeof prefs !== "undefined" && prefs.generalRichTooltips ? " (" + button.shortcut + ")" : "")
        }
    }
    Rectangle {
        anchors.fill: parent; visible: button.activeFocus; color: "transparent"; border.color: Style.accent; border.width: 1
        radius: button.chip || button.selected ? 6 : Math.max(3, Style.radius)
    }
}
