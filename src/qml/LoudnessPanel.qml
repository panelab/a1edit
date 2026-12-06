import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The custom setup for Loudness Radar and Loudness Meter: the readings the
// effect measures in the mix (BS.1770, gated as EBU R128), drawn as TC
// Electronic's radar or as bars.
ColumnLayout {
    id: panel
    property var host
    readonly property bool radar: host && host.fx ? host.fx.type === "loudnessRadar" : false
    readonly property var live: host ? host.loudness : ({})
    property var reading: ({})
    readonly property real target: host ? host.value("target") : -23
    readonly property int unit: radar ? host.value("unit") : 0
    readonly property real resolution: [1, 3, 6][radar ? host.value("resolution") : 1] || 3
    readonly property real speed: [10, 60, 300, 600, 900, 1800, 3600][radar ? host.value("speed") : 1] || 60
    readonly property real lowLevel: radar ? host.value("lowLevel") : -20
    readonly property real momentaryTop: radar && host.value("momentaryRange") >= 0.5 ? 18 : 9
    property bool paused: false
    spacing: 8

    // Loudness standards as presets: target loudness and True Peak Maximum
    // (Premiere's Loudness Meter Presets menu). Picking one sets both.
    readonly property var standards: [
        { name: qsTr("EBU R128 (Europe broadcast)"), target: -23, peak: -1, unit: 0 },
        { name: qsTr("ATSC A/85 (US broadcast)"), target: -24, peak: -2, unit: 2 },
        { name: qsTr("ARIB TR-B32 (Japan broadcast)"), target: -24, peak: -1, unit: 2 },
        { name: qsTr("OP-59 (Australia broadcast)"), target: -24, peak: -2, unit: 2 },
        { name: qsTr("Netflix dialogue"), target: -27, peak: -2, unit: 2 },
        { name: qsTr("Streaming (YouTube, Spotify)"), target: -14, peak: -1, unit: 0 },
        { name: qsTr("Podcast (Apple)"), target: -16, peak: -1, unit: 0 }
    ]
    readonly property real peakMax: host ? host.value("peakMax") : -1
    readonly property int standardIndex: standards.findIndex(p => Math.abs(p.target - target) < 0.05 && Math.abs(p.peak - peakMax) < 0.05
                                                                 && (!radar || p.unit === unit))
    function applyStandard(index) {
        const p = standards[index]
        if (!p || !host)
            return
        host.set("target", p.target)
        if (host.param("peakMax"))
            host.set("peakMax", p.peak)
        if (radar)
            host.set("unit", p.unit)
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text { text: qsTr("Preset"); color: Style.textDim; font.pixelSize: Style.body }
        PComboBox {
            objectName: "loudnessStandard"
            Layout.fillWidth: true
            boxed: true
            model: panel.standards.map(p => p.name).concat(panel.standardIndex < 0 ? [qsTr("Custom")] : [])
            currentIndex: panel.standardIndex < 0 ? panel.standards.length : panel.standardIndex
            onActivated: (index) => panel.applyStandard(index)
        }
    }

    // Short-term loudness around the radar, one value per degree.
    property var history: []
    // The meter's history graph: [{t, m, s}] (seconds, momentary, short-term).
    property var trend: []
    readonly property real trendSeconds: 120
    property real lastSeconds: -1
    onLiveChanged: {
        if (paused)
            return
        reading = live
        if (reading.seconds === undefined)
            return
        if (reading.seconds < lastSeconds) {
            history = []
            trend = []
        }
        lastSeconds = reading.seconds
        if (!radar) {
            // The meter's graph: momentary and short-term over the last
            // two minutes, a point every tenth of a second at most.
            const last = trend.length > 0 ? trend[trend.length - 1] : null
            if (!last || reading.seconds - last.t >= 0.1) {
                const kept = trend.filter(p => reading.seconds - p.t <= trendSeconds)
                kept.push({ t: reading.seconds, m: reading.momentary, s: reading.shortTerm })
                trend = kept
            }
            return
        }
        const slot = Math.floor(reading.seconds / (speed / 360)) % 360
        const next = history.slice()
        while (next.length < 360)
            next.push(null)
        next[slot] = reading.shortTerm
        // Clear the slot ahead of the sweep, as the radar wipes as it goes.
        next[(slot + 1) % 360] = null
        history = next
    }

    function shown(lufs) {
        if (lufs === undefined || lufs <= -119)
            return "--"
        return unit === 1 ? (lufs - target > 0 ? "+" : "") + (lufs - target).toFixed(1) : lufs.toFixed(1)
    }
    readonly property string unitName: ["LUFS", "LU", "LKFS"][unit]
    function colorFor(lu) {
        return lu < lowLevel ? "#3a7bd5" : lu <= 0 ? "#4cbf5c" : lu <= 4 ? "#e8c341" : "#e0453b"
    }

    // ---- Radar -------------------------------------------------------------------------
    Item {
        visible: panel.radar
        Layout.fillWidth: true
        Layout.fillHeight: true
        Canvas {
            id: radarCanvas
            anchors.centerIn: parent
            width: Math.min(parent.width, parent.height)
            height: width
            renderStrategy: Canvas.Cooperative
            property var history: panel.history
            property var reading: panel.reading
            onHistoryChanged: requestPaint()
            onReadingChanged: requestPaint()
            onWidthChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const cx = width / 2, cy = height / 2, R = width / 2 - 18
                const res = panel.resolution
                // Six rings below the target, three above.
                const radiusOf = (lu) => R * Math.max(0, Math.min(1, (lu + 6 * res) / (9 * res)))
                ctx.fillStyle = "#101010"
                ctx.beginPath(); ctx.arc(cx, cy, R, 0, 2 * Math.PI); ctx.fill()
                const h = history
                for (let i = 0; i < h.length; ++i) {
                    if (h[i] === null || h[i] === undefined || h[i] <= -119)
                        continue
                    const lu = h[i] - panel.target
                    const a0 = (i / 360) * 2 * Math.PI - Math.PI / 2, a1 = ((i + 1.2) / 360) * 2 * Math.PI - Math.PI / 2
                    ctx.fillStyle = panel.colorFor(lu)
                    ctx.beginPath()
                    ctx.moveTo(cx, cy)
                    ctx.arc(cx, cy, radiusOf(lu), a0, a1)
                    ctx.closePath()
                    ctx.fill()
                }
                // Keep the middle clear for the readouts.
                ctx.fillStyle = "#101010"
                ctx.beginPath(); ctx.arc(cx, cy, R * 0.36, 0, 2 * Math.PI); ctx.fill()
                for (let ring = 1; ring <= 9; ++ring) {
                    ctx.strokeStyle = ring === 6 ? "#4cbf5c" : "#333"
                    ctx.lineWidth = ring === 6 ? 2 : 1
                    ctx.beginPath(); ctx.arc(cx, cy, R * ring / 9, 0, 2 * Math.PI); ctx.stroke()
                }
                // The sweep.
                if (reading.seconds !== undefined) {
                    const a = ((reading.seconds % panel.speed) / panel.speed) * 2 * Math.PI - Math.PI / 2
                    ctx.strokeStyle = "#cfcfcf"
                    ctx.lineWidth = 1
                    ctx.beginPath(); ctx.moveTo(cx, cy); ctx.lineTo(cx + R * Math.cos(a), cy + R * Math.sin(a)); ctx.stroke()
                }
                // Momentary loudness as the outer ring, from the bottom of the
                // scale (target - 18 LU) round to the top of its range.
                const m = reading.momentary
                if (m !== undefined && m > -119) {
                    const lu = m - panel.target
                    const share = Math.max(0, Math.min(1, (lu + 18) / (18 + panel.momentaryTop)))
                    ctx.strokeStyle = panel.colorFor(lu)
                    ctx.lineWidth = 8
                    ctx.beginPath()
                    ctx.arc(cx, cy, R + 9, -Math.PI / 2, -Math.PI / 2 + share * 2 * Math.PI)
                    ctx.stroke()
                }
                // True peak lamp.
                ctx.fillStyle = (reading.truePeak || -120) > panel.host.value("peakMax") ? "#e0453b" : "#2a2a2a"
                ctx.beginPath(); ctx.arc(width - 10, 10, 6, 0, 2 * Math.PI); ctx.fill()
            }
        }
        Column {
            anchors.centerIn: radarCanvas
            spacing: 0
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: panel.shown(panel.reading.integrated); color: "white"; font.pixelSize: 26; font.bold: true }
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: qsTr("Program Loudness (%1)").arg(panel.unitName); color: Style.textDim; font.pixelSize: 9 }
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: (panel.reading.range || 0).toFixed(1) + " LU"; color: "white"; font.pixelSize: 14; topPadding: 6 }
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: qsTr("Loudness Range"); color: Style.textDim; font.pixelSize: 9 }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                topPadding: 6
                text: { const s = Math.floor(panel.reading.seconds || 0); return Math.floor(s / 3600) + ":" + String(Math.floor(s / 60) % 60).padStart(2, "0") + ":" + String(s % 60).padStart(2, "0") }
                color: Style.textDim
                font.pixelSize: 11
            }
        }
    }

    // ---- Meter -------------------------------------------------------------------------
    RowLayout {
        visible: !panel.radar
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 18
        Repeater {
            model: [[qsTr("M"), "momentary", qsTr("Momentary")], [qsTr("S"), "shortTerm", qsTr("Short-term")], [qsTr("I"), "integrated", qsTr("Integrated")]]
            ColumnLayout {
                required property var modelData
                Layout.fillHeight: true
                spacing: 4
                readonly property real lufs: panel.reading[modelData[1]] === undefined ? -120 : panel.reading[modelData[1]]
                Rectangle {
                    Layout.fillHeight: true
                    Layout.preferredWidth: 26
                    Layout.alignment: Qt.AlignHCenter
                    color: "#0b0b0b"
                    border.color: Style.line
                    // Scale: target - 18 LU at the bottom, target + 9 LU at the top.
                    readonly property real share: Math.max(0, Math.min(1, (parent.lufs - panel.target + 18) / 27))
                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: parent.height * parent.share
                        color: panel.colorFor(parent.parent.lufs - panel.target)
                    }
                    Rectangle { width: parent.width; height: 2; y: parent.height * (9 / 27) - 1; color: "white" }
                }
                Text { Layout.alignment: Qt.AlignHCenter; text: panel.shown(parent.lufs); color: "white"; font.pixelSize: Style.body; font.bold: true }
                Text { Layout.alignment: Qt.AlignHCenter; text: modelData[2]; color: Style.textDim; font.pixelSize: 9 }
            }
        }
        // True peak, -60 to +3 dBTP: the red region starts at True Peak
        // Maximum, so the setting shows where the limit is.
        ColumnLayout {
            objectName: "truePeakBar"
            Layout.fillHeight: true
            spacing: 4
            readonly property real tp: panel.reading.truePeak === undefined ? -120 : panel.reading.truePeak
            readonly property real lo: -60
            readonly property real hi: 3
            function share(db) { return Math.max(0, Math.min(1, (db - lo) / (hi - lo))) }
            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 26
                Layout.alignment: Qt.AlignHCenter
                color: "#0b0b0b"
                border.color: Style.line
                // The region over the maximum, always tinted red.
                Rectangle {
                    objectName: "truePeakRedZone"
                    width: parent.width
                    height: parent.height * (1 - parent.parent.share(panel.peakMax))
                    color: Qt.alpha(Style.danger, 0.22)
                }
                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: parent.height * parent.parent.share(parent.parent.tp)
                    color: parent.parent.tp > panel.peakMax ? Style.danger : "#4cbf5c"
                }
                Rectangle { width: parent.width; height: 2; y: parent.height * (1 - parent.parent.share(panel.peakMax)) - 1; color: Style.danger }
            }
            Text { Layout.alignment: Qt.AlignHCenter; text: parent.tp <= -119 ? "--" : parent.tp.toFixed(1); color: "white"; font.pixelSize: Style.body; font.bold: true }
            Text { Layout.alignment: Qt.AlignHCenter; text: qsTr("TP"); color: Style.textDim; font.pixelSize: 9 }
        }
        GridLayout {
            Layout.alignment: Qt.AlignTop
            columns: 2
            rowSpacing: 6
            Text { text: qsTr("Target:"); color: Style.textDim; font.pixelSize: Style.body }
            Text { text: panel.target.toFixed(1) + " LUFS"; color: "white"; font.pixelSize: Style.body }
            Text { text: qsTr("True Peak:"); color: Style.textDim; font.pixelSize: Style.body }
            Text {
                text: (panel.reading.truePeak === undefined || panel.reading.truePeak <= -119 ? "--" : panel.reading.truePeak.toFixed(1)) + " dBTP"
                color: (panel.reading.truePeak || -120) > panel.host.value("peakMax") ? Style.danger : "white"
                font.pixelSize: Style.body
            }
            Text { text: qsTr("Loudness Range:"); color: Style.textDim; font.pixelSize: Style.body }
            Text { text: (panel.reading.range || 0).toFixed(1) + " LU"; color: "white"; font.pixelSize: Style.body }
            Text { text: qsTr("Max Momentary:"); color: Style.textDim; font.pixelSize: Style.body }
            Text { text: panel.shown(panel.reading.maxMomentary); color: "white"; font.pixelSize: Style.body }
            Text { text: qsTr("Max Short-term:"); color: Style.textDim; font.pixelSize: Style.body }
            Text { text: panel.shown(panel.reading.maxShortTerm); color: "white"; font.pixelSize: Style.body }
        }
    }

    // Momentary (thin) and short-term (thick) loudness over time, on the
    // bars' scale, with the target line.
    Canvas {
        id: trendCanvas
        objectName: "loudnessTrend"
        visible: !panel.radar
        Layout.fillWidth: true
        Layout.preferredHeight: 110
        renderStrategy: Canvas.Cooperative
        property var points: panel.trend
        onPointsChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.fillStyle = "#0b0b0b"
            ctx.fillRect(0, 0, width, height)
            const yOf = (lufs) => height * (1 - Math.max(0, Math.min(1, (lufs - panel.target + 18) / 27)))
            ctx.strokeStyle = "rgba(255,255,255,0.5)"
            ctx.lineWidth = 1
            ctx.beginPath(); ctx.moveTo(0, yOf(panel.target)); ctx.lineTo(width, yOf(panel.target)); ctx.stroke()
            const pts = points
            if (pts.length < 2)
                return
            const end = pts[pts.length - 1].t
            const xOf = (t) => width * (1 - (end - t) / panel.trendSeconds)
            for (const [key, colour, w] of [["m", "rgba(76,191,92,0.55)", 1], ["s", "#e8c341", 2]]) {
                ctx.strokeStyle = colour
                ctx.lineWidth = w
                ctx.beginPath()
                let pen = false
                for (const p of pts) {
                    const v = p[key]
                    if (v === undefined || v <= -119) { pen = false; continue }
                    if (pen) ctx.lineTo(xOf(p.t), yOf(v)); else ctx.moveTo(xOf(p.t), yOf(v))
                    pen = true
                }
                ctx.stroke()
            }
        }
        Text { x: 4; y: 2; text: qsTr("Short-term"); color: "#e8c341"; font.pixelSize: 9 }
        Text { x: 64; y: 2; text: qsTr("Momentary"); color: "#4cbf5c"; font.pixelSize: 9 }
        Text { anchors.right: parent.right; anchors.rightMargin: 4; y: 2; text: qsTr("last %1 s").arg(panel.trendSeconds); color: Style.textFaint; font.pixelSize: 9 }
    }

    // Channel map: the channels coming in, how BS.1770 weights each in the
    // measurement (the LFE is left out, surrounds count +1.5 dB), and the
    // channels going out (the meter passes the sound through untouched).
    RowLayout {
        id: channelMap
        objectName: "loudnessChannelMap"
        Layout.fillWidth: true
        spacing: 4
        readonly property var io: host && host.fx ? (timeline.historyIndex, timeline.effectChannels(host.clipId, host.track, host.clipId ? host.effectIndex : host.slot)) : ({})
        readonly property int count: io.in || 2
        readonly property var names: count === 1 ? [qsTr("M")] : count === 2 ? [qsTr("L"), qsTr("R")]
                                     : count === 6 ? [qsTr("L"), qsTr("R"), qsTr("C"), qsTr("LFE"), qsTr("Ls"), qsTr("Rs")]
                                     : Array.from({ length: count }, (_, i) => String(i + 1))
        function weight(i) { return count === 6 ? [1, 1, 1, 0, 1.41, 1.41][i] : 1 }
        Text { text: qsTr("In"); color: Style.textDim; font.pixelSize: Style.small; Layout.preferredWidth: 22 }
        Repeater {
            model: channelMap.names.length
            Rectangle {
                required property int index
                implicitWidth: 34; implicitHeight: 30; radius: 3
                color: channelMap.weight(index) > 0 ? Style.gray(0.2) : "transparent"
                border.color: Style.line
                Column {
                    anchors.centerIn: parent
                    Text { anchors.horizontalCenter: parent.horizontalCenter; text: channelMap.names[parent.parent.index]; color: Style.text; font.pixelSize: Style.small }
                    Text { anchors.horizontalCenter: parent.horizontalCenter; text: channelMap.weight(parent.parent.index) > 0 ? "×" + channelMap.weight(parent.parent.index).toFixed(2) : qsTr("off"); color: Style.textFaint; font.pixelSize: 9 }
                }
            }
        }
        Text { text: "→ " + qsTr("Out %n", "", channelMap.io.out || channelMap.count); color: Style.textDim; font.pixelSize: Style.small; leftPadding: 6 }
        Item { Layout.fillWidth: true }
    }

    RowLayout {
        spacing: 8
        PButton {
            text: panel.paused ? qsTr("Start") : qsTr("Pause")
            onClicked: panel.paused = !panel.paused
        }
        PButton {
            text: qsTr("Reset")
            onClicked: {
                audioTap.resetLoudness(panel.host.meterKey)
                panel.history = []
                panel.trend = []
                panel.lastSeconds = -1
            }
        }
        Item { Layout.fillWidth: true }
        Text { text: qsTr("Measured as the mix plays (ITU-R BS.1770, EBU R128 gating)"); color: Style.textFaint; font.pixelSize: Style.small }
    }
}
