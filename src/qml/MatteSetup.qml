import QtQuick
import QtQuick.Layouts

// Remove Background's setup rows in Effect Controls, above its numbers:
// the subject brushes (Select Subject and Exclude, with the brush size),
// clearing a frame's strokes, the clean plate, the smart key, the
// analysis' progress and baking the cut-out to ProRes 4444.
Column {
    id: setup
    objectName: "matteSetup"
    property int clipId
    property int effectIndex
    property var fx: ({})
    property real leftWidth: 300
    readonly property int method: {
        const m = (fx.params || []).find(p => p.key === "method")
        return m ? Math.round(m.value) : 0
    }
    readonly property bool hasSubject: ((fx.strings || []).find(s => s.key === "strokes") || {}).value ? true : false
    // The picking methods: brush strokes (0) and AI Clicked Object (5).
    readonly property bool picks: method === 0 || method === 5
    // The AI model the method needs ("" for none), and whether it's here;
    // re-read when models are downloaded or removed.
    readonly property string model: matteTool.methodModel(method)
    readonly property var modelInfo: (aiModels.models || []).find(m => m.id === setup.model) || null
    readonly property bool modelReady: model === "" || (modelInfo !== null && modelInfo.installed && aiModels.runtimeReady)
    readonly property bool hasPlate: ((fx.strings || []).find(s => s.key === "plate") || {}).value ? true : false
    // The baked ProRes 4444 cut-out: none, baking, ready, stale or failed;
    // read again whenever the effect or the bake changes.
    // (Not on every progress tick: it looks at the disk.)
    readonly property string bakeState: {
        setup.fx
        matteTool.bakeRevision // a bake started, ended or failed (not its progress ticks)
        return matteTool.bakeState(clipId)
    }
    // Strokes on the frame under the playhead, refreshed as the effect
    // changes; held while playing (it parses every keyed frame's strokes).
    readonly property int frameStrokes: {
        setup.fx
        if (program.playing)
            return heldStrokes
        return matteTool.strokeCount(clipId, program.position)
    }
    property int heldStrokes: 0
    onFrameStrokesChanged: heldStrokes = frameStrokes
    width: leftWidth
    spacing: 2
    topPadding: 2
    bottomPadding: 2

    // The columns of every other Effect Controls row: names at 52,
    // values at 164.
    component Label: Text {
        Layout.preferredWidth: 106
        color: Style.text
        font.pixelSize: Style.body + 1
        elide: Text.ElideRight
    }

    RowLayout {
        width: setup.leftWidth
        height: 26
        spacing: 6
        Item { Layout.preferredWidth: 46 }
        Label { text: setup.picks ? qsTr("Subject") : setup.method === 1 ? qsTr("Clean Plate") : qsTr("Model") }
        IconButton {
            objectName: "matteInclude"
            visible: setup.picks
            icon: "objectMask"
            iconSize: 14
            checked: Ui.tool === "matteInclude"
            tip: qsTr("Select Subject: click or paint the subject in the Program Monitor (Alt paints backdrop)")
            onClicked: Ui.tool = checked ? "select" : "matteInclude"
        }
        IconButton {
            objectName: "matteExclude"
            visible: setup.picks
            icon: "pencil"
            iconSize: 14
            tint: Style.danger
            checked: Ui.tool === "matteExclude"
            tip: qsTr("Exclude: paint what is not the subject")
            onClicked: Ui.tool = checked ? "select" : "matteExclude"
        }
        HotNumber {
            objectName: "matteBrushSize"
            visible: setup.picks
            value: prefs.matteBrushSize || 2
            from: 0.2
            to: 20
            step: 0.1
            decimals: 1
            suffix: " %"
            onEdited: (v) => prefs.set("matteBrushSize", v)
        }
        IconButton {
            visible: setup.picks && setup.frameStrokes > 0
            icon: "trash"
            iconSize: 12
            tip: qsTr("Clear this frame's strokes (%1)").arg(setup.frameStrokes)
            onClicked: matteTool.clearStrokes(setup.clipId, program.position, false)
        }
        // The AI methods' model: its name, or a button to get it.
        Text {
            visible: setup.model !== "" && !setup.picks
            Layout.fillWidth: true
            color: Style.textDim
            font.pixelSize: Style.small
            elide: Text.ElideRight
            text: setup.modelInfo ? setup.modelInfo.name : ""
        }
        PButton {
            objectName: "matteGetModel"
            visible: setup.model !== "" && !setup.modelReady
            compact: true
            implicitHeight: 20
            enabled: !(setup.modelInfo && setup.modelInfo.downloading)
            text: setup.modelInfo && setup.modelInfo.downloading ? qsTr("Downloading %1%").arg(Math.round((aiModels.progress[setup.model] || 0) * 100))
                : qsTr("Download (%1)").arg(aiModels.sizeText(setup.model))
            onClicked: aiModels.install(setup.model)
            PTip {
                visible: parent.hovered
                text: setup.modelInfo ? setup.modelInfo.purpose + "\n" + qsTr("License: %1").arg(setup.modelInfo.license) : ""
            }
        }
        PButton {
            objectName: "matteSetPlate"
            visible: setup.method === 1
            compact: true
            implicitHeight: 20
            text: setup.hasPlate ? qsTr("Use This Frame") : qsTr("Set to This Frame")
            onClicked: matteTool.setCleanPlate(setup.clipId, program.position)
        }
        Item { Layout.fillWidth: true }
    }

    RowLayout {
        width: setup.leftWidth
        height: 26
        spacing: 6
        Item { Layout.preferredWidth: 46 }
        Label { text: qsTr("Analysis") }
        Text {
            objectName: "matteStatus"
            Layout.fillWidth: true
            Layout.rightMargin: 10
            color: Style.textDim
            font.pixelSize: Style.small
            elide: Text.ElideRight
            text: !setup.modelReady ? qsTr("Download the model to use this method")
                : matteTool.busy ? qsTr("Analyzing in background (%1%)").arg(Math.round(matteTool.progress * 100))
                : setup.picks ? (setup.hasSubject ? qsTr("Subject selected") : qsTr("Click the subject in the Program Monitor"))
                : setup.method === 1 ? (setup.hasPlate ? qsTr("Clean plate set") : qsTr("Go to a frame without the subject and set it"))
                : qsTr("Cut out by AI, analyzed in the background")
        }
    }

    // Its actions under the name column, wrapping in a narrow pane rather
    // than running into the keyframe lanes.
    Flow {
        x: 52
        width: setup.leftWidth - 52 - 10
        spacing: 6
        bottomPadding: 2
        PButton {
            objectName: "matteSmartKey"
            compact: true
            implicitHeight: 20
            text: qsTr("Smart Key")
            onClicked: matteTool.smartKey(setup.clipId, program.position)
            PTip { visible: parent.hovered; text: qsTr("Sample the backdrop here and add Ultra Key tuned to it, for green and blue screens") }
        }
        PButton {
            objectName: "matteBake"
            compact: true
            implicitHeight: 20
            enabled: !matteTool.baking && setup.modelReady && (setup.picks ? setup.hasSubject : setup.method === 1 ? setup.hasPlate : true)
                     && setup.bakeState !== "ready"
            text: setup.bakeState === "baking" ? qsTr("Baking %1%").arg(Math.round(matteTool.bakeProgress * 100))
                : setup.bakeState === "ready" ? qsTr("Baked")
                : setup.bakeState === "stale" ? qsTr("Bake Again")
                : qsTr("Bake")
            onClicked: matteTool.bakeClip(setup.clipId)
            PTip {
                visible: parent.hovered
                text: setup.bakeState === "ready" ? qsTr("Playback reads the cut-out from its ProRes 4444 file")
                    : setup.bakeState === "stale" ? qsTr("The matte changed since it was baked; it is worked out live until baked again")
                    : setup.bakeState === "failed" ? qsTr("Baking failed; try again")
                    : qsTr("Write the cut-out to a ProRes 4444 file with alpha once, so it plays back in real time")
            }
        }
        PButton {
            objectName: "matteExportAlpha"
            compact: true
            implicitHeight: 20
            text: qsTr("Export Alpha")
            // ProRes 4444 with its alpha channel, the background left clear.
            onClicked: {
                const exportDialog = win.exportDlg()
                exportDialog.open()
                exportDialog.presetId = "prores_4444"
                exportDialog.set("alpha", true)
                const caps = exporter.capabilities("prores_4444")
                if (caps.alphaNeedsProfile)
                    exportDialog.set("profile", caps.alphaNeedsProfile)
            }
            PTip { visible: parent.hovered; text: qsTr("Export the cut-out with transparency (set Background to Transparent)") }
        }
        IconButton {
            visible: setup.picks && setup.hasSubject
            height: 20
            icon: "trash"
            iconSize: 12
            tip: qsTr("Clear the subject on every frame")
            // Every stroke on every frame: asked first.
            onClicked: {
                const id = setup.clipId
                confirm.ask(qsTr("Clear the subject on every frame?"), qsTr("Every brush stroke on every frame goes (Undo brings them back)."), qsTr("Clear"),
                            () => matteTool.clearStrokes(id, program.position, true))
            }
        }
    }
}
