import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtMultimedia
import A1Edit

// Stock Audio: openly licensed sound effects and music from Openverse
// (Freesound, Wikimedia Commons, Jamendo...), no account needed. Each row
// plays its preview (one player for the panel, so only one sounds), shows
// its length, license and creator, and is dragged onto the timeline or the
// Project panel, imported, or put at the playhead. Downloads go to the
// project's Stock Media folder; a license that asks for credit adds its
// line to CREDITS.txt there.
Rectangle {
    id: panel
    objectName: "stockAudioPanel"
    color: Style.panel

    property string query: ""
    property string category: "sound_effect"
    property string licenseMode: "commercial"
    property var items: []
    property int page: 0
    property bool hasNext: false
    property string message: ""
    property bool loadFailed: false
    property var ready: ({})
    property var pending: ({})
    property string playingId: ""
    property var waveforms: ({})
    readonly property string folder: project.path !== ""
        ? project.path.substring(0, project.path.lastIndexOf("/")) + "/Stock Media"
        : Ui.localPath(StandardPaths.writableLocation(StandardPaths.MoviesLocation)) + "/A1Edit Stock Media"

    // A new search goes out even while another is loading (search() cancels
    // it), as in Stock Images: waiting for it dropped the typed words.
    function reload() {
        page = 0; hasNext = false; items = []; message = ""; loadFailed = false
        openverse.search("audio", query, 1, licenseMode, category)
    }
    function more() {
        if (!openverse.audioBusy) {
            loadFailed = false
            openverse.search("audio", query, page + 1, licenseMode, category)
        }
    }
    // Searches the first time the panel shows.
    // Hidden, a preview stops (it played on over the edit with no control).
    onVisibleChanged: {
        if (visible && items.length === 0 && !openverse.audioBusy)
            reload()
        if (!visible && player)
            player.stop()
    }

    function toggle(item) {
        if (playingId === item.id && player && player.playbackState === MediaPlayer.PlayingState) {
            player.pause()
            return
        }
        playingId = item.id
        if (!player)
            player = playerComponent.createObject(panel)
        player.source = item.url
        player.play()
        if (!waveforms[item.id])
            openverse.waveform(item.id)
    }
    function nameOf(item) { return item.title || item.id }
    function want(item, then) {
        const path = openverse.fetchedPath(item.id, folder, nameOf(item), item.ext)
        if (ready[item.id] === path) {
            finish(item, then, path)
            return
        }
        const p = Object.assign({}, pending)
        p[item.id] = { then: then, item: item }
        pending = p
        openverse.fetch(item.id, item.url, folder, nameOf(item), item.ext, item.needsCredit ? item.attribution : "")
    }
    function finish(item, then, path) {
        if (then !== "import" && then !== "insert")
            return
        if (!mediaPool.paths().includes(path) && !mediaPool.addNow(path, 0)) {
            message = qsTr("Couldn't import %1.").arg(nameOf(item))
            return
        }
        if (then === "insert") {
            timeline.beginGesture()
            timeline.placeMedia(path, program.position, timeline.audioTarget, false)
            timeline.endGesture()
        }
        message = (then === "insert" ? qsTr("“%1” is on the timeline at the playhead.") : qsTr("“%1” is in the project."))
                  .arg(nameOf(item)) + (item.needsCredit ? " " + qsTr("Its credit is in CREDITS.txt.") : "")
    }

    // Made on the first preview: a media player set up the platform's
    // playback (AVFoundation) at startup for a panel that is mostly never
    // opened (60 ms before the first frame).
    property MediaPlayer player: null
    Component {
        id: playerComponent
        MediaPlayer {
            audioOutput: AudioOutput {}
            onPlaybackStateChanged: if (playbackState === MediaPlayer.StoppedState) panel.playingId = ""
            onErrorOccurred: (error, text) => panel.message = qsTr("Couldn't play the preview: %1").arg(text)
        }
    }
    Connections {
        target: openverse
        function onResults(kind, q, pageNumber, list, more) {
            if (kind !== "audio" || q !== panel.query.trim())
                return
            panel.items = pageNumber <= 1 ? list : panel.items.concat(list)
            panel.page = pageNumber
            panel.hasNext = more
            panel.loadFailed = false
            panel.message = panel.items.length === 0 ? qsTr("No sounds found.") : ""
        }
        function onFailed(kind, text) {
            if (kind === "audio") {
                panel.loadFailed = true
                panel.message = text
            }
        }
        function onWaveformReady(id, points) {
            const w = Object.assign({}, panel.waveforms)
            w[id] = points
            panel.waveforms = w
        }
        function onFetched(id, path) {
            const r = Object.assign({}, panel.ready)
            r[id] = path
            panel.ready = r
            const p = panel.pending[id]
            if (!p)
                return
            const rest = Object.assign({}, panel.pending)
            delete rest[id]
            panel.pending = rest
            panel.finish(p.item, p.then, path)
        }
        function onFetchFailed(id, text) {
            if (panel.pending[id] === undefined)
                return
            const rest = Object.assign({}, panel.pending)
            delete rest[id]
            panel.pending = rest
            panel.message = text
        }
    }
    Timer { id: debounce; interval: 350; onTriggered: panel.reload() }
    function duration(seconds) {
        const s = Math.max(0, Math.round(seconds))
        return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0")
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            PTextField {
                objectName: "stockAudioSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search sounds")
                onTextEdited: { panel.query = text.trim(); debounce.restart() }
                Keys.onReturnPressed: { debounce.stop(); panel.reload() }
            }
            PComboBox {
                Layout.preferredWidth: 120
                tip: qsTr("Kind")
                readonly property var values: ["sound_effect", "music", ""]
                model: [qsTr("Sound Effects"), qsTr("Music"), qsTr("All Audio")]
                currentIndex: values.indexOf(panel.category)
                onActivated: (index) => { panel.category = values[index]; panel.reload() }
            }
            PComboBox {
                Layout.preferredWidth: 150
                tip: qsTr("License")
                readonly property var values: ["commercial", "cc0", "any"]
                model: [qsTr("Commercial Use"), qsTr("No Credit (CC0)"), qsTr("Any License")]
                currentIndex: values.indexOf(panel.licenseMode)
                onActivated: (index) => { panel.licenseMode = values[index]; panel.reload() }
            }
        }
        ListView {
            id: list
            objectName: "stockAudioList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            // Keyed by id: a new page appends rows instead of rebuilding them all
            // (images went back to loading, the playing waveform repainted).
            model: KeyedListModel { keyProperty: "id"; values: panel.items }
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            WheelScroller {}
            onContentYChanged: if (panel.hasNext && !panel.loadFailed && !openverse.audioBusy && contentY + height > contentHeight - 120) panel.more()
            footer: Item {
                width: list.width
                height: (openverse.audioBusy || panel.loadFailed) && panel.items.length > 0 ? 40 : 0
                Row {
                    anchors.centerIn: parent
                    spacing: 8
                    visible: openverse.audioBusy && panel.items.length > 0
                    Spinner { size: 16; visible: parent.visible }
                    Text { text: qsTr("Loading more…"); color: Style.textDim; font.pixelSize: Style.small; anchors.verticalCenter: parent.verticalCenter }
                }
                PButton {
                    anchors.centerIn: parent
                    visible: !openverse.audioBusy && panel.loadFailed && panel.items.length > 0
                    text: qsTr("Retry")
                    onClicked: panel.more()
                }
            }
            Column {
                objectName: "stockAudioState"
                parent: list // over the view, not scrolling with its content
                anchors.centerIn: parent
                width: Math.min(parent.width - 24, 280)
                spacing: 10
                visible: panel.items.length === 0 && (openverse.audioBusy || panel.message !== "")
                Spinner { anchors.horizontalCenter: parent.horizontalCenter; size: 26; visible: openverse.audioBusy }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: openverse.audioBusy ? (panel.query !== "" ? qsTr("Searching Openverse for “%1”…").arg(panel.query) : qsTr("Loading sounds…")) : panel.message
                    color: Style.textDim
                    font.pixelSize: Style.body
                }
                PButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: !openverse.audioBusy && panel.loadFailed && panel.items.length === 0
                    text: qsTr("Retry")
                    onClicked: panel.reload()
                }
            }
            delegate: Rectangle {
                id: row
                required property int index
                required property var modelData
                readonly property var item: modelData || ({})
                readonly property bool playing: panel.playingId === item.id && panel.player !== null && panel.player.playbackState === MediaPlayer.PlayingState
                readonly property bool loading: panel.pending[item.id] !== undefined
                width: ListView.view.width
                height: 46
                radius: 4
                color: rowHover.hovered ? Style.hover : "transparent"
                HoverHandler { id: rowHover }
                // The preview is on its way (the sound is fetched before it plays).
                readonly property bool buffering: panel.playingId === item.id && panel.player !== null
                                                  && (panel.player.mediaStatus === MediaPlayer.LoadingMedia || panel.player.mediaStatus === MediaPlayer.BufferingMedia
                                                      || panel.player.mediaStatus === MediaPlayer.StalledMedia)
                Spinner { anchors.centerIn: playButton; size: 16; visible: row.buffering; z: 2 }
                IconButton {
                    id: playButton
                    x: 4
                    anchors.verticalCenter: parent.verticalCenter
                    opacity: row.buffering ? 0 : 1
                    icon: row.playing ? "pause" : "play"
                    iconSize: 14
                    tip: row.playing ? qsTr("Pause") : qsTr("Play preview")
                    onClicked: panel.toggle(row.item)
                }
                Column {
                    x: playButton.x + playButton.width + 6
                    y: 5
                    width: parent.width - x - actions.width - 10
                    spacing: 2
                    Text { width: parent.width; text: row.item.title || ""; color: Style.strong; font.pixelSize: Style.body; elide: Text.ElideRight }
                    Text {
                        width: parent.width
                        text: [panel.duration(row.item.duration || 0), row.item.license, row.item.creator, row.item.provider].filter(s => s).join("  ·  ")
                        color: Style.textDim
                        font.pixelSize: Style.small
                        elide: Text.ElideRight
                    }
                }
                // The sound's waveform with how far it has played, once played.
                Canvas {
                    id: wave
                    visible: (panel.waveforms[row.item.id] || []).length > 0
                    anchors.bottom: parent.bottom
                    x: playButton.x + playButton.width + 6
                    width: parent.width - x - actions.width - 10
                    height: 8
                    readonly property var points: panel.waveforms[row.item.id] || []
                    readonly property real progress: panel.playingId === row.item.id && panel.player !== null && panel.player.duration > 0 ? panel.player.position / panel.player.duration : 0
                    onPointsChanged: requestPaint()
                    onProgressChanged: if (row.playing) requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        const n = points.length
                        if (n === 0)
                            return
                        // The bars as one path, filled twice: whole in the faint
                        // colour, then the played part (clipped) in the accent;
                        // not a fill and a colour change per column per tick.
                        ctx.beginPath()
                        for (let x = 0; x < width; ++x) {
                            const p = points[Math.min(n - 1, Math.floor(x / width * n))]
                            const h = Math.max(1, p * height)
                            ctx.rect(x, height - h, 1, h)
                        }
                        ctx.fillStyle = Style.textFaint
                        ctx.fill()
                        if (progress > 0) {
                            ctx.save()
                            ctx.beginPath()
                            ctx.rect(0, 0, Math.ceil(progress * width), height)
                            ctx.clip()
                            ctx.beginPath()
                            for (let x = 0; x < Math.ceil(progress * width); ++x) {
                                const p = points[Math.min(n - 1, Math.floor(x / width * n))]
                                const h = Math.max(1, p * height)
                                ctx.rect(x, height - h, 1, h)
                            }
                            ctx.fillStyle = Style.accent
                            ctx.fill()
                            ctx.restore()
                        }
                    }
                }
                Row {
                    id: actions
                    anchors.right: parent.right
                    anchors.rightMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    Spinner { visible: row.loading; size: 14; anchors.verticalCenter: parent.verticalCenter }
                    Text { visible: row.loading; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Downloading…"); color: Style.textDim; font.pixelSize: Style.small }
                    IconButton { visible: !row.loading; icon: "plus"; iconSize: 12; tip: qsTr("Import into the project"); onClicked: panel.want(row.item, "import") }
                    IconButton { visible: !row.loading; icon: "insert"; iconSize: 12; tip: qsTr("Put at the playhead"); onClicked: panel.want(row.item, "insert") }
                }
                // Drag the row: the file goes with it once it's down.
                MouseArea {
                    id: press
                    anchors.fill: parent
                    anchors.leftMargin: playButton.x + playButton.width
                    anchors.rightMargin: actions.width + 6
                    property point start
                    property bool wantsDrag: false
                    // Fetched only once a drag really starts: a click to look or pick
                        // wrote the full file into the project folder.
                        onPressed: (event) => { start = Qt.point(event.x, event.y); wantsDrag = false }
                    onPositionChanged: (event) => {
                        if (!pressed || dragger.Drag.active || Math.abs(event.x - start.x) + Math.abs(event.y - start.y) < 6)
                            return
                        if (!wantsDrag)
                            panel.want(row.item, "drag")
                        wantsDrag = true
                        row.tryDrag()
                    }
                    onReleased: wantsDrag = false
                    onDoubleClicked: panel.want(row.item, "import")
                }
                Item {
                    id: dragger
                    property string fileUrl
                    Drag.dragType: Drag.Automatic
                    Drag.supportedActions: Qt.CopyAction
                    Drag.mimeData: ({ "text/uri-list": fileUrl })
                }
                function tryDrag() {
                    const path = panel.ready[row.item.id]
                    if (!path || !press.pressed || !press.wantsDrag || dragger.Drag.active)
                        return
                    dragger.fileUrl = "file://" + encodeURI(path)
                    dragger.Drag.active = true
                }
                Connections { target: panel; function onReadyChanged() { row.tryDrag() } }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: openverse.audioBusy ? qsTr("Searching…") : panel.message
                color: Style.textDim
                font.pixelSize: Style.small
                elide: Text.ElideRight
            }
            Text { text: qsTr("Openverse"); color: Style.textFaint; font.pixelSize: Style.small; font.weight: Font.DemiBold }
        }
    }
}
