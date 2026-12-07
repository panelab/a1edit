import QtQuick
import QtQuick.Controls.Basic
import A1Edit

// Premiere 27's Clip Grid (Color Mode): every video clip of the sequence
// as a graded thumbnail, flattened into record order (clips that start
// together stack in track order). The current clip, the one under the
// playhead, has a white outline; a click makes a clip current and parks
// the playhead on its first frame. Up and Down step through the clips, Left
// and Right through the frames. Row mode is one row (or a column, when the
// panel is tall) whose thumbnails follow the panel's size; Grid view wraps
// and has a size slider. Only the cells in view ask for their thumbnails,
// each rendered on the worker pool, again only when that clip's grade
// changes.
Item {
    id: grid
    objectName: "clipGrid"
    focus: true
    clip: true

    // ---- View options (kept in Preferences) --------------------------------------
    readonly property bool gridView: prefs.colorGridView === true
    readonly property string thumbAt: prefs.colorGridThumb || "first"     // first, middle, last
    readonly property bool showHidden: prefs.colorGridHidden === true
    readonly property bool showMeta: prefs.colorGridMeta !== false
    readonly property var metaFields: prefs.colorGridFields || ["name", "sequenceStart"]
    readonly property string filter: prefs.colorGridFilter || "all"
    readonly property int labelFilter: prefs.colorGridLabel === undefined ? -1 : prefs.colorGridLabel
    readonly property string sort: prefs.colorGridSort || "sequence"
    readonly property real gridSize: prefs.colorGridSize || 150
    // Row Mode runs across (Horizontal) or down (Vertical); Automatic
    // follows the panel's shape. Color Controls (Wrapping or Centered) and
    // Video Scopes (Horizontal or Vertical) have their own.
    readonly property string orientation: prefs.clipGridOrientation || "auto"
    readonly property bool vertical: !gridView && (orientation === "vertical" || (orientation === "auto" && height > width * 1.2))

    // ---- The clips --------------------------------------------------------------------
    property var items: []
    // Rebuilt after edits only while shown (hidden means inert), at most
    // once per frame of edits; during a dial drag every few steps.
    property bool stale: true
    function refresh() {
        if (!visible) {
            stale = true
            return
        }
        stale = false
        items = timeline.clipGrid({ hidden: showHidden, filter: filter, label: labelFilter, sort: sort })
    }
    onVisibleChanged: if (visible && stale) refresh()
    onShowHiddenChanged: refresh()
    onFilterChanged: refresh()
    onLabelFilterChanged: refresh()
    onSortChanged: refresh()
    Component.onCompleted: { Ui.clipGrid = grid; refresh() }
    Connections {
        target: timeline
        function onChanged() { if (!refreshTimer.running) refreshTimer.start() }
        function onSelectionChanged() { if (grid.filter === "selected" && !refreshTimer.running) refreshTimer.start() }
    }
    Timer { id: refreshTimer; interval: 60; onTriggered: grid.refresh() }
    // A Scene typed in the Project panel re-sorts (or relabels) the grid,
    // when the grid uses Scene at all.
    Connections {
        target: mediaPool
        enabled: grid.sort === "scene" || grid.metaFields.includes("scene")
        function onOrganizationChanged() { if (!refreshTimer.running) refreshTimer.start() }
    }

    // The current clip: under the playhead (the topmost enabled one).
    // While playing it is looked up four times a second, not every frame
    // (each lookup scans every clip); the index comes from a map made once
    // per list.
    property real coarsePosition: 0
    Timer {
        interval: 250
        repeat: true
        running: grid.visible && program.playing
        triggeredOnStart: true
        onTriggered: grid.coarsePosition = program.position
    }
    readonly property int currentId: {
        if (!visible)
            return 0
        const at = program.playing ? coarsePosition : program.position
        return timeline.topVideoClipAt(at)
    }
    readonly property var indexOfId: {
        const map = {}
        for (let i = 0; i < items.length; ++i)
            map[items[i].id] = i
        return map
    }
    readonly property int currentIndex: indexOfId[currentId] !== undefined ? indexOfId[currentId] : -1
    onCurrentIndexChanged: if (currentIndex >= 0) view.positionViewAtIndex(currentIndex, GridView.Contain)
    // Thumbnails picked with Ctrl or Shift, for groups and comparison.
    property var picked: []

    function frameOf(item) {
        return thumbAt === "middle" ? Math.floor((item.start + item.end) / 2) : thumbAt === "last" ? Math.max(item.start, item.end - 1) : item.start
    }
    function thumbUrl(item, width) {
        const us = Math.round(frameOf(item) / Math.max(1, timeline.fps) * 1e6)
        return "image://seqthumb/" + timeline.activeSequence + "/" + us + "/clip" + item.id + "/" + item.stamp
    }
    function makeCurrent(index) {
        const item = items[index]
        if (!item)
            return
        Ui.activeMonitor = "program"
        timeline.selectIds([item.id])
        program.seek(item.start)
    }
    function step(delta) {
        if (items.length === 0)
            return
        const from = currentIndex < 0 ? (delta > 0 ? -1 : items.length) : currentIndex
        makeCurrent(Math.max(0, Math.min(items.length - 1, from + delta)))
    }
    function pick(index, modifiers) {
        const id = items[index].id
        if (modifiers & Qt.ShiftModifier && picked.length > 0) {
            const last = items.findIndex(i => i.id === picked[picked.length - 1])
            const lo = Math.min(last, index), hi = Math.max(last, index)
            const next = picked.slice()
            for (let i = lo; i <= hi; ++i)
                if (!next.includes(items[i].id))
                    next.push(items[i].id)
            picked = next
        } else if (modifiers & Qt.ControlModifier) {
            picked = picked.includes(id) ? picked.filter(p => p !== id) : picked.concat([id])
        } else {
            picked = [id]
            makeCurrent(index)
            return
        }
        timeline.selectIds(picked)
    }
    function metaText(item, field) {
        switch (field) {
        case "label": return item.label >= 0 ? Style.labels[item.label].name : qsTr("Default")
        case "name": return item.name
        case "sequenceStart": return timeline.timecode(item.start)
        case "codec": return item.codec || "—"
        case "colorSpace": return item.colorSpace
        case "shot": return qsTr("Shot %1").arg(item.shot)
        case "scene": return item.scene ? qsTr("Scene %1").arg(item.scene) : "—"
        case "track": return "V" + (timeline.tracks.filter(t => t.video && t.index <= item.track).length)
        }
        return ""
    }
    readonly property var fieldNames: ({ label: qsTr("Label"), name: qsTr("Clip Name"), sequenceStart: qsTr("Sequence Start Frame"),
                                         codec: qsTr("Codec"), colorSpace: qsTr("Color Space"), shot: qsTr("Shot Number"), scene: qsTr("Scene"), track: qsTr("Track Number") })

    Keys.onUpPressed: step(-1)
    Keys.onDownPressed: step(1)
    Keys.onLeftPressed: program.seek(Math.max(0, program.position - 1))
    Keys.onRightPressed: program.seek(program.position + 1)

    // ---- Thumbnails ---------------------------------------------------------------------
    readonly property real aspect: timeline.frameHeight / Math.max(1, timeline.frameWidth)
    readonly property int metaLines: showMeta && thumbWidth >= 96 ? Math.min(2, metaFields.length) : 0
    readonly property real thumbWidth: {
        if (gridView)
            return gridSize
        // Row mode: the panel's edge sets every thumbnail's size.
        if (vertical)
            return Math.max(60, view.width - 16)
        const room = view.height - 12 - (showMeta ? 30 : 0)
        return Math.max(60, room / aspect)
    }
    readonly property real cellWidth: thumbWidth + 10
    readonly property real cellHeight: thumbWidth * aspect + 10 + metaLines * 15

    GridView {
        id: view
        objectName: "clipGridView"
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: toolbar.top; margins: 4 }
        clip: true
        flow: grid.gridView || grid.vertical ? GridView.FlowLeftToRight : GridView.FlowTopToBottom
        cellWidth: grid.vertical ? width : grid.cellWidth
        cellHeight: grid.cellHeight
        // Keyed by clip: a grade change updates its cell in place, and a cut
        // or delete adds or removes one cell instead of resetting the grid
        // (and its scroll) as a count model did whenever the count changed.
        model: KeyedListModel { keyProperty: "id"; values: grid.items }
        cacheBuffer: 0
        reuseItems: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: PScrollBar { policy: view.contentHeight > view.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
        ScrollBar.horizontal: PScrollBar { policy: view.contentWidth > view.width ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
        delegate: Item {
            id: cell
            required property int index
            required property var modelData
            readonly property var item: modelData || ({})
            readonly property bool current: item.id === grid.currentId
            readonly property bool chosen: grid.picked.includes(item.id)
            objectName: "clipGridCell_" + item.id
            width: view.cellWidth
            height: view.cellHeight
            Rectangle {
                id: frame
                x: (cell.width - width) / 2
                y: 4
                width: grid.thumbWidth + 2
                height: grid.thumbWidth * grid.aspect + 2
                color: Style.monitorBack
                border.width: cell.current ? 2 : 1
                border.color: cell.current ? Style.strong : cell.chosen ? Style.accent : Style.line
                opacity: cell.item.hidden ? 0.45 : 1
                Image {
                    anchors.fill: parent
                    anchors.margins: parent.border.width
                    asynchronous: true
                    fillMode: Image.PreserveAspectFit
                    sourceSize.width: Math.round(grid.thumbWidth * Ui.devicePixelRatio)
                    source: cell.item.id ? grid.thumbUrl(cell.item) : ""
                }
                // The label's color down the left edge.
                Rectangle { width: 3; height: parent.height - 2; x: 1; y: 1; color: Style.itemColor(cell.item.label, "video", Style.videoClip) }
                Row {
                    anchors { right: parent.right; top: parent.top; margins: 4 }
                    spacing: 3
                    Rectangle {
                        objectName: "clipGridMarker"
                        visible: cell.item.markers === true
                        width: 14; height: 14; radius: 3; color: Style.badgeBack
                        Icon { anchors.centerIn: parent; name: "marker"; size: 10; color: Style.marker }
                    }
                    Rectangle {
                        objectName: "clipGridHidden"
                        visible: cell.item.hidden === true
                        width: 14; height: 14; radius: 3; color: Style.badgeBack
                        Icon { anchors.centerIn: parent; name: "eyeOff"; size: 10; color: "white" }
                    }
                    Rectangle {
                        visible: (cell.item.groups || []).length > 0
                        width: 14; height: 14; radius: 3; color: Style.badgeBack
                        Icon { anchors.centerIn: parent; name: "clipBars"; size: 10; color: "white" }
                    }
                }
                // Visibility: turn the clip on or off (Premiere's Enable).
                Rectangle {
                    objectName: "clipGridVisibility"
                    visible: cellMouse.containsMouse || cell.item.hidden === true
                    anchors { left: parent.left; bottom: parent.bottom; margins: 4 }
                    width: 16; height: 16; radius: 3; color: Style.badgeBack
                    Icon { anchors.centerIn: parent; name: cell.item.hidden ? "eyeOff" : "eye"; size: 11; color: "white" }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: timeline.setClipValue([cell.item.id], "enabled", cell.item.hidden === true)
                    }
                }
            }
            Column {
                anchors { top: frame.bottom; topMargin: 2; horizontalCenter: frame.horizontalCenter }
                width: frame.width
                Repeater {
                    model: grid.metaLines
                    Text {
                        required property int index
                        width: parent.width
                        text: grid.metaText(cell.item, grid.metaFields[index])
                        color: index === 0 ? Style.text : Style.textDim
                        font.pixelSize: Style.small
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                    }
                }
            }
            MouseArea {
                id: cellMouse
                anchors.fill: frame
                z: -1
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                // Drag the picked thumbnails (or this one) to a Custom Group.
                drag.target: dragProxy
                drag.threshold: 8
                preventStealing: true // the grid would flick instead
                onPressed: (e) => {
                    if (e.button !== Qt.LeftButton)
                        return
                    const p = mapToItem(grid, e.x, e.y)
                    dragProxy.x = p.x - dragProxy.width / 2
                    dragProxy.y = p.y - dragProxy.height / 2
                    dragProxy.ids = grid.picked.includes(cell.item.id) ? grid.picked.slice() : [cell.item.id]
                }
                drag.onActiveChanged: {
                    dragProxy.cellDragging = drag.active
                    if (!drag.active && Ui.colorPanel)
                        Ui.colorPanel.groupDropAt(dragProxy.mapToItem(null, dragProxy.width / 2, dragProxy.height / 2), dragProxy.ids, true)
                }
                onClicked: (e) => {
                    grid.forceActiveFocus()
                    if (e.button === Qt.RightButton) {
                        if (!grid.picked.includes(cell.item.id))
                            grid.pick(cell.index, 0)
                        grid.menuFor = cell.item.id
                        cellMenu.popup()
                        return
                    }
                    grid.pick(cell.index, e.modifiers)
                }
            }
        }
    }
    Text {
        anchors.centerIn: view
        visible: grid.items.length === 0
        text: grid.filter === "all" ? qsTr("No video clips in this sequence.") : qsTr("No clips match the filter.")
        color: Style.textFaint
        font.pixelSize: Style.body
    }

    // One drag proxy for every thumbnail: what's dragged and how many.
    Rectangle {
        id: dragProxy
        objectName: "clipGridDragProxy"
        property var ids: []
        width: Math.max(56, proxyLabel.implicitWidth + 16); height: 24; radius: 4
        z: 100
        color: Style.selection
        border.color: Style.accent
        visible: cellDragging
        property bool cellDragging: false
        // Lights the Custom Group level up while over it.
        // One hit test per move (x and y both changing asked twice).
        function hitTest() { if (cellDragging && Ui.colorPanel) Ui.colorPanel.groupDropAt(mapToItem(null, width / 2, height / 2), ids, false) }
        onXChanged: Qt.callLater(hitTest)
        onYChanged: Qt.callLater(hitTest)
        Text { id: proxyLabel; anchors.centerIn: parent; text: qsTr("%n clip(s)", "", dragProxy.ids.length); color: Style.strong; font.pixelSize: Style.small }
    }

    // ---- One shared menu for every thumbnail -------------------------------------------
    property int menuFor: 0
    PMenu {
        id: cellMenu
        PMenuItem { text: qsTr("Copy Grade"); onTriggered: Ui.gradeClipboard = timeline.copyGrade(grid.menuFor, -1) }
        PMenu {
            title: qsTr("Paste Grade to This Clip")
            PMenuItem { text: qsTr("Paste and Replace"); enabled: Ui.gradeClipboard !== null; onTriggered: timeline.pasteGrade([grid.menuFor], Ui.gradeClipboard, "replace") }
            PMenuItem { text: qsTr("Paste and Append"); enabled: Ui.gradeClipboard !== null; onTriggered: timeline.pasteGrade([grid.menuFor], Ui.gradeClipboard, "append") }
            PMenuItem { text: qsTr("Paste as Clip Operations"); enabled: Ui.gradeClipboard !== null; onTriggered: timeline.pasteGrade([grid.menuFor], Ui.gradeClipboard, "clip") }
            PMenuItem { text: qsTr("Paste to Preserve Group Relationships"); enabled: Ui.gradeClipboard !== null; onTriggered: timeline.pasteGrade([grid.menuFor], Ui.gradeClipboard, "groups") }
        }
        PMenu {
            title: qsTr("Paste Grade to Selection")
            PMenuItem { text: qsTr("Paste and Replace"); enabled: Ui.gradeClipboard !== null; onTriggered: timeline.pasteGrade(grid.picked, Ui.gradeClipboard, "replace") }
            PMenuItem { text: qsTr("Paste and Append"); enabled: Ui.gradeClipboard !== null; onTriggered: timeline.pasteGrade(grid.picked, Ui.gradeClipboard, "append") }
            PMenuItem { text: qsTr("Paste as Clip Operations"); enabled: Ui.gradeClipboard !== null; onTriggered: timeline.pasteGrade(grid.picked, Ui.gradeClipboard, "clip") }
            PMenuItem { text: qsTr("Paste to Preserve Group Relationships"); enabled: Ui.gradeClipboard !== null; onTriggered: timeline.pasteGrade(grid.picked, Ui.gradeClipboard, "groups") }
        }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("New Custom Group from Selection")
            onTriggered: { const g = timeline.addColorGroup("", grid.picked); if (g > 0 && Ui.colorPanel) Ui.colorPanel.showGroup(g) }
        }
        PMenu {
            id: addToMenu
            title: qsTr("Add to Selected Groups")
            readonly property var groupsList: cellMenu.opened ? timeline.colorGroups() : []
            Instantiator {
                model: addToMenu.groupsList
                onObjectAdded: (index, object) => addToMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => addToMenu.removeItem(object)
                delegate: PMenuItem { required property var modelData; text: modelData.name; onTriggered: timeline.addToColorGroups([modelData.id], grid.picked) }
            }
        }
        PMenu {
            id: removeMenu
            title: qsTr("Remove From Group")
            readonly property var groupsList: cellMenu.opened ? timeline.colorGroups().filter(g => g.members.includes(grid.menuFor)) : []
            Instantiator {
                model: removeMenu.groupsList
                onObjectAdded: (index, object) => removeMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => removeMenu.removeItem(object)
                delegate: PMenuItem { required property var modelData; text: modelData.name; onTriggered: timeline.removeFromColorGroup(modelData.id, grid.picked) }
            }
        }
        PMenu {
            id: selectGroupMenu
            title: qsTr("Select Group Operations")
            readonly property var groupsList: cellMenu.opened ? timeline.colorGroups().filter(g => g.members.includes(grid.menuFor)) : []
            Instantiator {
                model: selectGroupMenu.groupsList
                onObjectAdded: (index, object) => selectGroupMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => selectGroupMenu.removeItem(object)
                delegate: PMenuItem { required property var modelData; text: modelData.name; onTriggered: if (Ui.colorPanel) Ui.colorPanel.showGroup(modelData.id) }
            }
        }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Compare with Current Clip")
            enabled: grid.menuFor !== grid.currentId && grid.currentId > 0
            onTriggered: Ui.compareClip(grid.menuFor)
        }
    }

    // ---- Toolbar --------------------------------------------------------------------------
    Rectangle {
        id: toolbar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 28
        color: Style.panelAlt
        Row {
            x: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            IconButton {
                objectName: "clipGridRowMode"
                width: 24; height: 22; icon: "listView"; iconSize: 14
                checked: !grid.gridView
                tip: qsTr("Row Mode: one row (or column); drag the panel's edge to size the thumbnails. Right-click for its orientation.")
                onClicked: prefs.set("colorGridView", false)
                onRightClicked: orientationMenu.popup()
            }
            IconButton {
                objectName: "clipGridGridMode"
                width: 24; height: 22; icon: "iconView"; iconSize: 14
                checked: grid.gridView
                tip: qsTr("Grid View")
                onClicked: prefs.set("colorGridView", true)
            }
            PSlider {
                objectName: "clipGridSize"
                visible: grid.gridView
                width: 90
                anchors.verticalCenter: parent.verticalCenter
                from: 60; to: 400
                value: grid.gridSize
                onMoved: prefs.set("colorGridSize", Math.round(value))
            }
            Item { width: 6; height: 1 }
            IconButton {
                objectName: "clipGridHiddenButton"
                width: 24; height: 22; icon: grid.showHidden ? "eye" : "eyeOff"; iconSize: 14
                checked: grid.showHidden
                tip: qsTr("Show Hidden Clips (disabled clips and clips on disabled tracks)")
                onClicked: prefs.set("colorGridHidden", !grid.showHidden)
            }
            IconButton {
                id: metaButton
                objectName: "clipGridMetaButton"
                width: 24; height: 22; icon: "info"; iconSize: 14
                checked: grid.showMeta
                tip: qsTr("Show Metadata")
                onClicked: metaMenu.popup(metaButton, 0, -metaMenu.height)
            }
            IconButton {
                id: frameButton
                objectName: "clipGridFrameButton"
                width: 24; height: 22; icon: "film"; iconSize: 14
                tip: qsTr("Set Clip Thumbnails")
                onClicked: frameMenu.popup(frameButton, 0, -frameMenu.height)
            }
            IconButton {
                id: filterButton
                objectName: "clipGridFilterButton"
                width: 24; height: 22; icon: "funnel"; iconSize: 14
                checked: grid.filter !== "all" || grid.labelFilter >= 0
                tip: qsTr("Filter")
                onClicked: filterMenu.popup(filterButton, 0, -filterMenu.height)
            }
            IconButton {
                id: sortButton
                objectName: "clipGridSortButton"
                width: 24; height: 22; icon: "sortIcon"; iconSize: 14
                checked: grid.sort !== "sequence"
                tip: qsTr("Sort")
                onClicked: sortMenu.popup(sortButton, 0, -sortMenu.height)
            }
            IconButton {
                objectName: "clipGridGroupButton"
                width: 24; height: 22; icon: "plus"; iconSize: 13
                enabled: grid.items.length > 0
                tip: qsTr("New Custom Group from the clips shown (the filter's and sort's result)")
                onClicked: { const g = timeline.addColorGroup("", grid.items.map(i => i.id)); if (g > 0 && Ui.colorPanel) Ui.colorPanel.showGroup(g) }
            }
        }
        Text {
            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
            text: grid.currentIndex >= 0 ? qsTr("%1 of %2").arg(grid.currentIndex + 1).arg(grid.items.length) : qsTr("%1 clips").arg(grid.items.length)
            color: Style.textDim
            font.pixelSize: Style.small
        }
    }
    PMenu {
        id: orientationMenu
        objectName: "clipGridOrientationMenu"
        Repeater {
            model: [{ id: "auto", label: qsTr("Automatic") }, { id: "horizontal", label: qsTr("Horizontal") }, { id: "vertical", label: qsTr("Vertical") }]
            PMenuItem { required property var modelData; text: modelData.label; checkable: true; bullet: true; checked: grid.orientation === modelData.id; onTriggered: { prefs.set("colorGridView", false); prefs.set("clipGridOrientation", modelData.id) } }
        }
    }
    PMenu {
        id: metaMenu
        PMenuItem { text: qsTr("Show Metadata"); checkable: true; checked: grid.showMeta; onTriggered: prefs.set("colorGridMeta", !grid.showMeta) }
        PMenuSeparator {}
        Instantiator {
            model: ["label", "name", "sequenceStart", "codec", "colorSpace", "shot", "scene", "track"]
            onObjectAdded: (index, object) => metaMenu.addItem(object)
            onObjectRemoved: (index, object) => metaMenu.removeItem(object)
            delegate: PMenuItem {
                required property string modelData
                objectName: "clipGridField_" + modelData
                text: grid.fieldNames[modelData]
                checkable: true
                checked: grid.metaFields.includes(modelData)
                // Up to two lines: a third field pushes out the oldest.
                onTriggered: {
                    let next = grid.metaFields.filter(f => f !== modelData)
                    if (!grid.metaFields.includes(modelData))
                        next = next.concat([modelData]).slice(-2)
                    prefs.set("colorGridFields", next)
                }
            }
        }
    }
    PMenu {
        id: frameMenu
        Repeater {
            model: [{ id: "first", label: qsTr("First Frame") }, { id: "middle", label: qsTr("Middle Frame") }, { id: "last", label: qsTr("Last Frame") }]
            PMenuItem { required property var modelData; text: modelData.label; checkable: true; bullet: true; checked: grid.thumbAt === modelData.id; onTriggered: prefs.set("colorGridThumb", modelData.id) }
        }
    }
    PMenu {
        id: filterMenu
        Repeater {
            model: [{ id: "all", label: qsTr("All Clips") }, { id: "selected", label: qsTr("Selected") }, { id: "graded", label: qsTr("Graded") },
                    { id: "ungraded", label: qsTr("Ungraded") }]
            PMenuItem { required property var modelData; text: modelData.label; checkable: true; bullet: true; checked: grid.filter === modelData.id; onTriggered: prefs.set("colorGridFilter", modelData.id) }
        }
        PMenuSeparator {}
        PMenu {
            id: labelMenu
            title: qsTr("Label")
            PMenuItem { text: qsTr("Any Label"); checkable: true; bullet: true; checked: grid.labelFilter < 0; onTriggered: prefs.set("colorGridLabel", -1) }
            Instantiator {
                model: Style.labels.length
                onObjectAdded: (index, object) => labelMenu.addItem(object)
                onObjectRemoved: (index, object) => labelMenu.removeItem(object)
                delegate: PMenuItem {
                    required property int index
                    text: Style.labels[index].name
                    checkable: true; bullet: true
                    checked: grid.labelFilter === index
                    onTriggered: prefs.set("colorGridLabel", index)
                }
            }
        }
    }
    PMenu {
        id: sortMenu
        Repeater {
            model: [{ id: "sequence", label: qsTr("Sequence Timecode") }, { id: "source", label: qsTr("Source") }, { id: "date", label: qsTr("Date Created") },
                    { id: "fps", label: qsTr("Frame Rate") }, { id: "resolution", label: qsTr("Resolution") }, { id: "clipTimecode", label: qsTr("Clip Timecode") },
                    { id: "scene", label: qsTr("Scene") }, { id: "name", label: qsTr("Name") }, { id: "codec", label: qsTr("Codec") }]
            PMenuItem { required property var modelData; text: modelData.label; checkable: true; bullet: true; checked: grid.sort === modelData.id; onTriggered: prefs.set("colorGridSort", modelData.id) }
        }
    }
}
