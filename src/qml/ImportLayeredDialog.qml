import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Import Layered File: a PSD with layers asks how to come in, as in
// Premiere. Merge All Layers is the flattened picture; Merged Layers the
// checked layers as one still; Individual Layers each checked layer as a
// still in a bin named after the file; Sequence the same bin plus a
// sequence of the document's size with each layer on its own track, the
// bottom layer on V1. Layer stills are the document's size, the layer where
// it sits in it. Several PSDs imported at once are asked about in turn.
PDialog {
    id: dialog
    objectName: "importLayeredDialog"
    title: qsTr("Import Layered File: %1").arg(fileName)
    width: 460
    property var queue: []            // [{path, bin}] waiting their turn
    property string path: ""
    property int bin: 0
    property var info: ({})
    property var layers: []           // top layer first, as Photoshop lists them
    property var checked: ({})        // layer index -> true
    readonly property string fileName: path.substring(path.lastIndexOf("/") + 1)
    readonly property var modes: ["document", "merged", "individual", "sequence"]
    property alias mode: modeBox.currentIndex

    function enqueue(file, targetBin) {
        queue = queue.concat([{ path: file, bin: targetBin }])
        if (!opened)
            next()
    }
    function next() {
        while (queue.length) {
            const item = queue[0]
            queue = queue.slice(1)
            const found = mediaPool.layeredFile(item.path)
            if (!found.valid) {
                // Not a PSD this reader takes: the flattened picture comes in.
                mediaPool.importLayered(item.path, "document", [], item.bin)
                continue
            }
            path = item.path
            bin = item.bin
            info = found
            layers = found.layers.slice().reverse()
            const on = {}
            for (const l of found.layers)
                if (l.visible)
                    on[l.index] = true
            checked = on
            open()
            return
        }
    }
    function setChecked(index, value) {
        const next = Object.assign({}, checked)
        if (value)
            next[index] = true
        else
            delete next[index]
        checked = next
    }
    function chosen() {
        return info.layers.filter(l => checked[l.index]).map(l => l.index)
    }
    // The indeterminate rate as a fraction (29.97 as 30000/1001).
    function rate() {
        const fps = Number(prefs.mediaIndeterminateFps) || 30
        for (const r of [[24000, 1001], [30000, 1001], [60000, 1001]])
            if (Math.abs(fps - r[0] / r[1]) < 0.002)
                return r
        return [Math.round(fps * 1000), 1000]
    }
    // The PSD decode, merges and PNG writes run on a worker; the stills (and
    // a sequence of them) come in with mediaPool.layeredImported.
    property var pendingModes: ({}) // source path -> mode, while its worker runs
    function accept() {
        const mode = modes[modeBox.currentIndex]
        const next = Object.assign({}, pendingModes)
        next[path] = mode
        pendingModes = next
        mediaPool.importLayeredLater(path, mode, chosen(), bin)
        close()
    }
    Connections {
        target: mediaPool
        function onLayeredImported(result) {
            const mode = dialog.pendingModes[result.source]
            if (mode === undefined)
                return
            const next = Object.assign({}, dialog.pendingModes)
            delete next[result.source]
            dialog.pendingModes = next
            dialog.placeImported(result, mode)
        }
    }
    function placeImported(result, mode) {
        if (result.error) {
            Ui.toast(result.error)
            return
        }
        if (mode === "sequence") {
            const paths = result.paths
            const r = rate()
            timeline.newSequence(result.name, result.width, result.height, r[0], r[1], Math.max(1, paths.length), 1)
            const video = timeline.tracks.filter(t => t.video).map(t => t.index).sort((a, b) => a - b)
            // The layers go on as one undo step (one per layer before).
            timeline.beginGesture()
            for (let i = 0; i < paths.length && i < video.length; ++i)
                timeline.placeMedia(paths[i], 0, video[i], false, -1, -1, 0, 1)
            timeline.endGesture()
        }
    }
    // However it closes (OK, Cancel, Escape, the title bar), the next
    // queued file comes up.
    onClosed: Qt.callLater(next)

    ColumnLayout {
        width: parent.width
        spacing: 10
        RowLayout {
            spacing: 8
            Text { text: qsTr("Import As:"); color: Style.text; font.pixelSize: Style.body }
            PComboBox {
                id: modeBox
                objectName: "layeredImportAs"
                Layout.fillWidth: true
                model: [qsTr("Merge All Layers"), qsTr("Merged Layers"), qsTr("Individual Layers"), qsTr("Sequence")]
            }
        }
        Text {
            Layout.fillWidth: true
            text: qsTr("%1 × %2 · %n layer(s)", "", dialog.layers.length).arg(dialog.info.width || 0).arg(dialog.info.height || 0)
            color: Style.textDim
            font.pixelSize: Style.small
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(260, Math.max(1, dialog.layers.length) * 26 + 8)
            color: Style.window
            border.color: Style.border
            radius: Style.radius
            opacity: modeBox.currentIndex === 0 ? 0.45 : 1
            ListView {
                id: list
                anchors.fill: parent
                anchors.margins: 4
                clip: true
                model: dialog.layers
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: PScrollBar {}
                delegate: PCheckBox {
                    required property var modelData
                    width: list.width
                    enabled: modeBox.currentIndex !== 0
                    text: (modelData.folder ? modelData.folder + " / " : "") + modelData.name
                    checked: dialog.checked[modelData.index] === true
                    onToggled: dialog.setChecked(modelData.index, checked)
                }
            }
        }
        RowLayout {
            spacing: 8
            enabled: modeBox.currentIndex !== 0
            PButton { text: qsTr("Select All"); onClicked: { const on = {}; for (const l of dialog.layers) on[l.index] = true; dialog.checked = on } }
            PButton { text: qsTr("Select None"); onClicked: dialog.checked = ({}) }
            Item { Layout.fillWidth: true }
        }
        Text {
            Layout.fillWidth: true
            text: qsTr("Footage Dimensions: Document Size. Each layer keeps its place on the canvas, transparent around it.")
            color: Style.textDim
            font.pixelSize: Style.small
            wrapMode: Text.WordWrap
            visible: modeBox.currentIndex !== 0
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            objectName: "layeredImportOk"
            text: qsTr("OK")
            primary: true
            enabled: modeBox.currentIndex === 0 || dialog.chosen().length > 0
            onClicked: dialog.accept()
        }
    ]
    Connections {
        target: mediaPool
        function onLayeredFileImport(file, targetBin) { dialog.enqueue(file, targetBin) }
    }
}
