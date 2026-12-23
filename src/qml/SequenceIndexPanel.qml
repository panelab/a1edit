import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import A1Edit

// Premiere 26's Sequence Index (Window > Sequence Index): every clip of the
// open sequence as a row. Search across every column, filter (offline
// media, flash frames, transitions, clips with effects, label color, media
// type, clip status), sort by any column, drag column headers to reorder
// them (the order is kept), click a row to put the playhead on its clip,
// and export what is shown as CSV with the columns picked. Flash frames,
// clips shorter than the threshold in the panel menu, read in red.
//
// The rows are built, filtered and sorted in C++ (Timeline.sequenceIndex);
// the list is keyed on the row count, so a refresh re-reads rows in place.
// Hidden, it does nothing and catches up when shown; edits refresh it a
// moment after they stop.
Rectangle {
    id: panel
    objectName: "sequenceIndexPanel"
    color: Style.panel

    readonly property var columnDefs: ({
        name: { title: qsTr("Name"), width: 180 }, track: { title: qsTr("Track"), width: 54 },
        start: { title: qsTr("Start"), width: 92 }, end: { title: qsTr("End"), width: 92 },
        duration: { title: qsTr("Duration"), width: 92 }, sourceIn: { title: qsTr("Source In"), width: 92 },
        type: { title: qsTr("Type"), width: 96 }, label: { title: qsTr("Label"), width: 92 },
        effects: { title: qsTr("Effects"), width: 150 }, transition: { title: qsTr("Transitions"), width: 78 },
        speed: { title: qsTr("Speed"), width: 64 }, status: { title: qsTr("Status"), width: 70 }
    })
    readonly property var allColumns: ["name", "track", "start", "end", "duration", "sourceIn", "type", "label", "effects", "transition", "speed", "status"]
    // The order the headers were dragged into, kept across sessions; new
    // columns join at the end.
    readonly property var columns: {
        const saved = Array.from(prefs.sequenceIndexColumns || []).filter(k => allColumns.includes(k))
        return saved.concat(allColumns.filter(k => !saved.includes(k)))
    }
    readonly property var typeNames: ({ video: qsTr("Video"), audio: qsTr("Audio"), graphic: qsTr("Graphics"), nested: qsTr("Nested Sequence"),
                                        adjustment: qsTr("Adjustment Layer"), still: qsTr("Still Image"), synthetic: qsTr("Synthetic") })
    readonly property var statusNames: ({ enabled: qsTr("Enabled"), disabled: qsTr("Disabled"), offline: qsTr("Offline") })

    property string search: ""
    property bool filterOffline: false
    property bool filterFlash: false
    property bool filterTransitions: false
    property bool filterEffects: false
    property int filterLabel: -1
    property string filterType: ""
    property string filterStatus: ""
    property string sortKey: "start"
    property bool descending: false
    readonly property int flashFrames: prefs.sequenceIndexFlashFrames || 3
    readonly property int filterCount: (filterOffline ? 1 : 0) + (filterFlash ? 1 : 0) + (filterTransitions ? 1 : 0) + (filterEffects ? 1 : 0)
                                       + (filterLabel >= 0 ? 1 : 0) + (filterType !== "" ? 1 : 0) + (filterStatus !== "" ? 1 : 0)

    // (Through the panel: inside the model, `timeline` is its own property.)
    readonly property var sequenceTimeline: timeline
    SequenceIndexModel { id: indexModel; timeline: panel.sequenceTimeline }
    readonly property alias model: indexModel
    property int selectedId: 0
    property bool stale: true

    function query() {
        const defaults = {}
        for (const kind of ["video", "audio", "movie", "still", "title", "sequence", "adjustment"])
            defaults[kind] = Style.defaultLabel(kind)
        return { search: search, offline: filterOffline, flash: filterFlash, transitions: filterTransitions, effects: filterEffects,
                 label: filterLabel, type: filterType, status: filterStatus, sortKey: sortKey, descending: descending,
                 flashFrames: flashFrames, labelDefaults: defaults, labelNames: Style.clipLabels.map(l => l.name) }
    }
    function refresh() {
        if (!visible) {
            stale = true
            return
        }
        stale = false
        indexModel.refresh(query())
    }
    onVisibleChanged: if (visible && stale) refresh()
    // Typing searches once it pauses (each letter rebuilt, filtered and
    // sorted every row in C++).
    onSearchChanged: { if (search === "") { searchDelay.stop(); refresh() } else searchDelay.restart() } // cleared: at once
    Timer { id: searchDelay; interval: 200; onTriggered: panel.refresh() }
    onFilterOfflineChanged: refresh()
    onFilterFlashChanged: refresh()
    onFilterTransitionsChanged: refresh()
    onFilterEffectsChanged: refresh()
    onFilterLabelChanged: refresh()
    onFilterTypeChanged: refresh()
    onFilterStatusChanged: refresh()
    onSortKeyChanged: refresh()
    onDescendingChanged: refresh()
    onFlashFramesChanged: refresh()
    Component.onCompleted: refresh()
    Connections {
        target: timeline
        function onChanged() { if (panel.visible) settle.restart(); else panel.stale = true }
        function onSequencesChanged() { if (panel.visible) settle.restart(); else panel.stale = true }
    }
    Timer { id: settle; interval: 120; onTriggered: panel.refresh() }

    function sortBy(key) {
        if (sortKey === key)
            descending = !descending
        else {
            sortKey = key
            descending = false
        }
    }
    function moveColumn(key, to) {
        const list = columns.filter(k => k !== key)
        list.splice(Math.max(0, Math.min(list.length, to)), 0, key)
        prefs.set("sequenceIndexColumns", list)
    }
    function cellText(row, key) {
        switch (key) {
        case "name": return row.name || ""
        case "track": return row.trackName
        case "start": return row.startText
        case "end": return row.endText
        case "duration": return row.durationText
        case "sourceIn": return row.sourceInText
        case "type": return typeNames[row.type] || row.type
        case "label": return row.labelName
        case "effects": return row.effectsText
        case "transition": return row.transition ? qsTr("Yes") : ""
        case "speed": return row.speedText
        case "status": return statusNames[row.status] || row.status
        }
        return ""
    }
    function goTo(row) {
        selectedId = row.clipId
        program.seek(row.start)
        timeline.selectIds([row.clipId])
    }
    // Export CSV: the shown rows, the picked columns in the shown order.
    function exportTo(path) {
        const picked = columns.filter(k => !Array.from(prefs.sequenceIndexCsvOff || []).includes(k))
        const ok = timeline.exportSequenceIndex(path, query(), picked, picked.map(k => columnDefs[k].title))
        Ui.toast(ok ? qsTr("Saved %1").arg(path.split("/").pop()) : qsTr("Couldn't save %1.").arg(path.split("/").pop()))
        return ok
    }
    function focusField() { searchField.forceActiveFocus() }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PTextField {
                id: searchField
                objectName: "sequenceIndexSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search all columns")
                onTextChanged: panel.search = text
            }
            IconButton {
                id: filterButton
                objectName: "sequenceIndexFilter"
                icon: "funnel"
                implicitWidth: 26; implicitHeight: 22; iconSize: 12
                checked: panel.filterCount > 0
                tip: panel.filterCount > 0 ? qsTr("Filters (%1 on)").arg(panel.filterCount) : qsTr("Filters")
                onClicked: filterMenu.popup(filterButton, 0, filterButton.height)
            }
            IconButton {
                objectName: "sequenceIndexExport"
                icon: "exportArrow"
                implicitWidth: 26; implicitHeight: 22; iconSize: 11
                tip: qsTr("Export CSV…")
                onClicked: csvDialog.open()
            }
            IconButton {
                icon: "hamburger"
                implicitWidth: 26; implicitHeight: 22; iconSize: 12
                tip: qsTr("Sequence Index options")
                onClicked: optionsMenu.popup(parent, 0, parent.height)
            }
        }

        // The one filter menu.
        PMenu {
            id: filterMenu
            objectName: "sequenceIndexFilterMenu"
            PMenuItem { text: qsTr("Offline Media"); checkable: true; checked: panel.filterOffline; onTriggered: panel.filterOffline = checked }
            PMenuItem { text: qsTr("Flash Frames"); checkable: true; checked: panel.filterFlash; onTriggered: panel.filterFlash = checked }
            PMenuItem { text: qsTr("Transitions"); checkable: true; checked: panel.filterTransitions; onTriggered: panel.filterTransitions = checked }
            PMenuItem { text: qsTr("Clips with Effects"); checkable: true; checked: panel.filterEffects; onTriggered: panel.filterEffects = checked }
            PMenuSeparator {}
            PMenu {
                title: qsTr("Label")
                PMenuItem { text: qsTr("Any Label"); checkable: true; checked: panel.filterLabel < 0; onTriggered: panel.filterLabel = -1 }
                Repeater {
                    model: Style.labels.length
                    PMenuItem {
                        required property int index
                        text: Style.labels[index].name
                        checkable: true
                        checked: panel.filterLabel === index
                        onTriggered: panel.filterLabel = index
                    }
                }
            }
            PMenu {
                title: qsTr("Media Type")
                PMenuItem { text: qsTr("Any Type"); checkable: true; checked: panel.filterType === ""; onTriggered: panel.filterType = "" }
                Repeater {
                    model: ["video", "audio", "graphic", "nested", "adjustment", "still", "synthetic"]
                    PMenuItem {
                        required property string modelData
                        text: panel.typeNames[modelData]
                        checkable: true
                        checked: panel.filterType === modelData
                        onTriggered: panel.filterType = modelData
                    }
                }
            }
            PMenu {
                title: qsTr("Clip Status")
                PMenuItem { text: qsTr("Any Status"); checkable: true; checked: panel.filterStatus === ""; onTriggered: panel.filterStatus = "" }
                Repeater {
                    model: ["enabled", "disabled", "offline"]
                    PMenuItem {
                        required property string modelData
                        text: panel.statusNames[modelData]
                        checkable: true
                        checked: panel.filterStatus === modelData
                        onTriggered: panel.filterStatus = modelData
                    }
                }
            }
            PMenuSeparator {}
            PMenuItem {
                text: qsTr("Clear Filters")
                enabled: panel.filterCount > 0
                onTriggered: {
                    panel.filterOffline = panel.filterFlash = panel.filterTransitions = panel.filterEffects = false
                    panel.filterLabel = -1
                    panel.filterType = panel.filterStatus = ""
                }
            }
        }
        // Flash frame rule: clips shorter than this many frames.
        PMenu {
            id: optionsMenu
            PMenu {
                title: qsTr("Flash Frame Threshold")
                Repeater {
                    model: [1, 2, 3, 4, 5, 6, 8, 10]
                    PMenuItem {
                        required property int modelData
                        text: qsTr("Shorter than %n frame(s)", "", modelData)
                        checkable: true
                        checked: panel.flashFrames === modelData
                        onTriggered: prefs.set("sequenceIndexFlashFrames", modelData)
                    }
                }
            }
            PMenuItem { text: qsTr("Reset Column Order"); onTriggered: prefs.set("sequenceIndexColumns", []) }
        }

        // Headers: click to sort (again to reverse), drag to move a column.
        Rectangle {
            id: header
            Layout.fillWidth: true
            Layout.preferredHeight: 22
            color: Style.header
            clip: true
            property string dragKey: ""
            property real dropX: -1
            function dropIndex(x) {
                let left = 0
                const list = panel.columns.filter(k => k !== dragKey)
                for (let i = 0; i < list.length; ++i) {
                    const w = panel.columnDefs[list[i]].width
                    if (x < left + w / 2)
                        return i
                    left += w
                }
                return list.length
            }
            Row {
                x: -list.contentX
                Repeater {
                    model: panel.columns.length
                    Item {
                        id: head
                        required property int index
                        readonly property string key: panel.columns[index] || ""
                        objectName: "indexHead_" + key
                        width: panel.columnDefs[key] ? panel.columnDefs[key].width : 60
                        height: 22
                        opacity: header.dragKey === key ? 0.4 : 1
                        Text {
                            anchors.fill: parent
                            leftPadding: 4
                            rightPadding: 14
                            verticalAlignment: Text.AlignVCenter
                            text: panel.columnDefs[head.key] ? panel.columnDefs[head.key].title : ""
                            color: panel.sortKey === head.key ? Style.text : Style.textDim
                            font.family: Style.font
                            font.pixelSize: Style.small
                            elide: Text.ElideRight
                            renderType: Text.NativeRendering
                        }
                        Icon {
                            visible: panel.sortKey === head.key
                            anchors { right: parent.right; rightMargin: 3; verticalCenter: parent.verticalCenter }
                            name: panel.descending ? "chevronDown" : "chevronUp"
                            size: 9
                            color: Style.textDim
                        }
                        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Style.line }
                        MouseArea {
                            anchors.fill: parent
                            property real pressX: 0
                            property bool dragging: false
                            onPressed: (e) => { pressX = e.x; dragging = false }
                            onPositionChanged: (e) => {
                                if (!pressed)
                                    return
                                if (!dragging && Math.abs(e.x - pressX) > 6) {
                                    dragging = true
                                    header.dragKey = head.key
                                }
                                if (dragging)
                                    header.dropX = mapToItem(header, e.x, 0).x + list.contentX
                            }
                            onReleased: {
                                if (dragging)
                                    panel.moveColumn(head.key, header.dropIndex(header.dropX))
                                else
                                    panel.sortBy(head.key)
                                dragging = false
                                header.dragKey = ""
                                header.dropX = -1
                            }
                            onCanceled: { dragging = false; header.dragKey = ""; header.dropX = -1 }
                        }
                    }
                }
            }
            // Where the dragged column will land.
            Rectangle {
                visible: header.dragKey !== ""
                width: 2
                height: parent.height
                color: Style.accent
                x: {
                    // "keys", not "list": that name hid the ListView, whose
                    // contentX came out undefined (and the marker NaN).
                    const keys = panel.columns.filter(k => k !== header.dragKey)
                    let left = 0
                    for (let i = 0; i < header.dropIndex(header.dropX); ++i)
                        left += panel.columnDefs[keys[i]].width
                    return left - list.contentX - 1
                }
            }
        }

        ListView {
            id: list
            objectName: "sequenceIndexList"
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.AutoFlickIfNeeded
            contentWidth: panel.columns.reduce((sum, k) => sum + panel.columnDefs[k].width, 0)
            // A C++ model: only the rows in view are made into text, and the
            // row items are reused as they scroll past.
            model: indexModel
            reuseItems: true
            // Up and Down walk the clips (the selected row), as Premiere's
            // index does; Enter goes to it.
            function stepSelection(by) {
                const at = indexModel.indexOfId(panel.selectedId)
                const next = Math.max(0, Math.min(indexModel.count - 1, at < 0 ? 0 : at + by))
                if (next < 0 || next >= indexModel.count)
                    return
                panel.selectedId = indexModel.get(next).clipId
                list.positionViewAtIndex(next, ListView.Contain)
            }
            Keys.onUpPressed: stepSelection(-1)
            Keys.onDownPressed: stepSelection(1)
            ScrollBar.vertical: PScrollBar {}
            ScrollBar.horizontal: PScrollBar {}
            Keys.onReturnPressed: { const i = indexModel.indexOfId(panel.selectedId); if (i >= 0) panel.goTo(indexModel.get(i)) }
            delegate: Rectangle {
                id: row
                objectName: "indexRow"
                required property int index
                required property var model
                readonly property var entry: model
                readonly property bool selected: model.clipId === panel.selectedId
                width: Math.max(ListView.view.width, ListView.view.contentWidth)
                height: 24
                color: selected ? Style.selection : rowMouse.containsMouse ? Style.hover : index % 2 ? Style.panelAlt : "transparent"
                Row {
                    Repeater {
                        model: panel.columns.length
                        Item {
                            required property int index
                            readonly property string key: panel.columns[index] || ""
                            width: panel.columnDefs[key] ? panel.columnDefs[key].width : 60
                            height: 24
                            Rectangle {
                                visible: parent.key === "label" && row.entry.label >= 0
                                x: 5; anchors.verticalCenter: parent.verticalCenter
                                width: 10; height: 10; radius: 2
                                color: Style.labelColor(row.entry.label, "transparent")
                            }
                            Text {
                                anchors.fill: parent
                                leftPadding: parent.key === "label" ? 20 : 4
                                rightPadding: 6
                                verticalAlignment: Text.AlignVCenter
                                text: panel.cellText(row.entry, parent.key)
                                // Flash frames read in red; offline clips too.
                                color: row.entry.flash || row.entry.status === "offline" ? Style.danger
                                     : row.entry.status === "disabled" ? Style.textFaint : Style.text
                                font.family: Style.font
                                font.pixelSize: Style.body
                                font.features: ["start", "end", "duration", "sourceIn", "speed"].includes(parent.key) ? { "tnum": 1 } : {}
                                elide: Text.ElideRight
                                renderType: Text.NativeRendering
                            }
                        }
                    }
                }
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: { list.forceActiveFocus(); panel.goTo(row.entry) }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: indexModel.total === 0 ? qsTr("The sequence has no clips.") : qsTr("No clips match.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 22
            color: Style.header
            Text {
                objectName: "sequenceIndexCount"
                anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
                text: (indexModel.count === indexModel.total ? qsTr("%n clip(s)", "", indexModel.total) : qsTr("%1 of %2 clips").arg(indexModel.count).arg(indexModel.total))
                      + (indexModel.flash > 0 ? "  ·  " + qsTr("%n flash frame(s)", "", indexModel.flash) : "")
                color: Style.textDim
                font.pixelSize: Style.small
            }
        }
    }

    // Export CSV's column picker: the columns in the shown order, each on
    // or off (remembered), then the file.
    PDialog {
        id: csvDialog
        objectName: "sequenceIndexCsvDialog"
        title: qsTr("Export Sequence Index as CSV")
        width: 320
        Column {
            width: parent.width
            spacing: 2
            Text { text: qsTr("Columns to include:"); color: Style.textDim; font.pixelSize: Style.body; bottomPadding: 4 }
            Repeater {
                model: panel.columns.length
                PCheckBox {
                    required property int index
                    readonly property string key: panel.columns[index] || ""
                    text: panel.columnDefs[key] ? panel.columnDefs[key].title : ""
                    checked: !Array.from(prefs.sequenceIndexCsvOff || []).includes(key)
                    onToggled: {
                        const off = Array.from(prefs.sequenceIndexCsvOff || []).filter(k => k !== key)
                        prefs.set("sequenceIndexCsvOff", checked ? off : off.concat([key]))
                    }
                }
            }
            Text { text: qsTr("%n row(s), as filtered and sorted now.", "", indexModel.count); color: Style.textFaint; font.pixelSize: Style.small; topPadding: 6 }
        }
        buttons: [
            PButton { text: qsTr("Cancel"); onClicked: csvDialog.close() },
            PButton {
                text: qsTr("Export…")
                primary: true
                enabled: panel.columns.some(k => !Array.from(prefs.sequenceIndexCsvOff || []).includes(k))
                onClicked: {
                    csvDialog.close()
                    win.saveFile("sequenceIndex", qsTr("Export Sequence Index"), timeline.activeName + " index.csv", qsTr("CSV"), ["*.csv"])
                }
            }
        ]
    }
}
