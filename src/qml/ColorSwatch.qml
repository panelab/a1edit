import QtQuick
import QtQuick.Layouts
import A1Edit

// A color value: swatch (with optional Premiere/Illustrator "No Color" red slash, #74)
// plus an inline HSV square + Hue bar + presets + recent + hex + eyedropper popover.
Item {
    id: swatch
    property string value: "#ffffff"
    property bool allowNone: false
    property bool isNone: false
    // Unique to what the swatch edits ("swatch:..."); empty, no eyedropper.
    property string dropperPurpose: ""
    readonly property bool dropperArmed: dropperPurpose !== "" && ((ScopeSource.picking && ScopeSource.pickPurpose === dropperPurpose)
                                                                     || (ScreenColor.busy && ScreenColor.purpose === dropperPurpose))
    signal edited(string value)
    signal cleared()
    implicitWidth: dropperPurpose !== "" ? 38 + 4 + 20 : 38
    implicitHeight: 18

    Rectangle {
        width: 38
        height: parent.height
        radius: 2
        color: swatch.isNone ? (Style.light ? "#f4f4f4" : "#1c1c1c") : swatch.value
        border.color: swatch.activeFocus ? Style.focus : Style.textFaint
        clip: true
        // Diagonal red slash for "No Color" (#74).
        Rectangle {
            visible: swatch.isNone
            anchors.centerIn: parent
            width: Math.hypot(parent.width, parent.height)
            height: 2
            rotation: -25
            color: Style.danger
            antialiasing: true
        }
        MouseArea { anchors.fill: parent; onClicked: swatch.openPicker() }
    }
    // Tab reaches it; Space or Enter opens the picker.
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: swatch.isNone ? qsTr("No Color") : qsTr("Color %1").arg(value)
    Accessible.onPressAction: openPicker()
    Keys.onSpacePressed: openPicker()
    Keys.onReturnPressed: openPicker()

    function openPicker() {
        pickerLoader.active = true
        pickerLoader.item.syncFromSwatch()
        pickerLoader.item.open()
    }
    function normalized(text) {
        let t = String(text).trim()
        if (!t.startsWith("#"))
            t = "#" + t
        if (/^#[0-9a-fA-F]{3}$/.test(t))
            t = "#" + t[1] + t[1] + t[2] + t[2] + t[3] + t[3]
        if (/^#[0-9a-fA-F]{8}$/.test(t))
            t = "#" + t.substring(7, 9) + t.substring(1, 7)
        return /^#([0-9a-fA-F]{6}|[0-9a-fA-F]{8})$/.test(t) ? t.toLowerCase() : ""
    }
    function hsvToHex(h, s, v) {
        const c = Qt.hsva(((h % 1) + 1) % 1, Math.max(0, Math.min(1, s)), Math.max(0, Math.min(1, v)), 1)
        const hex = (n) => Math.max(0, Math.min(255, Math.round(n * 255))).toString(16).padStart(2, "0")
        return "#" + hex(c.r) + hex(c.g) + hex(c.b)
    }
    IconButton {
        objectName: "swatchDropper"
        visible: swatch.dropperPurpose !== ""
        x: 42
        width: 20
        height: parent.height
        icon: "eyedropper"
        iconSize: 13
        checked: swatch.dropperArmed
        tip: ScreenColor.screenWide ? qsTr("Eyedropper: click anywhere on screen to pick a color (Esc cancels)")
                                    : qsTr("Eyedropper: click the Program Monitor to pick a color (Ctrl-click averages 5x5 pixels)")
        onClicked: swatch.armDropper(!swatch.dropperArmed)
    }
    function armDropper(on) {
        if (on) {
            ScreenColor.pick(dropperPurpose)
        } else if (dropperArmed) {
            if (ScreenColor.busy)
                ScreenColor.cancel()
            ScopeSource.cancelPick()
        }
    }
    Connections {
        target: swatch.dropperPurpose !== "" ? ScopeSource : null
        function onPicked(purpose, color) {
            if (purpose === swatch.dropperPurpose && color.valid)
                swatch.edited(color.toString())
        }
    }
    Connections {
        target: swatch.dropperPurpose !== "" ? ScreenColor : null
        function onPicked(purpose, color) {
            if (purpose === swatch.dropperPurpose && color.valid)
                swatch.edited(color.toString())
        }
    }
    Loader {
        id: pickerLoader
        active: false
        sourceComponent: Component {
    PDialog {
        id: picker
        title: qsTr("Color Picker")
        width: 300
        property real hue: 0
        property real sat: 1
        property real val: 1
        function syncFromSwatch() {
            const c = Qt.color(swatch.value || "#ffffff")
            if (c.hsvHue >= 0) hue = c.hsvHue
            sat = c.hsvSaturation
            val = c.hsvValue
        }
        function emitHsv() {
            swatch.edited(swatch.hsvToHex(hue, sat, val))
        }
        ColumnLayout {
            width: parent.width
            spacing: 8
            // Interactive 2D HSV Saturation / Value square (#74).
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: 132
                Rectangle {
                    anchors.fill: parent
                    radius: 3
                    color: Qt.hsva(picker.hue, 1, 1, 1)
                    Rectangle {
                        anchors.fill: parent
                        radius: 3
                        gradient: Gradient {
                            orientation: Gradient.Horizontal
                            GradientStop { position: 0; color: "#ffffffff" }
                            GradientStop { position: 1; color: "#00ffffff" }
                        }
                    }
                    Rectangle {
                        anchors.fill: parent
                        radius: 3
                        gradient: Gradient {
                            GradientStop { position: 0; color: "#00000000" }
                            GradientStop { position: 1; color: "#ff000000" }
                        }
                    }
                    border.color: Style.fieldBorder
                }
                Rectangle {
                    x: Math.max(0, Math.min(parent.width, picker.sat * parent.width)) - 5
                    y: Math.max(0, Math.min(parent.height, (1 - picker.val) * parent.height)) - 5
                    width: 10; height: 10; radius: 5
                    color: "transparent"
                    border.width: 2; border.color: "white"
                }
                MouseArea {
                    anchors.fill: parent
                    function pick(ev) {
                        picker.sat = Math.max(0, Math.min(1, ev.x / Math.max(1, width)))
                        picker.val = Math.max(0, Math.min(1, 1 - ev.y / Math.max(1, height)))
                        picker.emitHsv()
                    }
                    onPressed: (ev) => pick(ev)
                    onPositionChanged: (ev) => { if (pressed) pick(ev) }
                }
            }
            // Interactive Hue bar (#74).
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: 14
                Rectangle {
                    anchors.fill: parent
                    radius: 3
                    border.color: Style.fieldBorder
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.00; color: "#ff0000" }
                        GradientStop { position: 0.17; color: "#ffff00" }
                        GradientStop { position: 0.33; color: "#00ff00" }
                        GradientStop { position: 0.50; color: "#00ffff" }
                        GradientStop { position: 0.67; color: "#0000ff" }
                        GradientStop { position: 0.83; color: "#ff00ff" }
                        GradientStop { position: 1.00; color: "#ff0000" }
                    }
                }
                Rectangle {
                    x: Math.max(0, Math.min(parent.width - 4, picker.hue * (parent.width - 4)))
                    y: -1; width: 4; height: parent.height + 2; radius: 2
                    color: "white"; border.color: "#333"
                }
                MouseArea {
                    anchors.fill: parent
                    function pick(ev) {
                        picker.hue = Math.max(0, Math.min(0.999, ev.x / Math.max(1, width)))
                        picker.emitHsv()
                    }
                    onPressed: (ev) => pick(ev)
                    onPositionChanged: (ev) => { if (pressed) pick(ev) }
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 8
                rowSpacing: 6
                columnSpacing: 6
                // Optional "No Color" chip (#74).
                Rectangle {
                    objectName: "colorPickerNone"
                    visible: swatch.allowNone
                    width: 26; height: 26; radius: 2
                    color: Style.light ? "#f4f4f4" : "#1c1c1c"
                    border.color: swatch.isNone ? Style.accent : Style.fieldBorder
                    border.width: swatch.isNone ? 2 : 1
                    clip: true
                    Rectangle { anchors.centerIn: parent; width: 34; height: 2; rotation: -45; color: Style.danger }
                    PTip { visible: noneMouse.containsMouse; text: qsTr("No Color") }
                    MouseArea { id: noneMouse; anchors.fill: parent; hoverEnabled: true; onClicked: { swatch.cleared(); picker.close() } }
                }
                Repeater {
                    model: ["#ffffff", "#d9d9d9", "#9e9e9e", "#5c5c5c", "#2b2b2b", "#000000", "#ef5a52", "#e8b13c",
                            "#e4d04a", "#6cc08a", "#3cc4b4", "#2d8ceb", "#4a6fe3", "#9b93f0", "#d14ea8", "#c8a47e"]
                    Rectangle {
                        required property string modelData
                        width: 26; height: 26; radius: 2
                        color: modelData
                        border.color: !swatch.isNone && swatch.value.toLowerCase() === modelData ? Style.accent : Style.fieldBorder
                        border.width: !swatch.isNone && swatch.value.toLowerCase() === modelData ? 2 : 1
                        MouseArea { anchors.fill: parent; onClicked: { swatch.edited(modelData); picker.syncFromSwatch() } }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                PTextField {
                    id: hexField
                    Layout.fillWidth: true
                    text: swatch.isNone ? "" : swatch.value
                    placeholderText: swatch.isNone ? qsTr("None") : "#rrggbb"
                    property bool bad: false
                    onTextChanged: bad = false
                    onAccepted: {
                        if (swatch.allowNone && (text.trim() === "" || text.trim().toLowerCase() === "none")) {
                            swatch.cleared()
                            return
                        }
                        const c = swatch.normalized(text)
                        if (c === "") {
                            bad = true
                            return
                        }
                        swatch.edited(c)
                        picker.syncFromSwatch()
                        text = Qt.binding(() => swatch.isNone ? "" : swatch.value)
                    }
                    Rectangle { anchors.fill: parent; color: "transparent"; radius: Style.radius; border.color: Style.danger; visible: hexField.bad }
                }
                IconButton {
                    visible: swatch.dropperPurpose !== ""
                    icon: "eyedropper"
                    iconSize: 13
                    implicitWidth: 24; implicitHeight: 22
                    tip: qsTr("Pick Color from Screen")
                    onClicked: { picker.close(); swatch.armDropper(true) }
                }
            }
            Text {
                visible: hexField.bad
                text: qsTr("Type a colour as #rrggbb (or #rgb).")
                color: Style.danger
                font.pixelSize: Style.small
            }
        }
        buttons: PButton { text: qsTr("OK"); primary: true; onClicked: picker.close() }
    }
        }
    }
}
