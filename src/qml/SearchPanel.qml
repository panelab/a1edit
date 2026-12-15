import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import A1Edit
Rectangle {
    id: panel; color: Style.panel
    property string query: ""
    property int scope: 0
    readonly property var scopes: [qsTr("Everything"), qsTr("Visuals"), qsTr("Audio"), qsTr("Metadata"), qsTr("Text")]
    property var markerColorsOn: []
    property var results: []
    property bool stale: false
    readonly property int perKind: 60
    readonly property var kindTitles: ({ media: qsTr("Media"), sequence: qsTr("Sequences"), clip: qsTr("Clips"), effect: qsTr("Effects"),
                                         metadata: qsTr("Metadata"), marker: qsTr("Markers"), transcript: qsTr("Transcripts"),
                                         production: qsTr("Other Projects in the Production") })
    function toggleMarkerColor(index) {
        const on = markerColorsOn.slice()
        const at = on.indexOf(index)
        if (at >= 0)
            on.splice(at, 1)
        else
            on.push(index)
        markerColorsOn = on
    }
    property int transcriptGen: 0
    property var transcriptNames: ({})
    property var transcriptBefore: []
    property var transcriptAfter: []
    function applyResults(out) {
        const json = JSON.stringify(out)
        if (json === resultsJson) return
        const was = list.currentIndex >= 0 && list.currentIndex < results.length ? JSON.stringify(results[list.currentIndex]) : ""
        resultsJson = json
        results = out
        if (was !== "") {
            const again = out.findIndex(r => JSON.stringify(r) === was)
            if (again >= 0) list.currentIndex = again
        }
    }
    Connections {
        target: transcriber
        function onTranscriptSearchReady(gen, lines) {
            if (gen !== panel.transcriptGen || !panel.visible) return
            const hits = []
            for (const line of lines)
                hits.push({ kind: "transcript", icon: "soundDialogue", name: line.text,
                            detail: (panel.transcriptNames[line.path] || "") + "  " + panel.clock(line.start),
                            path: line.path, start: line.start, end: line.end })
            panel.applyResults(panel.transcriptBefore.concat(hits).concat(panel.transcriptAfter))
        }
    }
    function refresh() {
        if (!visible) {
            stale = true
            transcriber.cancelSearchTranscripts()
            transcriptGen = 0
            return
        }
        stale = false
        const q = query.trim().toLowerCase()
        const colors = markerColorsOn
        if (q === "" && colors.length === 0) {
            transcriber.cancelSearchTranscripts()
            transcriptGen = 0
            results = []
            resultsJson = ""
            return
        }
        const out = []
        const has = (text) => String(text || "").toLowerCase().includes(q)
        const everything = scope === 0, visuals = scope === 1, audio = scope === 2, metadata = scope === 3, text = scope === 4
        const items = q === "" ? [] : projectPanel.allItems
        if (q !== "" && (everything || visuals || audio)) {
            let n = 0
            for (const item of items) {
                if (item.isBin || item.isSequence || item.isSearchBin || item.isTextStyle || !has(item.name)) continue
                if (visuals && !item.hasVideo && !item.isStill) continue
                if (audio && !item.hasAudio) continue
                out.push({ kind: "media", icon: item.hasVideo || item.isStill ? "film" : "speaker", name: item.name,
                           detail: item.durationText || "", item: item })
                if (++n >= perKind) break
            }
        }
        if (q !== "" && (everything || visuals)) {
            let n = 0
            for (const seq of timeline.sequences) {
                if (!has(seq.name)) continue
                out.push({ kind: "sequence", icon: "sequence", name: seq.name, detail: qsTr("Sequence"), id: seq.id,
                           item: items.find(i => i.isSequence && i.sequenceId === seq.id) })
                if (++n >= perKind) break
            }
        }
        if (q !== "" && (everything || visuals || audio)) {
            const found = timeline.searchClips(query.trim(), visuals ? "video" : audio ? "audio" : "", perKind)
            for (const clip of found.clips)
                out.push({ kind: "clip", icon: clip.video ? "film" : "speaker", name: clip.name, detail: clip.timecode, id: clip.id,
                           frame: clip.start, path: clip.path, in: clip.in, sourceDuration: clip.sourceDuration })
            for (const fx of found.effects)
                out.push({ kind: "effect", icon: "fx", name: fx.name, detail: qsTr("on %1").arg(fx.clip), id: fx.id, frame: fx.start })
        }
        if (q !== "" && (everything || metadata)) {
            let n = 0
            const fields = projectPanel.metadata
            for (const item of items) {
                if (n >= perKind) break
                if (item.isBin || item.isSequence || item.isSearchBin || item.isTextStyle) continue
                const own = fields[item.path] || ({})
                let hit = null
                for (const key in own)
                    if (has(own[key])) {
                        hit = key + ": " + own[key]
                        break
                    }
                if (hit === null)
                    for (const info of [item.videoInfo, item.audioInfo, item.summary])
                        if (has(info)) {
                            hit = String(info)
                            break
                        }
                if (hit === null) continue
                out.push({ kind: "metadata", icon: "info", name: item.name, detail: hit, item: item })
                ++n
            }
        }
        if (everything || text) {
            let n = 0
            for (const marker of timeline.markers) {
                if (colors.length > 0 && colors.indexOf(marker.color || 0) < 0) continue
                if (q !== "" && !has(marker.name) && !has(marker.comment)) continue
                out.push({ kind: "marker", icon: "marker", name: marker.name || marker.comment || qsTr("Marker"), detail: marker.timecode,
                           frame: marker.frame, color: marker.color || 0 })
                if (++n >= perKind) break
            }
        }
        let asyncTranscripts = false
        let tPaths = []
        let tNames = ({})
        if (q !== "" && (everything || text)) {
            for (const item of items) {
                if (item.isBin || item.isSequence || item.isSubclip || item.isSearchBin || item.isTextStyle || !item.hasAudio) continue
                if (tNames[item.path] === undefined) {
                    tNames[item.path] = item.name
                    tPaths.push(item.path)
                }
            }
            asyncTranscripts = tPaths.length > 0
        }
        const prodHits = []
        if (q !== "" && production.active && (everything || visuals || audio)) {
            for (const hit of production.search(query.trim(), perKind)) {
                if (hit.kind === "sequence" && audio) continue
                prodHits.push({ kind: "production", icon: hit.kind === "sequence" ? "sequence" : "film", name: hit.name,
                                detail: hit.project, projectPath: hit.projectPath, what: hit.kind, id: hit.id, path: hit.path })
            }
        }
        applyResults(out.concat(prodHits))
        if (asyncTranscripts) {
            transcriptBefore = out
            transcriptAfter = prodHits
            transcriptNames = tNames
            transcriptGen = transcriber.startSearchTranscripts(tPaths, query.trim(), perKind)
        } else {
            transcriber.cancelSearchTranscripts()
            transcriptGen = 0
        }
    }
    property string resultsJson: ""
    function clock(seconds) {
        const t = Math.max(0, Math.floor(seconds || 0))
        const h = Math.floor(t / 3600), m = Math.floor(t / 60) % 60, sec = t % 60
        const pad = (v) => (v < 10 ? "0" : "") + v
        return (h > 0 ? h + ":" + pad(m) : m) + ":" + pad(sec)
    }
    function section(result) {
        if (!result) return null
        if (result.kind === "transcript")
            return { path: result.path, name: result.detail, inUs: Math.round(result.start * 1e6), outUs: Math.round(result.end * 1e6), streams: 0 }
        if (result.kind === "clip" && result.path && !result.path.startsWith("sequence://")) {
            const fps = Math.max(1, timeline.fps)
            return { path: result.path, name: result.name, inUs: Math.round(result.in * 1e6 / fps),
                     outUs: Math.round((result.in + result.sourceDuration) * 1e6 / fps), streams: 0 }
        }
        if (result.kind === "production" && result.what === "media") return { path: result.path, name: result.name, inUs: -1, outUs: -1, streams: 0 }
        if ((result.kind === "media" || result.kind === "metadata") && result.item)
            return { path: result.item.mediaPath || result.item.path, name: result.item.name,
                     inUs: result.item.inUs !== undefined ? result.item.inUs : -1, outUs: result.item.outUs !== undefined ? result.item.outUs : -1, streams: 0 }
        return null
    }
    function openInSource(result) {
        const part = section(result)
        if (!part) return open(result)
        if (result.kind === "media" || result.kind === "metadata" || result.kind === "production")
            session.loadSource(part.path)
        else
            session.loadSourceSection(part.path, part.inUs, part.outUs)
        Ui.activeMonitor = "source"
        Ui.showSourceTab()
    }
    function dragItem(result) {
        if (!result) return null
        if ((result.kind === "media" || result.kind === "sequence" || result.kind === "metadata") && result.item) return result.item
        if (result.kind === "transcript" || result.kind === "clip" || result.kind === "production") return section(result)
        return null
    }
    function open(result) {
        if (!result) return
        if (result.kind === "media" || result.kind === "metadata") {
            session.loadSource(result.item.mediaPath || result.item.path)
            Ui.activeMonitor = "source"
            Ui.showSourceTab()
        } else if (result.kind === "transcript") {
            openInSource(result)
        } else if (result.kind === "production") {
            if (result.what === "media") {
                openInSource(result)
            } else {
                Ui.showPanel("production")
                productionPanel.reveal(result.projectPath)
            }
        } else if (result.kind === "sequence") {
            timeline.openSequence(result.id)
            Ui.activePanel = "timeline"
        } else if (result.kind === "marker") {
            program.seek(result.frame)
            Ui.activeMonitor = "program"
        } else {
            timeline.selectIds([result.id])
            if (program.position < result.frame) program.seek(result.frame)
            Ui.activePanel = "timeline"
            if (result.kind === "effect")
                Ui.effectControlsRequested()
        }
    }
    function focusField() { field.forceActiveFocus(); field.selectAll() }
    Timer { id: typing; interval: 140; onTriggered: panel.refresh() }
    onQueryChanged: typing.restart()
    onScopeChanged: refresh()
    onMarkerColorsOnChanged: refresh()
    onVisibleChanged: if (visible && stale) refresh()
    Connections {
        target: timeline
        function onStateChanged() { if (panel.query !== "") typing.restart() }
        function onMarkersChanged() { if (panel.query !== "" || panel.markerColorsOn.length > 0) typing.restart() }
    }
    Connections {
        target: transcriber
        function onChanged() { if (panel.query !== "") typing.restart() }
    }
    ColumnLayout {
        anchors.fill: parent; anchors.margins: 8; spacing: 8
        RowLayout {
            Layout.fillWidth: true; spacing: 6
            PComboBox {
                objectName: "searchScope"; Layout.preferredWidth: 118; model: panel.scopes; currentIndex: panel.scope
                onActivated: (index) => panel.scope = index
            }
            PTextField {
                id: field; objectName: "searchField"; Layout.fillWidth: true; placeholderText: qsTr("Search the open project"); leftPadding: 26
                onTextChanged: panel.query = text
                Keys.onReturnPressed: panel.open(panel.results[list.currentIndex >= 0 ? list.currentIndex : 0])
                Keys.onDownPressed: list.incrementCurrentIndex()
                Keys.onUpPressed: list.decrementCurrentIndex()
                Keys.onEscapePressed: {
                    if (text !== "")
                        text = ""
                    else if (Window.window && Window.window.contentItem)
                        Window.window.contentItem.forceActiveFocus()
                }
                Icon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 13; color: Style.textDim }
            }
        }
        Row {
            objectName: "searchMarkerColors"; Layout.fillWidth: true; spacing: 4; visible: panel.scope === 0 || panel.scope === 4
            Text { anchors.verticalCenter: parent.verticalCenter; rightPadding: 4; text: qsTr("Marker colors"); color: Style.textDim; font.pixelSize: Style.small }
            Repeater {
                model: Style.markerColors.length
                Rectangle {
                    id: swatch
                    required property int index
                    readonly property bool on: panel.markerColorsOn.indexOf(index) >= 0
                    objectName: "searchMarkerColor" + index; width: 14; height: 14; radius: 3; anchors.verticalCenter: parent.verticalCenter
                    color: on ? Style.markerColor(index) : "transparent"; border.color: Style.markerColor(index); border.width: 1.5
                    MouseArea { id: swatchMouse; anchors.fill: parent; anchors.margins: -3; hoverEnabled: true; onClicked: panel.toggleMarkerColor(swatch.index) }
                    PTip { visible: swatchMouse.containsMouse; text: Style.markerColorNames[swatch.index] }
                    activeFocusOnTab: true; Accessible.role: Accessible.CheckBox; Accessible.name: Style.markerColorNames[swatch.index]; Accessible.checked: on
                    Accessible.onToggleAction: panel.toggleMarkerColor(swatch.index)
                    Keys.onSpacePressed: panel.toggleMarkerColor(swatch.index)
                }
            }
        }
        ListView {
            id: list; objectName: "searchResults"
            WheelScroller {}
            Layout.fillWidth: true; Layout.fillHeight: true; clip: true; model: panel.results; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            highlightMoveDuration: 0; section.property: "kind"
            section.delegate: Text {
                required property string section
                width: ListView.view.width; height: 24; verticalAlignment: Text.AlignBottom; bottomPadding: 3; leftPadding: 4
                text: panel.kindTitles[section] || section; color: Style.textFaint; font.pixelSize: Style.small; font.weight: Font.DemiBold
            }
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                width: ListView.view.width; height: 30; radius: 5
                color: rowMouse.pressed ? Style.pressed : (rowMouse.containsMouse || ListView.isCurrentItem) ? Style.hover : "transparent"
                Icon { id: rowIcon; x: 8; anchors.verticalCenter: parent.verticalCenter; name: row.modelData.icon; size: 14
                       color: row.modelData.kind === "marker" ? Style.markerColor(row.modelData.color) : Style.textDim }
                Text {
                    anchors.left: rowIcon.right; anchors.leftMargin: 8; anchors.right: rowDetail.left; anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter; text: row.modelData.name; color: Style.strong; font.pixelSize: Style.body; elide: Text.ElideRight
                }
                Text {
                    id: rowDetail; anchors.right: parent.right; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(implicitWidth, row.width * 0.45); horizontalAlignment: Text.AlignRight; text: row.modelData.detail; color: Style.textFaint
                    font.pixelSize: Style.small; elide: Text.ElideLeft
                }
                MouseArea {
                    id: rowMouse; anchors.fill: parent; hoverEnabled: true
                    property point pressAt
                    property bool dragging: false
                    onPressed: (mouse) => { pressAt = Qt.point(mouse.x, mouse.y); dragging = false }
                    onPositionChanged: (mouse) => {
                        if (!pressed) return
                        if (!dragging) {
                            if (Math.hypot(mouse.x - pressAt.x, mouse.y - pressAt.y) < 8) return
                            const item = panel.dragItem(row.modelData)
                            if (!item) return
                            dragging = true
                            Ui.beginMediaDrag(item, ["a1edit/media"])
                        }
                        const q = mapToItem(Ui.dragProxy.parent, mouse.x, mouse.y)
                        Ui.dragProxy.x = q.x - Ui.dragProxy.width / 2
                        Ui.dragProxy.y = q.y - Ui.dragProxy.height / 2
                    }
                    onReleased: if (dragging) { dragging = false; Ui.endMediaDrag() }
                    onCanceled: if (dragging) { dragging = false; Ui.endMediaDrag() }
                    onClicked: if (!dragging) { list.currentIndex = row.index; panel.open(row.modelData) }
                    onDoubleClicked: { list.currentIndex = row.index; panel.openInSource(row.modelData) }
                }
            }
            Column {
                anchors.centerIn: parent; anchors.verticalCenterOffset: -parent.height * 0.1; spacing: 8; visible: list.count === 0
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter; width: 48; height: 48; radius: 12; color: Style.gray(0.15); border.color: Style.gray(0.22)
                    Icon { anchors.centerIn: parent; name: "search"; size: 20; color: Style.textDim }
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: panel.query.trim() === "" && panel.markerColorsOn.length === 0 ? qsTr("Search media, clips, effects, metadata, markers and transcripts")
                          : panel.query.trim() === "" ? qsTr("No markers of those colors.") : qsTr("Nothing matches “%1”.").arg(panel.query.trim())
                    color: Style.textDim; font.pixelSize: Style.body
                }
            }
        }
    }
}
