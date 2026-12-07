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
    width: 700
    height: 480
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
        { category: qsTr("Natural"), name: qsTr("Gentle Pop"), modules: "vib,mid,detail", values: { vibAmount: 70, midSlope: 1.15, dtTexture: 0.2 } },
        // More of each, all from the same modules (values inside their ranges).
        { category: qsTr("Film"), name: qsTr("Kodak-style Warm Print"), modules: "film,cc,kit", values: { filmPrint: 0.7, ccTemperature: 0.18, ccSaturation: 1.08, kitHighlights: -0.15 } },
        { category: qsTr("Film"), name: qsTr("Cool Fuji-style Print"), modules: "film,cc,shift", values: { filmPrint: 0.65, ccTemperature: -0.12, ccTint: -0.06, shSat3: 0.15 } },
        { category: qsTr("Film"), name: qsTr("Dense Negative"), modules: "film,kit,mid", values: { filmNegative: 1, filmStrength: 0.85, kitShadows: -0.2, midSlope: 1.1 } },
        { category: qsTr("Film"), name: qsTr("Pushed Stock"), modules: "film,cc,detail", values: { filmNegative: 0.6, ccContrast: 1.3, ccSaturation: 1.15, dtTexture: 0.35 } },
        { category: qsTr("Film"), name: qsTr("Soft Bloom"), modules: "film,flare,kit", values: { filmPrint: 0.4, flAmount: 0.5, flHiProtect: 0.3, kitCompression: 0.25 } },
        { category: qsTr("Cinematic"), name: qsTr("Blockbuster"), modules: "cc,shift,kit,vig", values: { ccContrast: 1.2, shHueShift3: -10, shSat3: 0.4, shSat2: 0.3, kitShadows: -0.1, vigAmount: -0.25 } },
        { category: qsTr("Cinematic"), name: qsTr("Cold Steel"), modules: "cc,kit,vig", values: { ccTemperature: -0.3, ccSaturation: 0.8, ccContrast: 1.2, kitHighlights: -0.1, vigAmount: -0.3 } },
        { category: qsTr("Cinematic"), name: qsTr("Golden Hour"), modules: "cc,flare,vib", values: { ccTemperature: 0.35, ccTint: 0.05, ccExposure: 0.15, flAmount: 0.3, flHiBalance: 0.5, vibAmount: 60 } },
        { category: qsTr("Cinematic"), name: qsTr("Day for Night"), modules: "cc,kit,vig", values: { ccExposure: -1.2, ccTemperature: -0.55, ccSaturation: 0.6, kitHighlights: -0.4, vigAmount: -0.5 } },
        { category: qsTr("Cinematic"), name: qsTr("Noir"), modules: "cc,kit,vig", values: { ccSaturation: 0, ccContrast: 1.45, kitShadows: -0.3, kitHighlights: 0.15, vigAmount: -0.55, vigFeather: 0.7 } },
        { category: qsTr("Cinematic"), name: qsTr("Desert Heat"), modules: "cc,shift,mid", values: { ccTemperature: 0.45, ccSaturation: 0.9, shSat2: 0.2, midSlope: 1.2, midComp: 0.1 } },
        { category: qsTr("Cinematic"), name: qsTr("Moody Green"), modules: "cc,shift,kit", values: { ccTint: -0.18, ccSaturation: 0.85, ccContrast: 1.15, shSat4: 0.2, kitShadows: -0.15 } },
        { category: qsTr("Vintage"), name: qsTr("Sepia Tone"), modules: "cc,kit,vig", values: { ccSaturation: 0.25, ccTemperature: 0.6, ccTint: 0.08, kitRange: -0.3, vigAmount: -0.3 } },
        { category: qsTr("Vintage"), name: qsTr("Old Postcard"), modules: "cc,kit,film,vig", values: { ccSaturation: 0.7, ccTemperature: 0.25, kitRange: -0.6, filmPrint: 0.35, vigAmount: -0.2 } },
        { category: qsTr("Vintage"), name: qsTr("Cross Process"), modules: "cc,shift,kit", values: { ccTint: -0.2, ccTemperature: 0.2, ccContrast: 1.25, shHueShift4: 20, shSat4: 0.3, kitHighlights: 0.2 } },
        { category: qsTr("Vintage"), name: qsTr("Washed Eighties"), modules: "kit,cc,flare", values: { kitRange: -0.5, kitCompression: 0.3, ccSaturation: 1.1, ccTint: 0.08, flAmount: 0.2 } },
        { category: qsTr("Vintage"), name: qsTr("Super 8"), modules: "film,cc,vig,detail", values: { filmPrint: 0.6, ccTemperature: 0.3, ccSaturation: 1.15, vigAmount: -0.6, vigFeather: 0.8, dtSharpness: -0.3 } },
        { category: qsTr("Black & White"), name: qsTr("Soft Mono"), modules: "cc,kit", values: { ccSaturation: 0, ccContrast: 0.9, kitCompression: 0.35, kitRange: -0.2 } },
        { category: qsTr("Black & White"), name: qsTr("Silver Print"), modules: "cc,kit,detail", values: { ccSaturation: 0, ccContrast: 1.25, kitHighlights: 0.15, dtTexture: 0.3 } },
        { category: qsTr("Black & White"), name: qsTr("Warm Mono"), modules: "cc,kit", values: { ccSaturation: 0.08, ccTemperature: 0.7, ccContrast: 1.2 } },
        { category: qsTr("Black & White"), name: qsTr("Cool Mono"), modules: "cc,kit", values: { ccSaturation: 0.08, ccTemperature: -0.7, ccContrast: 1.2 } },
        { category: qsTr("Black & White"), name: qsTr("Low Key"), modules: "cc,kit,vig", values: { ccSaturation: 0, ccExposure: -0.5, ccContrast: 1.3, kitShadows: -0.35, vigAmount: -0.45 } },
        { category: qsTr("Portrait"), name: qsTr("Soft Skin"), modules: "detail,mid,vib", values: { dtTexture: -0.35, midComp: 0.12, midSlope: 0.95, vibAmount: 55 } },
        { category: qsTr("Portrait"), name: qsTr("Bright and Airy"), modules: "cc,kit,vib", values: { ccExposure: 0.35, ccContrast: 0.92, kitShadows: 0.25, kitCompression: 0.2, vibAmount: 60 } },
        { category: qsTr("Portrait"), name: qsTr("Studio Contrast"), modules: "cc,mid,detail,vig", values: { ccContrast: 1.18, midSlope: 1.1, dtSharpness: 0.25, vigAmount: -0.2 } },
        { category: qsTr("Portrait"), name: qsTr("Cool Editorial"), modules: "cc,shift,kit", values: { ccTemperature: -0.15, ccSaturation: 0.88, shSat2: 0.1, kitHighlights: -0.1, ccContrast: 1.1 } },
        { category: qsTr("Portrait"), name: qsTr("Sunlit"), modules: "cc,flare,vib", values: { ccTemperature: 0.22, ccExposure: 0.2, flAmount: 0.2, flHiBalance: 0.4, vibAmount: 65 } },
        { category: qsTr("Natural"), name: qsTr("Clean Punch"), modules: "cc,vib,detail", values: { ccContrast: 1.1, vibAmount: 65, dtSharpness: 0.2 } },
        { category: qsTr("Natural"), name: qsTr("Landscape"), modules: "shift,vib,detail,kit", values: { shSat4: 0.2, shSat5: 0.25, vibAmount: 70, dtTexture: 0.3, kitHighlights: -0.15 } },
        { category: qsTr("Natural"), name: qsTr("Overcast Lift"), modules: "cc,kit,vib", values: { ccExposure: 0.25, ccTemperature: 0.1, kitShadows: 0.2, vibAmount: 62 } },
        { category: qsTr("Natural"), name: qsTr("Recover Highlights"), modules: "kit,mid", values: { kitHighlights: -0.45, kitCompression: 0.3, midComp: 0.05 } },
        { category: qsTr("Natural"), name: qsTr("Open Shadows"), modules: "kit,mid", values: { kitShadows: 0.4, kitCompression: 0.25, midComp: 0.08 } },
        { category: qsTr("Natural"), name: qsTr("Neutral Matte"), modules: "kit,cc", values: { kitRange: -0.35, ccContrast: 0.95, ccSaturation: 0.95 } },
        { category: qsTr("Stylized"), name: qsTr("Matrix Green"), modules: "cc,shift,kit", values: { ccTint: -0.35, ccSaturation: 0.75, ccContrast: 1.25, kitShadows: -0.15 } },
        { category: qsTr("Stylized"), name: qsTr("Neon Night"), modules: "cc,shift,vib,vig", values: { ccTemperature: -0.2, ccTint: 0.25, ccSaturation: 1.35, vibAmount: 80, vigAmount: -0.35 } },
        { category: qsTr("Stylized"), name: qsTr("Bleached Gold"), modules: "cc,kit,flare", values: { ccSaturation: 0.55, ccTemperature: 0.4, ccContrast: 1.3, flAmount: 0.15 } },
        { category: qsTr("Stylized"), name: qsTr("Blue Ice"), modules: "cc,kit,detail", values: { ccTemperature: -0.6, ccSaturation: 0.7, ccContrast: 1.15, dtSharpness: 0.2 } },
        { category: qsTr("Stylized"), name: qsTr("Dream Haze"), modules: "flare,detail,kit,cc", values: { flAmount: 0.6, dtTexture: -0.5, kitCompression: 0.4, ccSaturation: 1.1 } },
        { category: qsTr("Stylized"), name: qsTr("Hard Grit"), modules: "cc,detail,kit,vig", values: { ccSaturation: 0.7, ccContrast: 1.4, dtTexture: 0.7, dtSharpness: 0.4, vigAmount: -0.4 } }
    ]
    readonly property var presets: builtIn.concat(library.stylePresets.map(p => ({ category: p.category || qsTr("My Styles"), name: p.name, modules: p.modules,
                                                                                    values: p.values || {}, lookPath: p.lookPath || "", path: p.path })))
    readonly property var categories: { const list = []; for (const p of presets) if (!list.includes(p.category)) list.push(p.category); return list }
    property string category: ""
    // "*" is All; a search looks through every category.
    readonly property string shownCategory: category === "*" ? "*" : category !== "" && categories.includes(category) ? category : (categories[0] || "")
    property string query: ""
    readonly property string needle: query.trim().toLowerCase()
    function modulesText(p) { return (p.modules || "").split(",").map(m => moduleNames[m] || m).join(", ") }
    readonly property var shownPresets: needle !== ""
        ? presets.filter(p => p.name.toLowerCase().indexOf(needle) >= 0 || p.category.toLowerCase().indexOf(needle) >= 0
                              || modulesText(p).toLowerCase().indexOf(needle) >= 0)
        : shownCategory === "*" ? presets : presets.filter(p => p.category === shownCategory)
    function countIn(c) { return c === "*" ? presets.length : presets.filter(p => p.category === c).length }
    // Up and Down try the one before or after, as a click on it would.
    function step(by) {
        const list = shownPresets
        if (list.length === 0)
            return
        const at = list.findIndex(p => p.name === previewName)
        const next = at < 0 ? (by > 0 ? 0 : list.length - 1) : Math.max(0, Math.min(list.length - 1, at + by))
        if (next !== at) {
            preview(list[next])
            presetList.positionViewAtIndex(next, ListView.Contain)
        }
    }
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
        query = ""
        open()
        Qt.callLater(() => searchField.forceActiveFocus())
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
        Item {
            width: parent.width
            height: 24
            // Search every category by name, category or module; Up and
            // Down try the presets one after another, Enter keeps the one
            // on show, Escape cancels.
            PTextField {
                id: searchField
                objectName: "styleBrowserSearch"
                visible: browser.tab === 0
                anchors.right: parent.right
                width: 220
                height: 24
                placeholderText: qsTr("Search presets")
                text: browser.query
                onTextEdited: browser.query = text
                Keys.onDownPressed: browser.step(1)
                Keys.onUpPressed: browser.step(-1)
                onAccepted: { if (browser.previewName === "" && browser.shownPresets.length > 0) browser.preview(browser.shownPresets[0]); browser.accepted = true; browser.close() }
            }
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
        }
        // Presets: categories down the left, the category's presets on the right.
        Row {
            visible: browser.tab === 0
            width: parent.width
            height: parent.height - 76
            spacing: 8
            ListView {
                id: categoryList
                width: 160; height: parent.height
                clip: true
                model: ["*"].concat(browser.categories)
                delegate: Rectangle {
                    required property string modelData
                    objectName: "styleCategory_" + modelData
                    readonly property bool picked: browser.needle === "" && browser.shownCategory === modelData
                    width: categoryList.width; height: 26; radius: 4
                    color: picked ? Style.gray(0.27) : categoryMouse.containsMouse ? Style.hover : "transparent"
                    Text { x: 8; anchors.verticalCenter: parent.verticalCenter; text: parent.modelData === "*" ? qsTr("All") : parent.modelData; color: parent.picked ? Style.strong : Style.text; font.pixelSize: Style.body }
                    Text { anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter } text: browser.countIn(parent.modelData); color: Style.textFaint; font.pixelSize: Style.small }
                    MouseArea { id: categoryMouse; anchors.fill: parent; hoverEnabled: true; onClicked: { browser.query = ""; browser.category = parent.modelData } }
                }
            }
            Rectangle { width: 1; height: parent.height; color: Style.menuSeparator }
            ListView {
                id: presetList
                width: parent.width - 160 - 1 - 16; height: parent.height
                clip: true
                spacing: 2
                model: browser.shownPresets
                ScrollBar.vertical: PScrollBar {}
                Text {
                    visible: presetList.count === 0
                    anchors.centerIn: parent
                    text: qsTr("No preset matches “%1”.").arg(browser.query.trim())
                    color: Style.textFaint
                    font.pixelSize: Style.body
                }
                delegate: Rectangle {
                    required property var modelData
                    objectName: "stylePreset_" + modelData.name
                    readonly property bool shown: browser.previewName === modelData.name
                    width: presetList.width - 10; height: 40; radius: 4
                    color: shown ? Style.selection : presetMouse.containsMouse ? Style.hover : "transparent"
                    // On show in the monitor.
                    Rectangle { visible: parent.shown; width: 3; height: parent.height - 10; y: 5; radius: 1.5; color: Style.accent }
                    Text { x: 12; y: 5; width: parent.width - 24; text: parent.modelData.name; color: Style.strong; font.pixelSize: Style.body + 1; elide: Text.ElideRight }
                    Text {
                        x: 12; y: 22; width: parent.width - 24
                        // The category too while they are mixed (All, a search).
                        text: (browser.needle !== "" || browser.shownCategory === "*" ? parent.modelData.category + "  ·  " : "") + browser.modulesText(parent.modelData)
                        color: Style.textFaint; font.pixelSize: Style.small
                        elide: Text.ElideRight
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
            height: parent.height - 76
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
        Item {
            width: parent.width
            height: 28
            Text {
                visible: browser.tab === 0
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - buttons.width - 12
                text: browser.previewName !== "" ? qsTr("Showing “%1”. OK keeps it, Cancel takes it back.").arg(browser.previewName)
                                                 : qsTr("Click a preset to try it on the picture; double-click to keep it.")
                color: Style.textDim
                font.pixelSize: Style.small
                elide: Text.ElideRight
            }
            Row {
                id: buttons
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
