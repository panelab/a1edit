import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window
import A1Edit

// The GIFs panel (KLIPY), docked like Stock Images and Stock Audio: search (Trending when empty),
// stills in a grid that play while the pointer is over them, and each one
// dragged onto the timeline or the Project panel, or imported (or put at
// the playhead) with its buttons. A GIF downloads (MP4, or GIF to keep
// transparency) when it's first pressed, into the project's KLIPY Media
// folder (Movies/A1Edit KLIPY for an unsaved project), and KLIPY hears
// that it was used. KLIPY's key is free (partner.klipy.com).
Rectangle {
    id: gifs
    objectName: "gifsPanel"
    color: Style.panel

    property string query: ""
    property int page: 0
    property bool hasNext: false
    property var items: []
    property string message: ""
    property bool loadFailed: false
    // MP4 imports as video; GIF keeps a sticker's transparency.
    property string importFormat: "mp4"
    property string contentFilter: "medium"
    readonly property bool keyed: klipy.apiKey !== ""
    // Where downloads go: next to a saved project, else in Movies.
    readonly property string folder: project.path !== ""
        ? project.path.substring(0, project.path.lastIndexOf("/")) + "/KLIPY Media"
        : Ui.localPath(StandardPaths.writableLocation(StandardPaths.MoviesLocation)) + "/A1Edit KLIPY"
    // slug -> local path, once downloaded; and what to do when it lands.
    property var ready: ({})
    property var pending: ({}) // slug -> "import" | "insert" | "drag"

    // File > Search GIFs: the panel comes forward with its search ready.
    function open() {
        Ui.showPanel("gifs")
        Qt.callLater(() => {
            const field = keyed ? searchField : keyField
            field.forceActiveFocus()
            field.selectAll()
        })
    }
    // Nothing is asked of KLIPY until the panel is on show.
    onVisibleChanged: if (visible && keyed && items.length === 0 && !klipy.busy) reload()
    function reload() {
        page = 0
        hasNext = false
        items = []
        message = ""
        loadFailed = false
        more()
    }
    function more() {
        if (!keyed || klipy.busy)
            return
        loadFailed = false
        klipy.search(query, page + 1, contentFilter)
    }
    function urlFor(item) { return importFormat === "gif" ? item.gif : item.mp4 }
    // Brings the GIF down (once) and then does `then`: "import", "insert" or "drag".
    function want(item, then) {
        const path = klipy.fetchedPath(item.slug, urlFor(item), folder)
        if (ready[item.slug] === path) {
            finish(item, then, path)
            return
        }
        const p = Object.assign({}, pending)
        p[item.slug] = { then: then, item: item }
        pending = p
        klipy.fetch(item.slug, urlFor(item), folder)
    }
    function finish(item, then, path) {
        if (then === "import" || then === "insert") {
            if (!mediaPool.paths().includes(path) && !mediaPool.addNow(path, 0)) {
                message = qsTr("Couldn't import %1.").arg(item.title || item.slug)
                return
            }
            if (then === "insert") {
                timeline.beginGesture()
                timeline.placeMedia(path, program.position, -1, false)
                timeline.endGesture()
            }
            klipy.share(item.slug, query)
            message = then === "insert" ? qsTr("“%1” is on the timeline at the playhead.").arg(item.title || item.slug)
                                        : qsTr("“%1” is in the project.").arg(item.title || item.slug)
        }
    }
    Connections {
        target: klipy
        function onResults(q, pageNumber, list, more) {
            if (q !== gifs.query.trim())
                return
            gifs.items = pageNumber <= 1 ? list : gifs.items.concat(list)
            gifs.page = pageNumber
            gifs.hasNext = more
            gifs.loadFailed = false
            gifs.message = gifs.items.length === 0 ? qsTr("No GIFs found.") : ""
        }
        function onFailed(text) {
            gifs.loadFailed = true
            gifs.message = text
        }
        function onFetched(slug, path) {
            const r = Object.assign({}, gifs.ready)
            r[slug] = path
            gifs.ready = r
            const p = gifs.pending[slug]
            if (!p)
                return
            const rest = Object.assign({}, gifs.pending)
            delete rest[slug]
            gifs.pending = rest
            gifs.finish(p.item, p.then, path)
        }
        function onFetchFailed(slug, text) {
            const rest = Object.assign({}, gifs.pending)
            delete rest[slug]
            gifs.pending = rest
            gifs.message = text
        }
    }
    // Typing searches once it pauses.
    Timer { id: debounce; interval: 300; onTriggered: gifs.reload() }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6

        // The search on its own row and the two choices under it once the
        // panel is too narrow for all three side by side.
        GridLayout {
            Layout.fillWidth: true
            columns: gifs.width < 460 ? 2 : 3
            columnSpacing: 4
            rowSpacing: 4
            PTextField {
                id: searchField
                objectName: "gifSearchField"
                Layout.fillWidth: true
                Layout.columnSpan: gifs.width < 460 ? 2 : 1
                enabled: gifs.keyed
                // KLIPY's attribution asks for exactly this placeholder.
                placeholderText: qsTr("Search KLIPY")
                onTextEdited: { gifs.query = text.trim(); debounce.restart() }
                Keys.onReturnPressed: { debounce.stop(); gifs.reload() }
                Keys.onDownPressed: grid.forceActiveFocus()
            }
            PComboBox {
                objectName: "gifContentFilter"
                Layout.preferredWidth: 130
                Layout.fillWidth: gifs.width < 460
                enabled: gifs.keyed
                tip: qsTr("Content filter")
                readonly property var values: ["off", "low", "medium", "high"]
                model: [qsTr("Filter: Off"), qsTr("Filter: Low"), qsTr("Filter: Medium"), qsTr("Filter: High")]
                currentIndex: values.indexOf(gifs.contentFilter)
                onActivated: (index) => { gifs.contentFilter = values[index]; gifs.reload() }
            }
            PComboBox {
                objectName: "gifImportFormat"
                Layout.preferredWidth: 130
                Layout.fillWidth: gifs.width < 460
                tip: qsTr("Import as")
                model: [qsTr("Import MP4"), qsTr("Import GIF")]
                currentIndex: gifs.importFormat === "gif" ? 1 : 0
                onActivated: (index) => gifs.importFormat = index === 1 ? "gif" : "mp4"
            }
        }

        // No key yet: where to get the free one.
        Rectangle {
            objectName: "gifKeySetup"
            visible: !gifs.keyed
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Style.field
            border.color: Style.fieldBorder
            radius: 6
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - 24, 440)
                spacing: 10
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Search GIFs with KLIPY")
                    color: Style.strong
                    font.pixelSize: Style.title + 2
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Style.textDim
                    font.pixelSize: Style.body
                    text: qsTr("KLIPY's API is free. Create a platform under API Keys in the KLIPY Partner Panel and paste its key here. A new key allows 100 searches an hour; ask for Production access in the panel to lift that, also free.")
                }
                PButton {
                    text: qsTr("Open KLIPY Partner Panel")
                    onClicked: Qt.openUrlExternally("https://partner.klipy.com/")
                }
                RowLayout {
                    Layout.fillWidth: true
                    PTextField {
                        id: keyField
                        objectName: "gifKeyField"
                        Layout.fillWidth: true
                        placeholderText: qsTr("KLIPY API key")
                        echoMode: TextInput.Password
                        Keys.onReturnPressed: saveKey.clicked()
                    }
                    PButton {
                        id: saveKey
                        text: qsTr("Save")
                        primary: true
                        enabled: keyField.text.trim() !== ""
                        onClicked: {
                            klipy.apiKey = keyField.text
                            keyField.text = ""
                            gifs.reload()
                            Qt.callLater(() => searchField.forceActiveFocus())
                        }
                    }
                }
            }
        }

        GridView {
            id: grid
            objectName: "gifGrid"
            visible: gifs.keyed
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            readonly property int columns: Math.max(2, Math.floor(width / 150))
            cellWidth: Math.floor(width / columns)
            cellHeight: cellWidth
            // Keyed by slug: a new page appends tiles instead of rebuilding them.
            model: KeyedListModel { keyProperty: "slug"; values: gifs.items }
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            WheelScroller {}
            // The keyboard: arrows move a visible highlight, Enter imports
            // the GIF, Up from the top row goes back to the search field.
            keyNavigationEnabled: true
            currentIndex: -1
            onActiveFocusChanged: if (activeFocus && currentIndex < 0 && count > 0) currentIndex = 0
            highlightFollowsCurrentItem: true
            highlight: Rectangle { color: "transparent"; border.color: Style.accent; border.width: 2; radius: 7; visible: grid.activeFocus; z: 5 }
            Keys.onReturnPressed: if (currentIndex >= 0) gifs.want(gifs.items[currentIndex], "import")
            Keys.onEnterPressed: if (currentIndex >= 0) gifs.want(gifs.items[currentIndex], "import")
            Keys.onUpPressed: (event) => {
                if (currentIndex < columns) {
                    searchField.forceActiveFocus()
                    return
                }
                event.accepted = false
            }
            // Loading, empty and error states in the grid itself, as the
            // stock panels show them.
            Column {
                objectName: "gifState"
                parent: grid // over the view, not scrolling with its content
                anchors.centerIn: parent
                width: Math.min(parent.width - 24, 280)
                spacing: 10
                visible: gifs.items.length === 0 && (klipy.busy || gifs.message !== "")
                Spinner { anchors.horizontalCenter: parent.horizontalCenter; size: 26; visible: klipy.busy }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: klipy.busy ? qsTr("Loading GIFs…") : gifs.message
                    color: Style.textDim
                    font.pixelSize: Style.body
                }
                PButton {
                    objectName: "gifRetryButton"
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: !klipy.busy && gifs.loadFailed && gifs.items.length === 0
                    text: qsTr("Retry")
                    onClicked: gifs.reload()
                }
            }
            footer: Item {
                width: grid.width
                height: (klipy.busy || gifs.loadFailed) && gifs.items.length > 0 ? 36 : 0
                Row {
                    anchors.centerIn: parent
                    spacing: 8
                    visible: klipy.busy && gifs.items.length > 0
                    Spinner { size: 16; visible: parent.visible }
                    Text { text: qsTr("Loading more…"); color: Style.textDim; font.pixelSize: Style.small; anchors.verticalCenter: parent.verticalCenter }
                }
                PButton {
                    anchors.centerIn: parent
                    visible: !klipy.busy && gifs.loadFailed && gifs.items.length > 0
                    text: qsTr("Retry")
                    onClicked: gifs.more()
                }
            }
            // The next page as the end comes near.
            onContentYChanged: if (gifs.hasNext && !gifs.loadFailed && !klipy.busy && contentY + height > contentHeight - cellHeight * 2) gifs.more()
            delegate: Item {
                id: cell
                required property int index
                required property var modelData
                readonly property var item: modelData || ({})
                readonly property bool loading: gifs.pending[item.slug] !== undefined
                width: grid.cellWidth
                height: grid.cellHeight
                Rectangle {
                    id: tile
                    anchors.fill: parent
                    anchors.margins: 3
                    radius: 6
                    color: Style.field
                    clip: true
                    property bool previewArmed: false
                    // Brief dwell before starting the animated GIF preview so
                    // sweeping the pointer across tiles doesn't fire dozens of downloads.
                    Timer {
                        id: hoverDelay
                        interval: 150
                        onTriggered: tile.previewArmed = true
                    }
                    // A still until the pointer rests over it: thirty GIFs playing
                    // at once cost the CPU for nothing.
                    Image {
                        id: still
                        anchors.fill: parent
                        source: cell.item.thumb || ""
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        cache: true
                        sourceSize.width: Math.ceil(width * Screen.devicePixelRatio / 50) * 50
                        visible: !play.visible || play.status !== AnimatedImage.Ready
                    }
                    AnimatedImage {
                        id: play
                        anchors.fill: parent
                        visible: tile.previewArmed && hover.hovered && (cell.item.preview || "") !== ""
                        source: visible ? cell.item.preview : ""
                        fillMode: Image.PreserveAspectCrop
                        playing: visible
                        asynchronous: true
                    }
                    Rectangle {
                        anchors.fill: parent
                        color: "transparent"
                        radius: 6
                        border.width: hover.hovered ? 2 : 0
                        border.color: Style.accent
                    }
                    // Downloading.
                    Rectangle {
                        visible: cell.loading
                        anchors.fill: parent
                        color: Qt.rgba(0, 0, 0, 0.45)
                        Text { anchors.centerIn: parent; text: qsTr("Downloading…"); color: "white"; font.pixelSize: Style.small }
                    }
                    HoverHandler {
                        id: hover
                        onHoveredChanged: {
                            if (hovered) {
                                hoverDelay.restart()
                            } else {
                                hoverDelay.stop()
                                tile.previewArmed = false
                            }
                        }
                    }
                    PTip { visible: hover.hovered && (cell.item.title || "") !== ""; text: cell.item.title || "" }
                    // A drag (past the threshold) starts the download, and carries
                    // the file once it's there (onto the timeline or the Project
                    // panel); a click alone fetches nothing.
                    MouseArea {
                        id: press
                        anchors.fill: parent
                        property point start
                        property bool wantsDrag: false
                        onPressed: (event) => {
                            start = Qt.point(event.x, event.y)
                            wantsDrag = false
                        }
                        onPositionChanged: (event) => {
                            if (!pressed || dragger.Drag.active)
                                return
                            if (Math.abs(event.x - start.x) + Math.abs(event.y - start.y) < 6)
                                return
                            if (!wantsDrag)
                                gifs.want(cell.item, "drag")
                            wantsDrag = true
                            cell.tryDrag()
                        }
                        onReleased: wantsDrag = false
                        onDoubleClicked: gifs.want(cell.item, "import")
                    }
                    Row {
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.margins: 6
                        spacing: 4
                        visible: hover.hovered && !cell.loading
                        IconButton { icon: "plus"; iconSize: 12; tip: qsTr("Import into the project"); onClicked: gifs.want(cell.item, "import") }
                        IconButton { icon: "insert"; iconSize: 12; tip: qsTr("Put at the playhead"); onClicked: gifs.want(cell.item, "insert") }
                    }
                }
                // The file being dragged (the platform's drag, so it reaches
                // the main window's drop areas as a file from Finder would).
                Item {
                    id: dragger
                    property string fileUrl
                    Drag.dragType: Drag.Automatic
                    Drag.supportedActions: Qt.CopyAction
                    Drag.mimeData: ({ "text/uri-list": fileUrl })
                    Drag.hotSpot: Qt.point(Ui.dragThumb / 2, Ui.dragThumb / 2)
                    Drag.onDragFinished: (action) => { if (action === Qt.CopyAction) klipy.share(cell.item.slug, gifs.query) }
                }
                function tryDrag() {
                    const path = gifs.ready[cell.item.slug]
                    if (!path || !press.pressed || !press.wantsDrag || dragger.Drag.active)
                        return
                    dragger.fileUrl = "file://" + encodeURI(path)
                    Ui.dragWithThumb(dragger, play.visible && play.status === AnimatedImage.Ready ? play : still, () => press.pressed && press.wantsDrag)
                }
                // The download landed while the button is still down: drag now.
                Connections {
                    target: gifs
                    function onReadyChanged() { cell.tryDrag() }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: klipy.busy ? qsTr("Searching…") : gifs.message
                color: Style.textDim
                font.pixelSize: Style.small
                elide: Text.ElideRight
            }
            Text {
                visible: gifs.keyed
                text: qsTr("Forget key")
                color: Style.textDim
                font.pixelSize: Style.small
                font.underline: forget.containsMouse
                MouseArea { id: forget; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: { klipy.apiKey = ""; gifs.items = [] } }
            }
            Text {
                // KLIPY's attribution.
                text: qsTr("Powered by KLIPY")
                color: Style.textFaint
                font.pixelSize: Style.small
                font.weight: Font.DemiBold
            }
        }
    }
}
