import QtQuick
import QtQuick.Controls.Basic
import A1Edit

// The Color panel's controls for a Style operation (Premiere 27): its
// modules side by side, each collapsible, mutable and draggable into a new
// order, with every control a slider; pinned controls gather at the left.
// The toolbar swaps the whole style, adds modules or a preset, collapses
// or expands them all, copies, pastes and deletes all modules, and saves the
// style as a preset.
Item {
    id: view
    // The ColorPanel, the target clip (or group, or the style clip) and the
    // Style effect as Timeline.clip() gives it.
    property var panel
    property int targetId: 0
    property var op: null
    signal browse(string mode)

    readonly property var values: {
        const map = {}
        if (op)
            for (const p of op.params)
                map[p.key] = p
        return map
    }
    function stringOf(key) {
        if (!op)
            return ""
        const s = (op.strings || []).find(x => x.key === key)
        return s ? s.value : ""
    }
    readonly property var modules: stringOf("modules").split(",").filter(m => m !== "")
    readonly property var pins: stringOf("pins").split(",").filter(m => m !== "")
    property var collapsed: ({})
    property int shiftSlot: 1

    // Module names and their controls, in Premiere's order.
    readonly property var defs: ({
        cc: { name: qsTr("Color & Contrast"), controls: ["ccContrast", "ccPivot", "ccExposure", "ccTemperature", "ccTint", "ccSaturation"] },
        shift: { name: qsTr("Color Shift"), controls: [] },
        kit: { name: qsTr("Contrast Kit"), controls: ["kitCompression", "kitRange", "kitHighlights", "kitShadows"] },
        detail: { name: qsTr("Detail"), controls: ["dtTexture", "dtSharpness", "dtRadius", "dtThreshold"] },
        film: { name: qsTr("Film Color"), controls: ["filmNegative", "filmPrint", "filmStrength"] },
        flare: { name: qsTr("Flare"), controls: ["flAmount", "flMidProtect", "flHiProtect", "flHiBalance", "flShadowProtect", "flShadowBalance"] },
        mid: { name: qsTr("Midtones"), controls: ["midSlope", "midComp", "midRange", "midPivot"] },
        vib: { name: qsTr("Variable Vibrance"), controls: ["vibAmount"] },
        vig: { name: qsTr("Vignette"), controls: ["vigAmount", "vigFeather", "vigSize", "vigRoundness", "vigAspect", "vigX", "vigY", "vigAngle",
                                                  "vigColor", "vigSoftness", "vigOpacity"] },
        look: { name: qsTr("Look"), controls: ["lookAmount"] }
    })
    readonly property var order: ["cc", "shift", "kit", "detail", "film", "flare", "mid", "vib", "vig", "look"]

    function setModules(list, label) { timeline.setString(targetId, op.index, "modules", list.join(",")) }
    function setPins(list) { timeline.setString(targetId, op.index, "pins", list.join(",")) }
    function setValue(key, v) { timeline.setParam(targetId, op.index, key, v, program.position); panel.hud(key, v) }
    function mute(m) {
        const map = {}
        map[m + "Mute"] = (values[m + "Mute"] && values[m + "Mute"].value >= 0.5) ? 0 : 1
        timeline.setParams(targetId, op.index, map, program.position, qsTr("Mute Module"))
    }
    function muted(m) { return values[m + "Mute"] !== undefined && values[m + "Mute"].value >= 0.5 }
    function removeModule(m) { setModules(modules.filter(x => x !== m)) }
    function replaceModule(m, next) {
        if (modules.includes(next))
            return
        setModules(modules.map(x => x === m ? next : x))
    }
    function addModules(list) { setModules(modules.concat(list.filter(m => !modules.includes(m)))) }
    function moveModule(from, to) {
        const list = modules.slice()
        const [m] = list.splice(from, 1)
        list.splice(Math.max(0, Math.min(list.length, to)), 0, m)
        setModules(list)
    }
    function togglePin(key) { setPins(pins.includes(key) ? pins.filter(p => p !== key) : pins.concat([key])) }
    function setAllCollapsed(on) {
        const next = {}
        for (const m of modules)
            next[m] = on
        collapsed = next
    }
    // The style's modules and values, for the clipboard and presets.
    function snapshot() {
        const values = {}
        for (const p of op.params)
            if (p.value !== p.defaultValue)
                values[p.key] = p.value
        return { modules: stringOf("modules"), values: values, lookPath: stringOf("lookPath") }
    }
    function apply(style, append, label) {
        const map = {}
        if (!append)
            for (const p of op.params)
                map[p.key] = p.defaultValue
        for (const k in style.values || {})
            map[k] = style.values[k]
        timeline.beginGesture()
        timeline.setParams(targetId, op.index, map, program.position, label || qsTr("Apply Style"))
        const mods = append ? modules.concat((style.modules || "").split(",").filter(m => m !== "" && !modules.includes(m))) : (style.modules || "").split(",").filter(m => m !== "")
        timeline.setString(targetId, op.index, "modules", mods.join(","))
        if (style.lookPath !== undefined && (style.lookPath !== "" || !append))
            timeline.setString(targetId, op.index, "lookPath", style.lookPath)
        if (style.name)
            timeline.setString(targetId, op.index, "preset", style.name)
        timeline.endGesture()
    }

    // ---- Toolbar --------------------------------------------------------------------
    Row {
        id: toolbar
        spacing: 2
        Text { anchors.verticalCenter: parent.verticalCenter; text: view.stringOf("preset") || qsTr("Style"); color: Style.text; font.pixelSize: Style.body; rightPadding: 8 }
        IconButton { objectName: "styleSwap"; width: 24; height: 22; icon: "transition"; iconSize: 13; tip: qsTr("Swap: replace the whole style"); onClicked: view.browse("swap") }
        IconButton { objectName: "styleAdd"; width: 24; height: 22; icon: "plus"; iconSize: 13; tip: qsTr("Add modules or another preset"); onClicked: view.browse("append") }
        IconButton {
            objectName: "styleCollapseAll"
            width: 24; height: 22; icon: "chevronUp"; iconSize: 13
            tip: qsTr("Collapse or expand all modules")
            onClicked: view.setAllCollapsed(!view.modules.every(m => view.collapsed[m]))
        }
        IconButton { objectName: "styleCopy"; width: 24; height: 22; icon: "list"; iconSize: 13; tip: qsTr("Copy all Style Modules"); onClicked: Ui.styleClipboard = view.snapshot() }
        IconButton {
            objectName: "stylePaste"
            width: 24; height: 22; icon: "insert"; iconSize: 13
            enabled: Ui.styleClipboard !== null
            tip: qsTr("Paste Style Modules")
            onClicked: view.apply(Ui.styleClipboard, false, qsTr("Paste Style Modules"))
        }
        IconButton {
            objectName: "styleDeleteAll"
            width: 24; height: 22; icon: "trash"; iconSize: 13
            tip: qsTr("Delete all Style Modules")
            onClicked: view.setModules([])
        }
        IconButton {
            objectName: "styleSavePreset"
            width: 24; height: 22; icon: "save"; iconSize: 13
            tip: qsTr("Save Style Preset…")
            onClicked: prompt.ask(qsTr("Save Style Preset"), view.stringOf("preset") || qsTr("My Style"),
                                  (name) => { if (name.trim() !== "") library.saveStylePreset(name.trim(), "", view.snapshot()) })
        }
    }

    // ---- Modules ---------------------------------------------------------------------
    Flickable {
        id: flick
        anchors { left: parent.left; right: parent.right; top: toolbar.bottom; bottom: parent.bottom; topMargin: 6 }
        contentWidth: row.width
        contentHeight: height
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentWidth > width
        clip: true
        Row {
            id: row
            spacing: 10
            height: flick.height
            // Pinned controls.
            Column {
                visible: view.pins.length > 0
                width: 170
                spacing: 2
                Text { text: qsTr("Pinned"); color: Style.textDim; font.pixelSize: Style.small }
                Repeater {
                    model: view.pins
                    Control { required property string modelData; key: modelData; width: 170 }
                }
            }
            Repeater {
                model: view.modules
                Rectangle {
                    id: card
                    required property string modelData
                    required property int index
                    readonly property bool isCollapsed: view.collapsed[modelData] === true
                    objectName: "styleModule_" + modelData
                    // Follows the pointer while its title is dragged.
                    property real dragDx: 0
                    transform: Translate { x: card.dragDx }
                    z: dragDx !== 0 ? 2 : 0
                    width: isCollapsed ? 34 : 180
                    height: row.height
                    radius: 4
                    color: Style.gray(0.16)
                    border.color: Style.line
                    opacity: (view.muted(modelData) ? 0.55 : 1) * (dragDx !== 0 ? 0.85 : 1)
                    Row {
                        id: head
                        x: 4; y: 3
                        spacing: 2
                        IconButton {
                            width: 20; height: 20; icon: card.isCollapsed ? "chevronRight" : "chevronDown"; iconSize: 11
                            tip: qsTr("Collapse or expand")
                            onClicked: { const next = Object.assign({}, view.collapsed); next[card.modelData] = !card.isCollapsed; view.collapsed = next }
                        }
                        Text {
                            visible: !card.isCollapsed
                            width: 96
                            anchors.verticalCenter: parent.verticalCenter
                            text: view.defs[card.modelData] ? view.defs[card.modelData].name : card.modelData
                            color: Style.text
                            font.pixelSize: Style.small
                            elide: Text.ElideRight
                            // Drag the title to move the module: the card follows
                            // the pointer, and where it lands is counted over the
                            // cards' real widths (a collapsed one is 34 px).
                            MouseArea {
                                id: titleDrag
                                anchors.fill: parent
                                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.SizeHorCursor
                                property real startX
                                property real dx: 0
                                onDxChanged: card.dragDx = dx
                                onPressed: (e) => { startX = mapToItem(row, e.x, 0).x; dx = 0 }
                                onPositionChanged: (e) => { if (pressed) dx = mapToItem(row, e.x, 0).x - startX }
                                function target() {
                                    const widthOf = (j) => (view.collapsed[view.modules[j]] === true ? 34 : 180) + row.spacing
                                    let i = card.index, rest = dx
                                    while (rest > 0 && i + 1 < view.modules.length && rest > widthOf(i + 1) / 2) { rest -= widthOf(i + 1); ++i }
                                    while (rest < 0 && i > 0 && -rest > widthOf(i - 1) / 2) { rest += widthOf(i - 1); --i }
                                    return i
                                }
                                onReleased: {
                                    const to = target()
                                    dx = 0
                                    if (to !== card.index)
                                        view.moveModule(card.index, to)
                                }
                                onCanceled: dx = 0
                            }
                        }
                        IconButton {
                            visible: !card.isCollapsed
                            objectName: "styleMute_" + card.modelData
                            width: 20; height: 20; icon: view.muted(card.modelData) ? "eyeOff" : "eye"; iconSize: 11
                            tip: qsTr("Mute all controls of this module")
                            onClicked: view.mute(card.modelData)
                        }
                        IconButton {
                            id: moreButton
                            visible: !card.isCollapsed
                            width: 20; height: 20; icon: "more"; iconSize: 11
                            tip: qsTr("Module Options")
                            onClicked: { view.menuModule = card.modelData; moduleMenu.popup(moreButton, 0, moreButton.height) }
                        }
                    }
                    Column {
                        visible: !card.isCollapsed
                        x: 6
                        anchors { top: head.bottom; topMargin: 4 }
                        width: card.width - 12
                        spacing: 1
                        // Color Shift: pick a swatch, then its shifts and range.
                        Row {
                            visible: card.modelData === "shift"
                            spacing: 5
                            Repeater {
                                model: 5
                                Rectangle {
                                    required property int index
                                    objectName: "styleShiftSwatch_" + (index + 1)
                                    width: 16; height: 16; radius: 8
                                    color: panel.hueColor(view.values["shHue" + (index + 1)] ? view.values["shHue" + (index + 1)].value : 0)
                                    border.color: view.shiftSlot === index + 1 ? Style.strong : "transparent"
                                    border.width: 2
                                    MouseArea { anchors.fill: parent; onClicked: view.shiftSlot = parent.index + 1 }
                                }
                            }
                        }
                        Repeater {
                            model: card.modelData === "shift" ? ["shSat" + view.shiftSlot, "shHueShift" + view.shiftSlot, "shLum" + view.shiftSlot, "shWidth" + view.shiftSlot]
                                                              : (view.defs[card.modelData] ? view.defs[card.modelData].controls : [])
                            Control { required property string modelData; key: modelData; width: card.width - 12 }
                        }
                        // Look: the LUT it applies.
                        PButton {
                            visible: card.modelData === "look"
                            width: card.width - 12
                            text: view.stringOf("lookPath") !== "" ? view.stringOf("lookPath").split("/").pop() : qsTr("Choose a LUT…")
                            onClicked: lookMenu.popup()
                        }
                    }
                }
            }
            Text {
                visible: view.modules.length === 0
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("No modules. Add some with +, or swap in a preset.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
    }

    // One menu for every module card.
    property string menuModule: ""
    PMenu {
        id: moduleMenu
        PMenu {
            id: replaceMenu
            title: qsTr("Replace Module")
            Instantiator {
                model: view.order
                onObjectAdded: (index, object) => replaceMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => replaceMenu.removeItem(object)
                delegate: PMenuItem {
                    required property string modelData
                    text: view.defs[modelData].name
                    enabled: !view.modules.includes(modelData)
                    onTriggered: view.replaceModule(view.menuModule, modelData)
                }
            }
        }
        PMenuItem { text: qsTr("Move Left"); enabled: view.modules.indexOf(view.menuModule) > 0; onTriggered: { const i = view.modules.indexOf(view.menuModule); view.moveModule(i, i - 1) } }
        PMenuItem { text: qsTr("Move Right"); enabled: view.modules.indexOf(view.menuModule) < view.modules.length - 1; onTriggered: { const i = view.modules.indexOf(view.menuModule); view.moveModule(i, i + 1) } }
        PMenuItem { text: qsTr("Mute"); checkable: true; checked: view.muted(view.menuModule); onTriggered: view.mute(view.menuModule) }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Remove Module"); onTriggered: view.removeModule(view.menuModule) }
    }
    PMenu {
        id: lookMenu
        Instantiator {
            model: library.looks
            onObjectAdded: (index, object) => lookMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => lookMenu.removeItem(object)
            delegate: PMenuItem {
                required property var modelData
                text: modelData.name
                checkable: true; bullet: true
                checked: view.stringOf("lookPath") === modelData.path
                onTriggered: timeline.setString(view.targetId, view.op.index, "lookPath", modelData.path)
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("None"); onTriggered: timeline.setString(view.targetId, view.op.index, "lookPath", "") }
    }

    // A control: its name (click to pin or unpin), value and slider;
    // double-click the slider for the default.
    component Control: Column {
        id: control
        property string key
        readonly property var param: view.values[key] || null
        visible: param !== null
        spacing: 0
        Item {
            width: parent.width
            height: 15
            Text {
                text: control.param ? control.param.label : ""
                color: view.pins.includes(control.key) ? Style.accentInk : Style.textDim
                font.pixelSize: Style.small
                elide: Text.ElideRight
                width: parent.width - 44
                MouseArea { anchors.fill: parent; onClicked: view.togglePin(control.key) }
            }
            // Scrub it or click to type an exact value (it was text only).
            HotNumber {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                value: control.param ? control.param.value : 0
                from: control.param ? control.param.min : 0
                to: control.param ? control.param.max : 1
                decimals: control.param ? control.param.decimals : 1
                step: control.param ? Math.pow(10, -control.param.decimals) : 1
                suffix: control.param ? (control.param.suffix || "") : ""
                onEdited: (v) => view.setValue(control.key, Math.round(v * 1000) / 1000)
            }
        }
        PSlider {
            objectName: "styleSlider_" + control.key
            width: parent.width
            height: 16
            from: control.param ? control.param.min : 0
            to: control.param ? control.param.max : 1
            value: control.param ? control.param.value : 0
            resetValue: control.param ? control.param.defaultValue : NaN
            centered: control.param ? control.param.min < 0 : false
            onMoved: view.setValue(control.key, Math.round(value * 1000) / 1000)
        }
    }
}
