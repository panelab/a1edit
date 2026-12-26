import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window
import A1Edit

// Stock Images: openly licensed photos and illustrations from Openverse
// (Flickr, Wikimedia Commons...), no account needed. A grid of thumbnails
// (Openverse's small ones, never the full images); each is dragged onto the
// timeline or the Project panel, imported, or put at the playhead.
// Downloads go to the project's Stock Media folder; a license that asks for
// credit adds its line to CREDITS.txt there.
Rectangle {
    id: panel
    objectName: "stockImagesPanel"
    color: Style.panel

    property string query: ""
    property string category: ""
    property string licenseMode: "commercial"
    property var items: []
    property int page: 0
    property bool hasNext: false
    property string message: ""
    property bool loadFailed: false
    property var ready: ({})
    property var pending: ({})
    readonly property string folder: project.path !== ""
        ? project.path.substring(0, project.path.lastIndexOf("/")) + "/Stock Media"
        : Ui.localPath(StandardPaths.writableLocation(StandardPaths.MoviesLocation)) + "/A1Edit Stock Media"

    // A new search goes out even while another is loading (search() cancels
    // it): waiting for it dropped the typed words, and the panel stayed
    // empty when the older search's results came back for other words.
    function reload() {
        page = 0; hasNext = false; items = []; message = ""; loadFailed = false
        openverse.search("images", query, 1, licenseMode, category)
    }
    function more() {
        if (!openverse.imagesBusy) {
            loadFailed = false
            openverse.search("images", query, page + 1, licenseMode, category)
        }
    }
    onVisibleChanged: if (visible && items.length === 0 && !openverse.imagesBusy) reload()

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
            timeline.placeMedia(path, program.position, timeline.videoTarget, false)
            timeline.endGesture()
        }
        message = (then === "insert" ? qsTr("“%1” is on the timeline at the playhead.") : qsTr("“%1” is in the project."))
                  .arg(nameOf(item)) + (item.needsCredit ? " " + qsTr("Its credit is in CREDITS.txt.") : "")
    }
    Connections {
        target: openverse
        function onResults(kind, q, pageNumber, list, more) {
            if (kind !== "images" || q !== panel.query.trim())
                return
            panel.items = pageNumber <= 1 ? list : panel.items.concat(list)
            panel.page = pageNumber
            panel.hasNext = more
            panel.loadFailed = false
            panel.message = panel.items.length === 0 ? qsTr("No images found.") : ""
        }
        function onFailed(kind, text) {
            if (kind === "images") {
                panel.loadFailed = true
                panel.message = text
            }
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

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            PTextField {
                objectName: "stockImagesSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search images")
                onTextEdited: { panel.query = text.trim(); debounce.restart() }
                Keys.onReturnPressed: { debounce.stop(); panel.reload() }
            }
            PComboBox {
                Layout.preferredWidth: 120
                tip: qsTr("Kind")
                readonly property var values: ["", "photograph", "illustration", "digitized_artwork"]
                model: [qsTr("All Images"), qsTr("Photos"), qsTr("Illustrations"), qsTr("Artwork")]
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
        GridView {
            id: grid
            objectName: "stockImagesGrid"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            readonly property int columns: Math.max(2, Math.floor(width / 150))
            cellWidth: Math.floor(width / columns)
            cellHeight: Math.round(cellWidth * 0.75)
            // Keyed by id: a new page appends rows instead of rebuilding them all
            // (images went back to loading, the playing waveform repainted).
            model: KeyedListModel { keyProperty: "id"; values: panel.items }
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            WheelScroller {}
            onContentYChanged: if (panel.hasNext && !panel.loadFailed && !openverse.imagesBusy && contentY + height > contentHeight - cellHeight * 2) panel.more()
            // More results on their way: a row at the end of the grid.
            footer: Item {
                width: grid.width
                height: (openverse.imagesBusy || panel.loadFailed) && panel.items.length > 0 ? 44 : 0
                Row {
                    anchors.centerIn: parent
                    spacing: 8
                    visible: openverse.imagesBusy && panel.items.length > 0
                    Spinner { size: 16; visible: parent.visible }
                    Text { text: qsTr("Loading more…"); color: Style.textDim; font.pixelSize: Style.small; anchors.verticalCenter: parent.verticalCenter }
                }
                PButton {
                    anchors.centerIn: parent
                    visible: !openverse.imagesBusy && panel.loadFailed && panel.items.length > 0
                    text: qsTr("Retry")
                    onClicked: panel.more()
                }
            }
            // The first page loading, nothing found, or an error: in the middle.
            Column {
                objectName: "stockImagesState"
                parent: grid // over the view, not scrolling with its content
                anchors.centerIn: parent
                width: Math.min(parent.width - 24, 280)
                spacing: 10
                visible: panel.items.length === 0 && (openverse.imagesBusy || panel.message !== "")
                Spinner { anchors.horizontalCenter: parent.horizontalCenter; size: 26; visible: openverse.imagesBusy }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: openverse.imagesBusy ? (panel.query !== "" ? qsTr("Searching Openverse for “%1”…").arg(panel.query) : qsTr("Loading images…")) : panel.message
                    color: Style.textDim
                    font.pixelSize: Style.body
                }
                // A failed search (offline, rate-limited) can be tried again
                // without retyping it.
                PButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: !openverse.imagesBusy && panel.loadFailed && panel.items.length === 0
                    text: qsTr("Retry")
                    onClicked: panel.reload()
                }
            }
            delegate: Item {
                id: cell
                required property int index
                required property var modelData
                readonly property var item: modelData || ({})
                readonly property bool loading: panel.pending[item.id] !== undefined
                width: grid.cellWidth
                height: grid.cellHeight
                Rectangle {
                    id: tile
                    anchors.fill: parent
                    anchors.margins: 3
                    radius: 5
                    color: Style.field
                    clip: true
                    // A soft pulse where the thumbnail will be, until it's in.
                    Rectangle {
                        id: pulse
                        anchors.fill: parent
                        visible: thumb.status !== Image.Ready
                        color: Style.raised
                        SequentialAnimation on opacity {
                            running: pulse.visible && thumb.status === Image.Loading
                            loops: Animation.Infinite
                            NumberAnimation { from: 0.45; to: 1; duration: 650; easing.type: Easing.InOutSine }
                            NumberAnimation { from: 1; to: 0.45; duration: 650; easing.type: Easing.InOutSine }
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: thumb.status === Image.Error
                            text: qsTr("No preview")
                            color: Style.textFaint
                            font.pixelSize: Style.small
                        }
                    }
                    Image {
                        id: thumb
                        anchors.fill: parent
                        source: cell.item.thumb || ""
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        cache: true
                        // Whole pixels: a fractional cell width asked again on every resize.
                        // Bucketed (a resize doesn't re-request each still)
                        // and at the screen's density, so 2x isn't blurry.
                        sourceSize.width: Math.ceil(width * Screen.devicePixelRatio / 50) * 50
                        opacity: status === Image.Ready ? 1 : 0
                        Behavior on opacity { NumberAnimation { duration: Style.motion(140) } }
                    }
                    Rectangle {
                        anchors.fill: parent
                        color: "transparent"
                        radius: 5
                        border.width: hover.hovered ? 2 : 0
                        border.color: Style.accent
                    }
                    Rectangle {
                        visible: hover.hovered
                        anchors.left: parent.left
                        anchors.bottom: parent.bottom
                        anchors.margins: 4
                        width: licenseText.implicitWidth + 8
                        height: 16
                        radius: 3
                        color: Qt.rgba(0, 0, 0, 0.65)
                        Text { id: licenseText; anchors.centerIn: parent; text: cell.item.license || ""; color: "white"; font.pixelSize: Style.small - 1 }
                    }
                    Rectangle {
                        visible: cell.loading
                        anchors.fill: parent
                        color: Qt.rgba(0, 0, 0, 0.5)
                        Column {
                            anchors.centerIn: parent
                            spacing: 6
                            Spinner { anchors.horizontalCenter: parent.horizontalCenter; size: 20; color: "white"; visible: cell.loading }
                            Text { text: qsTr("Downloading…"); color: "white"; font.pixelSize: Style.small }
                        }
                    }
                    HoverHandler { id: hover }
                    PTip { visible: hover.hovered; text: (cell.item.title || "") + (cell.item.creator ? " — " + cell.item.creator : "") }
                    MouseArea {
                        id: press
                        anchors.fill: parent
                        property point start
                        property bool wantsDrag: false
                        // Fetched only once a drag really starts: a click to look or pick
                        // wrote the full file into the project folder.
                        onPressed: (event) => { start = Qt.point(event.x, event.y); wantsDrag = false }
                        onPositionChanged: (event) => {
                            if (!pressed || dragger.Drag.active || Math.abs(event.x - start.x) + Math.abs(event.y - start.y) < 6)
                                return
                            if (!wantsDrag)
                                panel.want(cell.item, "drag")
                            wantsDrag = true
                            cell.tryDrag()
                        }
                        onReleased: wantsDrag = false
                        onDoubleClicked: panel.want(cell.item, "import")
                    }
                    Row {
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.margins: 4
                        spacing: 2
                        visible: hover.hovered && !cell.loading
                        IconButton { icon: "plus"; iconSize: 12; tip: qsTr("Import into the project"); onClicked: panel.want(cell.item, "import") }
                        IconButton { icon: "insert"; iconSize: 12; tip: qsTr("Put at the playhead"); onClicked: panel.want(cell.item, "insert") }
                    }
                }
                Item {
                    id: dragger
                    property string fileUrl
                    Drag.dragType: Drag.Automatic
                    Drag.supportedActions: Qt.CopyAction
                    Drag.mimeData: ({ "text/uri-list": fileUrl })
                    Drag.hotSpot: Qt.point(Ui.dragThumb / 2, Ui.dragThumb / 2)
                }
                function tryDrag() {
                    const path = panel.ready[cell.item.id]
                    if (!path || !press.pressed || !press.wantsDrag || dragger.Drag.active)
                        return
                    dragger.fileUrl = "file://" + encodeURI(path)
                    Ui.dragWithThumb(dragger, thumb.status === Image.Ready ? thumb : tile, () => press.pressed && press.wantsDrag)
                }
                Connections { target: panel; function onReadyChanged() { cell.tryDrag() } }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: openverse.imagesBusy ? qsTr("Searching…") : panel.message
                color: Style.textDim
                font.pixelSize: Style.small
                elide: Text.ElideRight
            }
            Text { text: qsTr("Openverse"); color: Style.textFaint; font.pixelSize: Style.small; font.weight: Font.DemiBold }
        }
    }
}
