import QtQuick
import QtQuick.Layouts
import A1Edit

// A color value: swatch plus a popup with presets and a hex field. With a
// `dropperPurpose` it also gets an eyedropper that reads a pixel anywhere on
// screen (ScreenColor: the desktop portal, hyprpicker or a grab of the
// screens). Where none of those work it arms the Program monitor instead:
// the next click there picks that pixel (Ctrl-click a 5x5 average). Esc or
// right-click cancels and leaves the value as it was.
Item {
    id: swatch
    property string value: "#ffffff"
    // Unique to what the swatch edits ("swatch:..."); empty, no eyedropper.
    property string dropperPurpose: ""
    readonly property bool dropperArmed: dropperPurpose !== "" && ((ScopeSource.picking && ScopeSource.pickPurpose === dropperPurpose)
                                                                     || (ScreenColor.busy && ScreenColor.purpose === dropperPurpose))
    signal edited(string value)
    implicitWidth: dropperPurpose !== "" ? 38 + 4 + 20 : 38
    implicitHeight: 18

    Rectangle {
        width: 38
        height: parent.height
        radius: 2
        color: swatch.value
        border.color: swatch.activeFocus ? Style.accent : Style.textFaint
        MouseArea { anchors.fill: parent; onClicked: swatch.openPicker() }
    }
    // Tab reaches it; Space or Enter opens the picker.
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Color %1").arg(value)
    Accessible.onPressAction: openPicker()
    Keys.onSpacePressed: openPicker()
    Keys.onReturnPressed: openPicker()
    // The picker is made when first opened (every colour field built its own
    // dialog, 16 presets and all, up front).
    function openPicker() {
        pickerLoader.active = true
        pickerLoader.item.open()
    }
    // "ff8800", "#f80" and "#ff8800aa" (alpha last) read as colours too;
    // "" when it isn't one.
    function normalized(text) {
        let t = String(text).trim()
        if (!t.startsWith("#"))
            t = "#" + t
        if (/^#[0-9a-fA-F]{3}$/.test(t))
            t = "#" + t[1] + t[1] + t[2] + t[2] + t[3] + t[3]
        if (/^#[0-9a-fA-F]{8}$/.test(t))
            t = "#" + t.substring(7, 9) + t.substring(1, 7) // #RRGGBBAA -> Qt's #AARRGGBB
        return /^#([0-9a-fA-F]{6}|[0-9a-fA-F]{8})$/.test(t) ? t.toLowerCase() : ""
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
    // The color comes back from either: ScreenColor, or the Program monitor
    // when ScreenColor handed the pick over to it.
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
        GridLayout {
            width: parent.width
            columns: 8
            rowSpacing: 6
            columnSpacing: 6
            Repeater {
                model: ["#ffffff", "#d9d9d9", "#9e9e9e", "#5c5c5c", "#2b2b2b", "#000000", "#ef5a52", "#e8b13c",
                        "#e4d04a", "#6cc08a", "#3cc4b4", "#2d8ceb", "#4a6fe3", "#9b93f0", "#d14ea8", "#c8a47e"]
                Rectangle {
                    required property string modelData
                    width: 26; height: 26; radius: 2
                    color: modelData
                    border.color: swatch.value.toLowerCase() === modelData ? Style.accent : Style.fieldBorder
                    border.width: swatch.value.toLowerCase() === modelData ? 2 : 1
                    MouseArea { anchors.fill: parent; onClicked: swatch.edited(modelData) }
                }
            }
            PTextField {
                id: hexField
                Layout.columnSpan: 8
                Layout.fillWidth: true
                text: swatch.value
                property bool bad: false
                onTextChanged: bad = false
                onAccepted: {
                    const c = swatch.normalized(text)
                    if (c === "") {
                        bad = true // said, not silently kept
                        return
                    }
                    swatch.edited(c)
                    text = Qt.binding(() => swatch.value)
                }
                Rectangle { anchors.fill: parent; color: "transparent"; radius: Style.radius; border.color: Style.danger; visible: hexField.bad }
            }
            Text {
                Layout.columnSpan: 8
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
