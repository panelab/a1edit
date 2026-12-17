import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Production panel: the projects of the open production, each
// with its sequences and media. Double-click a project to open it; from
// another project, reference a sequence here or import its media (same
// files, same shared media cache); move a bin of the open project into
// another one from its menu, or by dragging the bin onto it. Folders are
// real folders inside the production folder: drag a project onto one (or
// use its menu) to move it there.
Item {
    id: panel
    // The pool's paths as a set, once per pool change: each row asked for a
    // fresh copy of the whole list twice, on every probe of an import.
    readonly property var poolPaths: { mediaPool.revision; return new Set(mediaPool.paths()) }
    property var expanded: ({})
    property var collapsedFolders: ({})
    // Folder headers and the projects under them, in one list; rebuilt only
    // when the production's listing changes (a 5 s poll that found nothing
    // new keeps it). A folded folder hides everything below it.
    readonly property var rows: {
        const projects = production.projects, folders = production.folders
        const byFolder = {}
        for (const p of projects)
            (byFolder[p.folder || ""] = byFolder[p.folder || ""] || []).push(p)
        const out = []
        const hidden = (folder) => {
            const parts = folder.split("/")
            for (let i = 1; i < parts.length; ++i)
                if (collapsedFolders[parts.slice(0, i).join("/")])
                    return true
            return false
        }
        const addProjects = (folder, depth) => {
            for (const p of byFolder[folder] || [])
                out.push(Object.assign({ kind: "project", depth: depth }, p))
        }
        addProjects("", 0)
        for (const folder of folders) {
            if (hidden(folder))
                continue
            const depth = folder.split("/").length
            let count = 0
            for (const key in byFolder)
                if (key === folder || key.startsWith(folder + "/"))
                    count += byFolder[key].length
            out.push({ kind: "folder", folder: folder, name: folder.split("/").pop(), depth: depth - 1, count: count,
                       path: "folder:" + folder, current: false, inUseBy: "", sequences: [], bins: [], media: 0 })
            if (!collapsedFolders[folder])
                addProjects(folder, depth)
        }
        return out
    }
    function toggleFolder(folder) {
        const next = Object.assign({}, collapsedFolders)
        next[folder] = !next[folder]
        collapsedFolders = next
    }
    function moveProject(path, folder) {
        production.moveProject(path, folder)
    }
    function toggle(path) {
        const next = Object.assign({}, expanded)
        next[path] = !next[path]
        expanded = next
    }
    // A project's row opened out (a Search panel result points here), with
    // the folders above it unfolded so the row is there to open.
    function reveal(path) {
        const next = Object.assign({}, expanded)
        next[path] = true
        expanded = next
        const project = production.projects.find(p => p.path === path)
        const folder = project ? project.folder || "" : ""
        if (folder === "")
            return
        const open = Object.assign({}, collapsedFolders)
        const parts = folder.split("/")
        let changed = false
        for (let i = 1; i <= parts.length; ++i) {
            const above = parts.slice(0, i).join("/")
            if (open[above]) {
                delete open[above]
                changed = true
            }
        }
        if (changed)
            collapsedFolders = open
    }
    // Reveal in Project of a clip whose media lives in another project of
    // the production: that project opened up here, the file picked out.
    property string revealedMedia: ""
    function revealMedia(projectPath, mediaPath) {
        reveal(projectPath)
        revealedMedia = mediaPath || ""
    }
    // Asked for through Ui (Search, Reveal in Project), made or not yet.
    function takeReveal() {
        const r = Ui.productionReveal
        if (r && r.project)
            revealMedia(r.project, r.media)
    }
    Component.onCompleted: takeReveal()
    Connections {
        target: Ui
        function onProductionRevealChanged() { panel.takeReveal() }
    }
    function openProject(path) {
        Ui.collab.host.guardUnsaved(() => production.openProject(path))
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            visible: !production.active
            Layout.fillWidth: true
            Layout.margins: 8
            spacing: 8
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("No production is open. A production is a folder of projects (episodes, reels) that share one media cache and can use each other's sequences and media. Put it on a shared folder to work on it from several machines.")
            }
            RowLayout {
                spacing: 6
                PButton { text: qsTr("New Production..."); primary: true; onClicked: Ui.run("file.newProduction") }
                PButton { text: qsTr("Open Production..."); onClicked: Ui.run("file.openProduction") }
            }
        }

        RowLayout {
            visible: production.active
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            Icon { name: "folder"; size: 16; color: Style.textDim }
            Label {
                Layout.fillWidth: true
                text: production.name
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            IconButton {
                objectName: "productionNewFolder"
                icon: "folder"
                tip: qsTr("New Folder")
                onClicked: newDialog.ask(qsTr("New Folder"), qsTr("Folder %1").arg(production.folders.length + 1), (name) => production.newFolder(name))
            }
            IconButton { icon: "plus"; tip: qsTr("New Project"); onClicked: newDialog.ask(qsTr("New Project"), qsTr("Project %1").arg(production.projects.length + 1), (name) => production.newProject(name)) }
            IconButton {
                icon: "import"
                tip: qsTr("Add Project to Production")
                onClicked: Ui.collab.chooseFile(false, qsTr("Add Project to Production"), "", qsTr("A1Edit project"), ["*.a1edit"],
                                                    (path) => production.addProject(path))
            }
        }
        Label {
            visible: production.active
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            Layout.bottomMargin: 4
            text: qsTr("Media cache: %1").arg(production.cacheFolder)
            color: Style.textFaint
            font.pixelSize: Style.small
            elide: Text.ElideMiddle
        }

        ListView {
            id: list
            objectName: "productionList"
            visible: production.active
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: panel.rows
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            WheelScroller {}
            delegate: Column {
                id: entry
                required property var modelData
                required property int index
                readonly property bool isFolder: modelData.kind === "folder"
                readonly property bool open: !isFolder && !!panel.expanded[modelData.path]
                readonly property int indent: modelData.depth * 14
                width: ListView.view.width

                // A folder of the production: fold it, drop projects on it.
                Rectangle {
                    visible: entry.isFolder
                    width: parent.width
                    height: visible ? 26 : 0
                    color: folderDrop.containsDrag ? Qt.alpha(Style.accent, 0.3) : folderMouse.containsMouse ? Style.hover : "transparent"
                    MouseArea {
                        id: folderMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (event) => {
                            if (event.button === Qt.RightButton) {
                                folderMenuLoader.active = true
                                folderMenuLoader.item.popup()
                            } else {
                                panel.toggleFolder(entry.modelData.folder)
                            }
                        }
                    }
                    DropArea {
                        id: folderDrop
                        objectName: "productionFolderDrop"
                        anchors.fill: parent
                        keys: ["a1edit/production-project"]
                        enabled: entry.isFolder
                        onDropped: {
                            const item = Ui.dragMedia
                            if (item && item.productionProject)
                                panel.moveProject(item.productionProject, entry.modelData.folder)
                        }
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 6 + entry.indent
                        anchors.rightMargin: 6
                        spacing: 6
                        Icon { name: panel.collapsedFolders[entry.modelData.folder] ? "chevronRight" : "chevronDown"; size: 12; color: Style.textDim }
                        Icon { name: "folder"; size: 14; color: Style.textDim }
                        Label { Layout.fillWidth: true; text: entry.modelData.name; elide: Text.ElideRight }
                        Label {
                            text: entry.modelData.count === 1 ? qsTr("1 project") : qsTr("%1 projects").arg(entry.modelData.count)
                            color: Style.textFaint
                            font.pixelSize: Style.small
                        }
                    }
                    // One menu per folder, made on first right-click.
                    Loader {
                        id: folderMenuLoader
                        active: false
                        sourceComponent: PMenu {
                            PMenuItem {
                                text: qsTr("New Project Here...")
                                onTriggered: newDialog.ask(qsTr("New Project"), qsTr("Project %1").arg(production.projects.length + 1),
                                                           (name) => production.newProject(name, entry.modelData.folder))
                            }
                            PMenuItem {
                                text: qsTr("New Folder Inside...")
                                enabled: entry.modelData.depth < 2
                                onTriggered: newDialog.ask(qsTr("New Folder"), qsTr("Folder"), (name) => production.newFolder(name, entry.modelData.folder))
                            }
                            PMenuItem {
                                text: qsTr("Rename Folder...")
                                onTriggered: newDialog.ask(qsTr("Rename Folder"), entry.modelData.name, (name) => production.renameFolder(entry.modelData.folder, name))
                            }
                            PMenuSeparator {}
                            PMenuItem {
                                text: qsTr("Remove Folder")
                                enabled: entry.modelData.count === 0
                                onTriggered: production.removeFolder(entry.modelData.folder)
                            }
                        }
                    }
                }

                Rectangle {
                    visible: !entry.isFolder
                    width: parent.width
                    height: visible ? 28 : 0
                    color: drop.containsDrag ? Qt.alpha(Style.accent, 0.3) : entry.modelData.current ? Style.selection : rowMouse.containsMouse ? Style.hover : "transparent"
                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (event) => {
                            if (event.button === Qt.RightButton)
                                rowMenu.popup()
                            else
                                panel.toggle(entry.modelData.path)
                        }
                        onDoubleClicked: if (!entry.modelData.current) panel.openProject(entry.modelData.path)
                        // A closed project drags onto a folder to move there.
                        drag.target: entry.modelData.current ? null : Ui.dragProxy
                        onPressed: (event) => Ui.placeDragProxy(this, event.x, event.y)
                        onPositionChanged: (event) => Ui.followPointer(this, event.x, event.y)
                        drag.onActiveChanged: {
                            if (drag.active)
                                Ui.beginMediaDrag({ name: entry.modelData.name, productionProject: entry.modelData.path }, ["a1edit/production-project"])
                            else
                                Ui.endMediaDrag()
                        }
                    }
                    // A bin dragged from the Project panel moves into this project.
                    DropArea {
                        id: drop
                        anchors.fill: parent
                        keys: ["a1edit/bin"]
                        enabled: !entry.modelData.current
                        onDropped: {
                            const item = Ui.dragMedia
                            const id = item && item.isBin ? item.binId : 0
                            if (id > 0)
                                production.moveBin(id, entry.modelData.path)
                        }
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 6 + entry.indent
                        anchors.rightMargin: 6
                        spacing: 6
                        Icon { name: entry.open ? "chevronDown" : "chevronRight"; size: 12; color: Style.textDim }
                        Icon { name: "film"; size: 14; color: entry.modelData.current ? Style.accent : Style.textDim }
                        Label {
                            Layout.fillWidth: true
                            text: entry.modelData.name
                            font.weight: entry.modelData.current ? Font.DemiBold : Font.Normal
                            elide: Text.ElideRight
                        }
                        Label {
                            visible: entry.modelData.inUseBy !== ""
                            text: qsTr("In use by %1").arg(entry.modelData.inUseBy)
                            color: Style.warning
                            font.pixelSize: Style.small
                        }
                        Label {
                            text: qsTr("%1 seq, %2 media").arg(entry.modelData.sequences.length).arg(entry.modelData.media)
                            color: Style.textFaint
                            font.pixelSize: Style.small
                        }
                    }
                    PMenu {
                        id: rowMenu
                        PMenuItem { text: qsTr("Open Project"); enabled: !entry.modelData.current; onTriggered: panel.openProject(entry.modelData.path) }
                        PMenuItem {
                            text: qsTr("Rename...")
                            enabled: !entry.modelData.current
                            onTriggered: newDialog.ask(qsTr("Rename Project"), entry.modelData.name, (name) => production.renameProject(entry.modelData.path, name))
                        }
                        PMenu {
                            title: qsTr("Move Bin Here")
                            enabled: !entry.modelData.current && mediaPool.bins.length > 0
                            Repeater {
                                model: entry.modelData.current ? [] : mediaPool.bins
                                PMenuItem {
                                    required property var modelData
                                    text: modelData.name
                                    onTriggered: production.moveBin(modelData.id, entry.modelData.path)
                                }
                            }
                        }
                        PMenu {
                            title: qsTr("Move to Folder")
                            enabled: !entry.modelData.current
                            PMenuItem {
                                text: qsTr("Top of the Production")
                                enabled: (entry.modelData.folder || "") !== ""
                                onTriggered: panel.moveProject(entry.modelData.path, "")
                            }
                            Repeater {
                                model: entry.modelData.current ? [] : production.folders
                                PMenuItem {
                                    required property var modelData
                                    text: modelData
                                    enabled: modelData !== entry.modelData.folder
                                    onTriggered: panel.moveProject(entry.modelData.path, modelData)
                                }
                            }
                        }
                        PMenuSeparator {}
                        PMenuItem {
                            text: qsTr("Remove from Production")
                            enabled: !entry.modelData.current
                            // It leaves the shared list for everyone: asked first.
                            onTriggered: {
                                const path = entry.modelData.path
                                confirm.ask(qsTr("Remove “%1” from the production?").arg(path.split("/").pop()),
                                            qsTr("It leaves the production's list for everyone in it."), qsTr("Remove"), () => production.removeProject(path))
                            }
                        }
                    }
                }

                // Its sequences and media.
                Column {
                    id: entryBody
                    visible: entry.open
                    width: parent.width
                    Repeater {
                        model: entry.open ? entry.modelData.sequences : []
                        Rectangle {
                            required property var modelData
                            width: entry.width
                            height: 24
                            color: seqMouse.containsMouse ? Style.hover : "transparent"
                            MouseArea { id: seqMouse; anchors.fill: parent; hoverEnabled: true }
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 32
                                anchors.rightMargin: 6
                                spacing: 6
                                Icon { name: "sequence"; size: 12; color: Style.sequenceClip }
                                Label { Layout.fillWidth: true; text: modelData.name + (modelData.referenced ? qsTr(" (reference)") : ""); elide: Text.ElideRight }
                                PButton {
                                    visible: !entry.modelData.current && !modelData.referenced
                                    compact: true
                                    text: qsTr("Reference Here")
                                    onClicked: production.referenceSequence(entry.modelData.path, modelData.id)
                                }
                            }
                        }
                    }
                    // Read and statted on a worker: "Reading…" until it lands.
                    readonly property var mediaRows: entry.open && !entry.modelData.current
                                                     ? (production.mediaRevision, production.mediaListed(entry.modelData.path)) : []
                    Label {
                        visible: entry.open && !entry.modelData.current && entryBody.mediaRows === null
                        leftPadding: 32
                        text: qsTr("Reading…")
                        color: Style.textFaint
                    }
                    Repeater {
                        model: entryBody.mediaRows || []
                        Rectangle {
                            required property var modelData
                            width: entry.width
                            height: 24
                            color: panel.revealedMedia === modelData.path ? Style.selection
                                 : mediaMouse.containsMouse ? Style.hover : "transparent"
                            MouseArea { id: mediaMouse; anchors.fill: parent; hoverEnabled: true; onDoubleClicked: production.importMedia(entry.modelData.path, modelData.path) }
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 32
                                anchors.rightMargin: 6
                                spacing: 6
                                Icon { name: "film"; size: 12; color: modelData.online ? Style.textDim : Style.danger }
                                Label { Layout.fillWidth: true; text: modelData.name; elide: Text.ElideRight; color: modelData.online ? Style.text : Style.textFaint }
                                PButton {
                                    compact: true
                                    text: panel.poolPaths.has(modelData.path) ? qsTr("In This Project") : qsTr("Import")
                                    enabled: modelData.online && !panel.poolPaths.has(modelData.path)
                                    onClicked: production.importMedia(entry.modelData.path, modelData.path)
                                }
                            }
                        }
                    }
                }
            }
        }

        // References in the open project.
        Label {
            visible: production.active && Object.keys(production.references).length > 0
            Layout.margins: 6
            text: qsTr("Referenced here (they follow their project):")
            color: Style.textDim
            font.pixelSize: Style.small
        }
        Repeater {
            model: production.active ? Object.keys(production.references) : []
            RowLayout {
                required property string modelData
                readonly property var ref: production.references[modelData]
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                spacing: 6
                Label { Layout.fillWidth: true; text: qsTr("%1 from %2").arg(ref.name).arg(String(ref.project).replace(/\.a1edit$/, "")); elide: Text.ElideRight }
                PButton { compact: true; text: qsTr("Make Local"); onClicked: production.breakReference(parseInt(modelData)) }
            }
        }
        Item { visible: !production.active; Layout.fillHeight: true }
    }

    PromptDialog { id: newDialog }

    component Label: Text {
        color: Style.text
        font.family: Style.font
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
    }
}
