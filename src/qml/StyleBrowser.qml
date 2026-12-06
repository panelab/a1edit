import QtQuick
import QtQuick.Controls.Basic
import A1Edit

// Color Mode's Style Browser: Style Presets by category and the Modules
// one by one. Clicking a preset previews it in the monitor (the operation
// takes it at once, as one undo step); OK keeps it, Cancel takes it back.
// Shift-click picks several modules to add together. Opened to add a new
// Style operation ("add"), to replace a style's modules ("swap") or to add
// to them ("append").
Popup {
    id: browser
    objectName: "styleBrowser"
    width: 460
    height: 360
    padding: 10
    modal: false
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle { color: Style.menu; radius: Style.menuRadius; border.color: Style.menuRim }

    property var panel
    property string mode: "add"   // add, swap, append
    property string level: "clip"
    property int tab: 0           // 0 presets, 1 modules
    property var pickedModules: []
    property string previewName: ""
    property bool previewed: false
    property int startHistory: 0

    // Built-in presets: modules and the values they move.
    readonly property var builtIn: [
        { category: qsTr("Film"), name: qsTr("Print Film"), modules: "film,cc", values: { filmPrint: 0.8, filmStrength: 0.9, ccSaturation: 0.95 } },
        { category: qsTr("Film"), name: qsTr("Soft Negative"), modules: "film,kit", values: { filmNegative: 0.9, kitCompression: 0.3 } },
        { category: qsTr("Film"), name: qsTr("Halation Glow"), modules: "film,flare", values: { filmPrint: 0.5, flAmount: 0.35, flHiBalance: 0.6 } },
        { category: qsTr("Cinematic"), name: qsTr("Teal and Orange"), modules: "shift,cc,film", values: { shHueShift3: -15, shSat3: 0.3, shSat2: 0.25, ccContrast: 1.12, filmPrint: 0.4 } },
        { category: qsTr("Cinematic"), name: qsTr("Night Blue"), modules: "cc,kit,vig", values: { ccTemperature: -0.45, ccExposure: -0.4, kitShadows: -0.2, vigAmount: -0.4 } },
        { category: qsTr("Cinematic"), name: qsTr("Bleach Bypass"), modules: "cc,kit", values: { ccSaturation: 0.45, ccContrast: 1.35, kitHighlights: 0.1 } },
        { category: qsTr("Vintage"), name: qsTr("Faded Print"), modules: "kit,film,vib", values: { kitRange: -0.8, filmPrint: 0.5, vibAmount: 35 } },
        { category: qsTr("Vintage"), name: qsTr("Warm Seventies"), modules: "cc,flare,vig", values: { ccTemperature: 0.4, ccTint: 0.1, flAmount: 0.25, vigAmount: -0.3 } },
        { category: qsTr("Black & White"), name: qsTr("Classic Mono"), modules: "cc,kit", values: { ccSaturation: 0, ccContrast: 1.15 } },
        { category: qsTr("Black & White"), name: qsTr("High Contrast Mono"), modules: "cc,kit,vig", values: { ccSaturation: 0, ccContrast: 1.5, kitShadows: -0.15, vigAmount: -0.35 } },
        { category: qsTr("Portrait"), name: qsTr("Warm Skin"), modules: "shift,mid,vib", values: { shSat2: 0.12, shLum2: 0.1, midComp: 0.15, vibAmount: 60 } },
        { category: qsTr("Natural"), name: qsTr("Gentle Pop"), modules: "vib,mid,detail", values: { vibAmount: 70, midSlope: 1.15, dtTexture: 0.2 } }
    ]
    readonly property var presets: builtIn.concat(library.stylePresets.map(p => ({ category: p.category || qsTr("My Styles"), name: p.name, modules: p.modules,
                                                                                    values: p.values || {}, lookPath: p.lookPath || "", path: p.path })))
    readonly property var categories: { const list = []; for (const p of presets) if (!list.includes(p.category)) list.push(p.category); return list }
    property string category: ""
    readonly property string shownCategory: category !== "" && categories.includes(category) ? category : (categories[0] || "")
    readonly property var moduleIds: ["cc", "shift", "kit", "detail", "film", "flare", "mid", "vib", "vig", "look"]
    readonly property var moduleNames: ({ cc: qsTr("Color & Contrast"), shift: qsTr("Color Shift"), kit: qsTr("Contrast Kit"), detail: qsTr("Detail"),
                                          film: qsTr("Film Color"), flare: qsTr("Flare"), mid: qsTr("Midtones"), vib: qsTr("Variable Vibrance"),
                                          vig: qsTr("Vignette"), look: qsTr("Look (LUT)") })

    function openFor(how, which) {
        mode = how
        level = which
        previewed = false
        previewName = ""
        pickedModules = []
        startHistory = timeline.historyIndex
        browserIndex = -1
        accepted = false
        open()
    }
    // The Style operation a preset goes into: the current one, or a new
    // one made by the first preview.
    // Where the undo stack stood after the browser's own last edit: Cancel
    // takes previews back only while nothing else was done since (the
    // popup isn't modal), and a new preview replaces the last one rather
    // than stacking an undo step per preset tried.
    property int browserIndex: -1
    property bool accepted: false
    function target() {
        if (mode === "add" && !previewed) {
            panel.addStyle(level, {})
            previewed = true
            browserIndex = timeline.historyIndex
        }
        return panel.current && panel.current.type === "colorStyle" ? panel.current : null
    }
    function preview(p) {
        const op = target()
        if (!op)
            return
        if (previewName !== "" && timeline.historyIndex === browserIndex && timeline.undoText === qsTr("Preview Style"))
            timeline.undo()
        previewName = p.name
        previewed = true
        panel.styleView.apply(p, mode === "append", qsTr("Preview Style"))
        browserIndex = timeline.historyIndex
    }
    function addModules() {
        const op = target()
        if (!op || pickedModules.length === 0)
            return
        previewed = true
        if (mode === "swap")
            panel.styleView.setModules(pickedModules)
        else
            panel.styleView.addModules(pickedModules)
        accepted = true
        close()
    }
    function cancel() {
        takeBack()
        accepted = true // nothing more to take back on close
        close()
    }
    // Back to before the browser opened, if the browser's edits are still
    // the newest; an edit made meanwhile elsewhere isn't undone.
    function takeBack() {
        if (previewed && timeline.historyIndex === browserIndex)
            while (timeline.historyIndex > startHistory && timeline.canUndo)
                timeline.undo()
        previewed = false
    }
    // Escape or a click outside is a Cancel, as the header says.
    onClosed: if (!accepted) takeBack()

    Column {
        anchors.fill: parent
        spacing: 8
        Row {
            spacing: 4
            Repeater {
                model: [qsTr("Style Presets"), qsTr("Modules")]
                Rectangle {
                    required property int index
                    required property string modelData
                    objectName: "styleBrowserTab_" + index
                    width: tabText.width + 20; height: 22; radius: 3
                    color: browser.tab === index ? Style.gray(0.27) : tabMouse.containsMouse ? Style.hover : "transparent"
                    Text { id: tabText; anchors.centerIn: parent; text: parent.modelData; color: browser.tab === parent.index ? Style.strong : Style.textDim; font.pixelSize: Style.body }
                    MouseArea { id: tabMouse; anchors.fill: parent; hoverEnabled: true; onClicked: browser.tab = parent.index }
                }
            }
        }
        // Presets: categories down the left, the category's presets on the right.
        Row {
            visible: browser.tab === 0
            width: parent.width
            height: parent.height - 70
            spacing: 8
            ListView {
                width: 130; height: parent.height
                clip: true
                model: browser.categories
                delegate: Rectangle {
                    required property string modelData
                    width: 130; height: 22; radius: 3
                    color: browser.shownCategory === modelData ? Style.gray(0.27) : "transparent"
                    Text { x: 6; anchors.verticalCenter: parent.verticalCenter; text: parent.modelData; color: Style.text; font.pixelSize: Style.body }
                    MouseArea { anchors.fill: parent; onClicked: browser.category = parent.modelData }
                }
            }
            ListView {
                id: presetList
                width: parent.width - 138; height: parent.height
                clip: true
                model: browser.presets.filter(p => p.category === browser.shownCategory)
                delegate: Rectangle {
                    required property var modelData
                    objectName: "stylePreset_" + modelData.name
                    width: presetList.width; height: 24; radius: 3
                    color: browser.previewName === modelData.name ? Style.selection : presetMouse.containsMouse ? Style.hover : "transparent"
                    Text { x: 6; anchors.verticalCenter: parent.verticalCenter; text: parent.modelData.name; color: Style.text; font.pixelSize: Style.body }
                    Text {
                        anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                        text: (parent.modelData.modules || "").split(",").map(m => browser.moduleNames[m] || m).join(", ")
                        color: Style.textFaint; font.pixelSize: Style.small
                        width: Math.min(implicitWidth, presetList.width * 0.55); elide: Text.ElideRight
                    }
                    MouseArea {
                        id: presetMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (e) => {
                            if (e.button === Qt.RightButton && parent.modelData.path) {
                                browser.menuPreset = parent.modelData
                                presetMenu.popup()
                            } else {
                                browser.preview(parent.modelData)
                            }
                        }
                        onDoubleClicked: { browser.preview(parent.modelData); browser.accepted = true; browser.close() }
                    }
                }
            }
        }
        // Modules: Shift- or Ctrl-click to pick several.
        Flow {
            visible: browser.tab === 1
            width: parent.width
            height: parent.height - 70
            spacing: 6
            Repeater {
                model: browser.moduleIds
                Rectangle {
                    required property string modelData
                    objectName: "styleModuleChoice_" + modelData
                    readonly property bool on: browser.pickedModules.includes(modelData)
                    width: 135; height: 40; radius: 4
                    color: on ? Style.selection : moduleMouse.containsMouse ? Style.hover : Style.gray(0.19)
                    border.color: on ? Style.accent : "transparent"
                    Text { anchors.centerIn: parent; text: browser.moduleNames[parent.modelData]; color: Style.text; font.pixelSize: Style.body }
                    MouseArea {
                        id: moduleMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: (e) => {
                            const m = parent.modelData
                            if (e.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                                browser.pickedModules = parent.on ? browser.pickedModules.filter(x => x !== m) : browser.pickedModules.concat([m])
                            else
                                browser.pickedModules = [m]
                        }
                        onDoubleClicked: { browser.pickedModules = [parent.modelData]; browser.addModules() }
                    }
                }
            }
        }
        Row {
            anchors.right: parent.right
            spacing: 6
            PButton { text: qsTr("Manage Presets…"); visible: browser.tab === 0; onClicked: library.revealStylePresets() }
            PButton { objectName: "styleBrowserCancel"; text: qsTr("Cancel"); onClicked: browser.cancel() }
            PButton {
                objectName: "styleBrowserOk"
                text: browser.tab === 1 ? qsTr("Add") : qsTr("OK")
                onClicked: { if (browser.tab === 1) browser.addModules(); else { browser.accepted = true; browser.close() } }
            }
        }
    }
    property var menuPreset: null
    PMenu {
        id: presetMenu
        PMenuItem { text: qsTr("Rename…"); onTriggered: prompt.ask(qsTr("Rename Style Preset"), browser.menuPreset.name, (n) => library.renameStylePreset(browser.menuPreset.path, n)) }
        PMenuItem {
            text: qsTr("Delete")
            onTriggered: {
                const p = browser.menuPreset || {}
                confirm.ask(qsTr("Delete style “%1”?").arg(p.name || ""), qsTr("This can't be undone."), qsTr("Delete"), () => library.deleteStylePreset(p.path))
            }
        }
    }
}
