import QtQuick

// Premiere's icon button. Flat by default: the glyph alone, lit on hover and
// blue when checked. `chip` gives the rounded square of the Timeline's
// toggles (Insert as Nest, Snap, Linked Selection): the glyph alone while
// off, on a grey square while on. `flat: false` is a bordered push button.
Item {
    id: button
    // The window it shows in, when its owner knows it: no Window watcher per
    // icon (see Icon.hostWindow).
    property var hostWindow: undefined
    property string icon
    property string text
    property string tip
    property string shortcut // shown after the tip when rich tooltips are on
    property bool checked: false
    property real iconSize: 16
    property color tint: Style.text
    property bool flat: true
    property bool chip: false
    // One of a set (list, icon, freeform view): flat while off, the light
    // chip while on.
    property bool segment: false
    property bool selected: false // filled blue, as the active tool
    property bool square: false // sharp corners (e.g. Timeline chrome)
    property int clickModifiers: 0 // the keys held for the last click, for Shift-click
    readonly property bool hovered: mouse.containsMouse
    readonly property bool pressed: mouse.pressed
    signal clicked()
    signal rightClicked()
    signal pressAndHold()

    // Screen readers: a button named by its tooltip (or label, or glyph).
    Accessible.role: Accessible.Button
    Accessible.name: tip !== "" ? tip : text !== "" ? text : icon
    Accessible.checkable: chip || segment
    Accessible.checked: checked
    Accessible.onPressAction: clicked()
    // From the keyboard too: Tab reaches it (a click doesn't take focus),
    // Space or Enter presses it, and a ring shows where focus is.
    activeFocusOnTab: true
    // A click elsewhere takes its focus ring away (FocusGuard).
    readonly property bool keyboardFocusOnly: true
    Keys.onSpacePressed: (event) => { if (enabled) clicked(); event.accepted = true }
    Keys.onReturnPressed: (event) => { if (enabled) clicked(); event.accepted = true }
    Keys.onEnterPressed: (event) => { if (enabled) clicked(); event.accepted = true }
    // Focused, its keys come before the app's shortcuts (Space plays,
    // Enter renders).
    Keys.onShortcutOverride: (event) => event.accepted = enabled && Ui.isActivationKey(event, false)

    // A labelled button: 10 px each side, the glyph 5 px from its label.
    implicitWidth: text ? labelWidth + (icon ? iconSize + 5 : 0) + 20 : (chip ? 28 : 26)
    implicitHeight: chip ? 28 : 24
    opacity: enabled ? 1 : 0.35

    readonly property color ink: selected ? Style.accentText
                               : chip && checked ? Style.strong
                               : segment && checked ? Style.strong
                               : checked ? Style.accentInk
                               : mouse.containsMouse ? Style.strong : tint

    // The face (hover, press, checked, the border of a push button, the
    // focus ring) is made the first time it has something to show, and
    // kept: a flat icon button at rest is its glyph alone. Every button
    // made its face, a colour animation and a focus ring up front, about
    // half the objects of a heavy Effect Controls selection.
    readonly property bool faceShown: !flat || chip || selected || (segment && checked) || mouse.containsMouse || mouse.pressed || activeFocus
    property bool faceMade: false
    onFaceShownChanged: if (faceShown) faceMade = true
    Component.onCompleted: if (faceShown) faceMade = true
    Loader {
        anchors.fill: parent
        active: button.faceMade
        sourceComponent: Rectangle {
            radius: button.square ? 0 : button.chip || button.selected ? 6 : button.segment ? 4 : Math.max(3, Style.radius)
            color: button.selected ? (mouse.pressed ? Qt.darker(Style.accent, 1.15) : mouse.containsMouse ? Qt.lighter(Style.accent, 1.12) : Style.accent)
                   : button.segment && button.checked ? (mouse.pressed ? Style.gray(0.26) : mouse.containsMouse ? Style.gray(0.36) : Style.gray(0.32))
                   : button.chip
                   ? (button.checked ? (mouse.pressed ? Style.gray(0.30) : mouse.containsMouse ? Style.gray(0.40) : Style.gray(0.35))
                                     : (mouse.pressed ? Style.pressed : mouse.containsMouse ? Style.hover : "transparent"))
                   : mouse.pressed ? Style.pressed
                   : mouse.containsMouse ? Style.hover
                   : button.flat ? "transparent" : Style.raised
            // The focus ring, else a push button's outline.
            border.width: button.activeFocus || !(button.flat || button.chip) ? 1 : 0
            border.color: button.activeFocus ? Style.accent : Style.fieldBorder
            Behavior on color { ColorAnimation { duration: Style.motion(80) } }
        }
    }
    // On whole pixels, so glyphs stay crisp and line up from button to
    // button: the glyph, then the label (made only for a labelled button).
    readonly property real contentWidth: (icon !== "" ? glyph.width : 0) + (text !== "" ? labelWidth + (icon !== "" ? 5 : 0) : 0)
    readonly property real labelWidth: labelLoader.item ? labelLoader.item.implicitWidth : 0
    Icon {
        id: glyph
        hostWindow: button.hostWindow
        visible: button.icon !== ""
        x: Math.round((button.width - button.contentWidth) / 2)
        y: Math.round((button.height - height) / 2)
        name: button.icon
        size: button.iconSize
        color: button.ink
    }
    Loader {
        id: labelLoader
        active: button.text !== ""
        x: Math.round((button.width - button.contentWidth) / 2) + (button.icon !== "" ? glyph.width + 5 : 0)
        y: Math.round((button.height - height) / 2)
        sourceComponent: Text {
            text: button.text
            color: button.ink
            font.family: Style.font
            font.pixelSize: Style.body
            renderType: Text.NativeRendering
        }
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        pressAndHoldInterval: 350
        property bool held: false
        onPressed: (event) => {
            held = false
            // Right-click menus open on press, as native ones do.
            if (event.button === Qt.RightButton) {
                button.clickModifiers = event.modifiers
                button.rightClicked()
            }
        }
        onPressAndHold: { held = true; button.pressAndHold() }
        onClicked: (event) => {
            if (held)
                return
            button.clickModifiers = event.modifiers
            if (event.button !== Qt.RightButton)
                button.clicked()
        }
    }
    // Made on first hover, not with every button: a popup per button cost
    // every window its share of startup.
    Loader {
        active: mouse.containsMouse && button.tip !== ""
        sourceComponent: PTip {
            visible: mouse.containsMouse && !mouse.pressed && (typeof prefs === "undefined" || prefs.generalTooltips)
            text: button.tip + (button.shortcut !== "" && typeof prefs !== "undefined" && prefs.generalRichTooltips ? " (" + button.shortcut + ")" : "")
        }
    }
}
