import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Qt.labs.folderlistmodel

// Premiere's Media Browser: walk the disk, preview a file in the Source
// monitor without importing it, and import files or whole folders (as bins)
// with a double-click, the Import button or a drag into the Project panel.
Item {
    id: browser
    // Movies, or home where there's no Movies folder (a missing folder
    // showed the app's working directory instead).
    property url folder: prefs.fileExists(Ui.localPath(StandardPaths.writableLocation(StandardPaths.MoviesLocation)))
                         ? StandardPaths.writableLocation(StandardPaths.MoviesLocation) : StandardPaths.writableLocation(StandardPaths.HomeLocation)
    property var picked: []
    readonly property string folderPath: Ui.localPath(folder)
    // #73: Quick Places with Downloads first, plus user-pinned favourites & newest-first sort toggle.
    property bool sortNewestFirst: true
    property var pinnedFolders: prefs.browserFavorites || []
    readonly property var places: [
        { name: qsTr("Downloads"), url: StandardPaths.writableLocation(StandardPaths.DownloadLocation) },
        { name: qsTr("Desktop"), url: StandardPaths.writableLocation(StandardPaths.DesktopLocation) },
        { name: qsTr("Movies"), url: StandardPaths.writableLocation(StandardPaths.MoviesLocation) },
        { name: qsTr("Music"), url: StandardPaths.writableLocation(StandardPaths.MusicLocation) },
        { name: qsTr("Pictures"), url: StandardPaths.writableLocation(StandardPaths.PicturesLocation) },
        { name: qsTr("Home"), url: StandardPaths.writableLocation(StandardPaths.HomeLocation) }
    ].concat(project.path !== "" ? [{ name: qsTr("Project Folder"), url: "file://" + project.path.substring(0, project.path.lastIndexOf("/")) }] : [])
     .concat((pinnedFolders || []).map(p => ({ name: p.substring(p.lastIndexOf("/") + 1) || p, url: Ui.fileUrl(p), pinned: true, path: p })))
    function togglePinCurrent() {
        const cur = folderPath
        if (!cur) return
        const list = (prefs.browserFavorites || []).slice()
        const i = list.indexOf(cur)
        if (i >= 0) list.splice(i, 1); else list.push(cur)
        prefs.set("browserFavorites", list)
        pinnedFolders = list
    }
    function pathOf(url) { return Ui.localPath(url) }
    // Import mode hands the files to its own settings instead.
    property var importHandler: null
    function importFiles(paths) {
        if (!paths.length)
            return
        if (importHandler)
            importHandler(paths)
        else
            mediaPool.importFiles(paths, Ui.projectBin)
    }
    function importPicked() { importFiles(picked.length ? picked : []) }

    // The keyboard (panel.browser.*): Shift+Left and Shift+Right pick the
    // directory list or the media list, Up and Down move in it, Enter
    // opens a folder or imports a file, Shift+O shows it in the Source monitor.
    property string focusList: "media"
    property int cursor: -1
    onFolderChanged: cursor = -1
    function activate() {
        Ui.activePanel = "browser"
        browser.forceActiveFocus()
    }
    // Shift-click and Shift+Up/Down pick the run from the anchor (the last
    // plain pick), as the Project panel does.
    property int anchor: -1
    function pickRange(index) {
        if (!files || index < 0 || index >= files.count)
            return
        if (anchor < 0)
            anchor = cursor >= 0 ? cursor : index
        const run = []
        for (let i = Math.min(anchor, index); i <= Math.max(anchor, index); ++i)
            run.push(pathOf(files.get(i, "fileUrl")))
        cursor = index
        picked = run
        list.positionViewAtIndex(index, ListView.Contain)
    }
    function pick(index) {
        if (!files || index < 0 || index >= files.count)
            return
        cursor = index
        anchor = index
        const path = pathOf(files.get(index, "fileUrl"))
        picked = [path]
        if (!files.get(index, "fileIsDir") && !/\.(a1edit|pcro)$/i.test(path))
            previewLater(path)
        list.positionViewAtIndex(index, ListView.Contain)
    }
    // The Source monitor opens the file once the cursor settles: holding
    // Down through a folder opened a decoder for every file passed.
    property string previewPath: ""
    function previewLater(path) {
        previewPath = path
        previewTimer.restart()
    }
    Timer { id: previewTimer; interval: 200; onTriggered: if (browser.previewPath !== "") session.previewFile(browser.previewPath) }
    function command(name) {
        const placeIndex = places.findIndex(p => pathOf(p.url) === folderPath)
        switch (name) {
        case "directoryList": focusList = "directory"; break
        case "mediaList":
            focusList = "media"
            if (cursor < 0)
                pick(0)
            break
        case "up": case "down": {
            const step = name === "down" ? 1 : -1
            if (focusList === "directory")
                folder = places[Math.max(0, Math.min(places.length - 1, placeIndex < 0 ? 0 : placeIndex + step))].url
            else if (!files)
                break
            else if (keymap.keyboardModifiers() & Qt.ShiftModifier)
                pickRange(Math.max(0, Math.min(files.count - 1, cursor < 0 ? 0 : cursor + step)))
            else
                pick(Math.max(0, Math.min(files.count - 1, cursor < 0 ? 0 : cursor + step)))
            break
        }
        case "open":
            if (focusList === "media" && cursor >= 0 && files) {
                const path = pathOf(files.get(cursor, "fileUrl"))
                if (files.get(cursor, "fileIsDir"))
                    folder = files.get(cursor, "fileUrl")
                else if (/\.(a1edit|pcro)$/i.test(path))
                    Ui.run("internal.openPath:" + path)
                else
                    browser.importFiles([path])
            }
            break
        case "import": importPicked(); break
        case "openInSource":
            if (picked.length > 0 && !/\.(a1edit|pcro)$/i.test(picked[0])) {
                session.previewFile(picked[0])
                Ui.activeMonitor = "source"
                Ui.showSourceTab()
            }
            break
        }
    }
    PanelKeys { id: keys; panel: "browser" }
    Keys.onShortcutOverride: (event) => keys.override(event)
    Keys.onPressed: (event) => keys.press(event)

    // The folder's files, made only while the browser shows and its folder
    // exists. A FolderListModel watches its folder, so the Import page,
    // hidden but kept, redrew whenever a file came or went there (a project
    // saved next to others: a frame each, no one looking). And given a
    // missing folder it lists and watches the app's working directory,
    // where "Folder not found." belongs.
    Loader {
        id: filesLoader
        active: browser.visible && browser.folderPath !== "" && prefs.fileExists(browser.folderPath)
        sourceComponent: FolderListModel {
            folder: browser.folder
            showDirsFirst: true
            showDotAndDotDot: false
            showHidden: false
            sortField: browser.sortNewestFirst ? FolderListModel.Time : FolderListModel.Name
            sortReversed: false
            nameFilters: ["*.mp4", "*.mov", "*.mkv", "*.webm", "*.avi", "*.mxf", "*.m4v", "*.mts", "*.m2ts", "*.mpg", "*.wmv",
                          "*.wav", "*.mp3", "*.aac", "*.m4a", "*.flac", "*.ogg", "*.opus", "*.aif", "*.aiff",
                          "*.png", "*.jpg", "*.jpeg", "*.tif", "*.tiff", "*.bmp", "*.gif", "*.webp", "*.svg", "*.a1edit", "*.pcro",
                          "*.heic", "*.heif", "*.avif", "*.jxl", "*.tga", "*.ico", "*.icns", "*.psd", "*.exr", "*.dpx", "*.jp2", "*.dng", "*.cine", "*.dv", "*.m2t", "*.vob", "*.wma", "*.caf", "*.bwf",
                          "*.MP4", "*.MOV", "*.MKV", "*.WAV", "*.MP3", "*.PNG", "*.JPG", "*.JPEG"]
            caseSensitive: false
        }
    }
    readonly property var files: filesLoader.item

    RowLayout {
        anchors.fill: parent
        spacing: 0
        // Places.
        Rectangle {
            Layout.preferredWidth: 130
            Layout.fillHeight: true
            color: Style.panelAlt
            // Which list the keyboard is in.
            Rectangle {
                anchors.right: parent.right
                width: 2
                height: parent.height
                color: Style.accent
                visible: Ui.activePanel === "browser"
                opacity: browser.focusList === "directory" ? 1 : 0.25
            }
            Column {
                anchors.fill: parent
                anchors.topMargin: 6
                Repeater {
                    model: browser.places
                    Rectangle {
                        required property var modelData
                        width: parent.width
                        height: 24
                        color: browser.pathOf(modelData.url) === browser.folderPath ? Style.selection : placeMouse.containsMouse ? Style.hover : "transparent"
                        Icon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: "folder"; size: 12; color: Style.binColor }
                        Text { x: 26; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 30; text: modelData.name; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                        MouseArea { id: placeMouse; anchors.fill: parent; hoverEnabled: true; onClicked: { browser.activate(); browser.focusList = "directory"; browser.folder = modelData.url } }
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 6
                spacing: 4
                IconButton {
                    icon: "chevronUp"
                    iconSize: 11
                    tip: qsTr("Up one folder")
                    enabled: browser.folderPath !== "/"
                    onClicked: browser.folder = Ui.fileUrl(browser.folderPath.substring(0, browser.folderPath.lastIndexOf("/")) || "/")
                }
                PTextField {
                    Layout.fillWidth: true
                    text: browser.folderPath
                    onAccepted: browser.folder = Ui.fileUrl(text)
                }
                IconButton {
                    objectName: "browserSortRecent"
                    chip: true
                    text: browser.sortNewestFirst ? qsTr("Recent") : qsTr("A–Z")
                    implicitHeight: 22
                    checked: browser.sortNewestFirst
                    tip: qsTr("Toggle Newest First vs Name sort")
                    onClicked: browser.sortNewestFirst = !browser.sortNewestFirst
                }
                IconButton {
                    objectName: "browserPinFolder"
                    chip: true
                    icon: "star"
                    iconSize: 12
                    implicitWidth: 22
                    implicitHeight: 22
                    checked: (browser.pinnedFolders || []).indexOf(browser.folderPath) >= 0
                    tip: checked ? qsTr("Remove from Favourites") : qsTr("Add to Favourites")
                    onClicked: browser.togglePinCurrent()
                }
            }
            ListView {
                WheelScroller {}
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: files
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: PScrollBar {}
                delegate: Rectangle {
                    id: row
                    required property string fileName
                    required property url fileUrl
                    required property bool fileIsDir
                    required property int index
                    readonly property string path: browser.pathOf(fileUrl)
                    readonly property bool chosen: browser.picked.includes(path)
                    width: ListView.view.width
                    height: 24
                    color: chosen ? Style.selection : rowMouse.containsMouse ? Style.hover : index % 2 ? Style.panelAlt : "transparent"
                    Icon {
                        x: 8
                        anchors.verticalCenter: parent.verticalCenter
                        name: row.fileIsDir ? "folder" : /\.(wav|mp3|aac|m4a|flac|ogg|opus|aif|aiff)$/i.test(row.fileName) ? "wave" : "film"
                        size: 12
                        color: row.fileIsDir ? Style.binColor : Style.textDim
                    }
                    Text { x: 26; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 34; text: row.fileName; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideMiddle }
                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        drag.target: row.fileIsDir ? null : dragProxy
                        onClicked: (event) => {
                            browser.activate()
                            browser.focusList = "media"
                            if (event.modifiers & Qt.ShiftModifier) {
                                browser.pickRange(row.index)
                            } else if (event.modifiers & Qt.ControlModifier) {
                                browser.cursor = row.index
                                browser.anchor = row.index
                                browser.picked = row.chosen ? browser.picked.filter(p => p !== row.path) : browser.picked.concat([row.path])
                            } else {
                                browser.cursor = row.index
                                browser.anchor = row.index
                                browser.picked = [row.path]
                            }
                            if (!row.fileIsDir && !/\.(a1edit|pcro)$/i.test(row.fileName))
                                browser.previewLater(row.path)
                            if (event.button === Qt.RightButton) {
                                browser.menuPath = row.path
                                browser.menuIsDir = row.fileIsDir
                                rowMenu.popup()
                            }
                        }
                        onReleased: { dragProxy.x = 0; dragProxy.y = 0 }
                        onDoubleClicked: {
                            if (row.fileIsDir)
                                browser.folder = row.fileUrl
                            else if (/\.(a1edit|pcro)$/i.test(row.fileName))
                                Ui.run("internal.openPath:" + row.path)
                            else
                                browser.importFiles([row.path])
                        }
                    }
                    // Dragged out: the picked files as file URLs, which the
                    // Project panel and the timeline take as an import.
                    Item {
                        id: dragProxy
                        width: parent.width
                        height: parent.height
                        Drag.active: rowMouse.drag.active
                        Drag.dragType: Drag.Automatic
                        Drag.supportedActions: Qt.CopyAction
                        Drag.mimeData: ({ "text/uri-list": (browser.picked.includes(row.path) ? browser.picked : [row.path]).map(p => Ui.fileUrl(p)).join("\r\n") })
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: list.count === 0
                    // A typo'd or unreadable folder says so (it looked empty).
                    text: list.count === 0 && browser.folderPath !== "" && !prefs.fileExists(browser.folderPath) ? qsTr("Folder not found.") : qsTr("No media here.")
                    color: Style.textFaint
                    font.pixelSize: Style.body
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 30
                color: Style.header
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 6
                    Text { Layout.fillWidth: true; text: qsTr("%n selected", "", browser.picked.length); color: Style.textDim; font.pixelSize: Style.small }
                    PButton { text: qsTr("Import"); enabled: browser.picked.length > 0; onClicked: browser.importPicked() }
                }
            }
        }
    }
    // One menu for every row (each row had its own), for the row last
    // right-clicked.
    property string menuPath: ""
    property bool menuIsDir: false
    PMenu {
        id: rowMenu
        PMenuItem { text: qsTr("Import"); onTriggered: browser.importPicked() }
        PMenuItem { enabled: !browser.menuIsDir; text: qsTr("Open in Source Monitor"); onTriggered: session.previewFile(browser.menuPath) }
        PMenuItem { text: qsTr("Reveal in File Manager"); onTriggered: theme.revealInFileManager(browser.menuPath !== "" ? browser.menuPath : browser.folderPath) }
    }
}
