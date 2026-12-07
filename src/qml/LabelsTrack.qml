import QtQuick
import A1Edit

// The Labels track (Audacity's): the sequence markers as labels in a row
// under the tracks, a range marker as a labeled span. Drag in an empty
// part for a new label over that span (a click for a point label); drag a
// label to move it, its right edge to change its length; double-click to
// rename; right-click to delete. Every change is one undo step, made on
// release. Only labels in view are made into items' content.
Rectangle {
    id: track
    objectName: "labelsTrack"
    height: 28
    color: Style.panel
    property real ppf: 4
    property real viewLeft: 0
    property real headerWidth: 120
    readonly property real laneWidth: width - headerWidth
    // Only the labels in view (with a margin, moved in 256 px steps): beat
    // or auto markers run to thousands, each re-placed on every zoom step.
    readonly property real cullLeft: Math.floor(viewLeft / 256) * 256 - 512
    readonly property real cullRight: cullLeft + Math.ceil(laneWidth / 256) * 256 + 1024
    KeyedListModel {
        id: labelModel
        keyProperty: "id"
        values: {
            if (!track.visible)
                return []
            const from = track.cullLeft / track.ppf, to = track.cullRight / track.ppf
            return timeline.markers.filter(m => m.frame + (m.duration || 0) >= from && m.frame <= to)
        }
    }

    function frameAt(x) { return Math.max(0, Math.round((x - headerWidth + viewLeft) / ppf)) }
    function nextName() {
        let n = timeline.markers.length + 1
        const names = new Set(timeline.markers.map(m => m.name))
        while (names.has(qsTr("Label %1").arg(n)))
            ++n
        return qsTr("Label %1").arg(n)
    }

    Rectangle {
        width: track.headerWidth
        height: parent.height
        color: Style.panelAlt
        border.color: Style.border
        Text {
            x: 8
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Labels")
            color: Style.text
            font.pixelSize: Style.small
        }
    }
    Item {
        id: lane
        x: track.headerWidth
        width: track.laneWidth
        height: parent.height
        clip: true
        // A new label: drag over the span, or click for a point.
        MouseArea {
            anchors.fill: parent
            property real from: -1
            onPressed: (event) => { from = event.x; ghost.x = event.x; ghost.width = 0; ghost.visible = true }
            onPositionChanged: (event) => {
                ghost.x = Math.min(from, event.x)
                ghost.width = Math.abs(event.x - from)
            }
            onReleased: (event) => {
                ghost.visible = false
                const a = track.frameAt(Math.min(from, event.x) + track.headerWidth), b = track.frameAt(Math.max(from, event.x) + track.headerWidth)
                timeline.addLabel(a, Math.abs(event.x - from) > 3 ? b - a : 0, track.nextName())
            }
        }
        Rectangle {
            id: ghost
            visible: false
            y: 3
            height: parent.height - 6
            color: Qt.alpha(Style.accent, 0.15)
            border.color: Qt.alpha(Style.accent, 0.6)
        }
        Repeater {
            model: labelModel
            Rectangle {
                id: label
                HoverHandler { id: labelBodyHover }
                function rename() { editor.text = label.modelData.name; editor.visible = true; editor.forceActiveFocus(); editor.selectAll() }
                required property var modelData
                objectName: "label_" + modelData.name
                property real dragDx: 0
                property real dragDw: 0
                readonly property real baseX: modelData.frame * track.ppf - track.viewLeft
                readonly property real baseW: Math.max(modelData.duration * track.ppf, 0)
                x: baseX + dragDx
                y: 3
                width: Math.max(8, baseW + dragDw)
                height: parent.height - 6
                // Hidden means inert: off-screen labels draw nothing.
                visible: x + width >= -20 && x <= lane.width + 20
                radius: 3
                color: Qt.rgba(markerColor.r, markerColor.g, markerColor.b, 0.32)
                border.color: markerColor
                readonly property color markerColor: Style.markerColor(modelData.color)
                Text {
                    x: 5
                    width: parent.width - 8
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !editor.visible
                    text: label.modelData.name || label.modelData.timecode
                    elide: Text.ElideRight
                    color: Style.text
                    font.pixelSize: Style.small
                }
                TextInput {
                    id: editor
                    visible: false
                    x: 5
                    width: Math.max(80, parent.width - 8)
                    anchors.verticalCenter: parent.verticalCenter
                    color: Style.strong
                    font.pixelSize: Style.small
                    selectByMouse: true
                    // Enter or a click away keeps the typed name (as every other
                    // field does); only Escape throws it away.
                    property bool discard: false
                    function commit() {
                        const m = label.modelData
                        if (text !== m.name)
                            timeline.editMarker(m.frame, m.frame, m.duration, text, m.comment, m.color)
                    }
                    onAccepted: { discard = true; visible = false; commit() }
                    onVisibleChanged: if (visible) discard = false
                    onActiveFocusChanged: if (!activeFocus && visible) { if (!discard) commit(); visible = false }
                    // Enter commits and Escape cancels the rename, ahead of the
                    // app-wide Return (Render) and Escape (Deselect) shortcuts.
                    Keys.onShortcutOverride: (event) => {
                        if (event.key === Qt.Key_Escape || event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                            event.accepted = true
                    }
                    Keys.onEscapePressed: { discard = true; visible = false }
                }
                MouseArea {
                    anchors.fill: parent
                    anchors.rightMargin: 5
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    property real pressX: 0
                    onPressed: (event) => { pressX = mapToItem(lane, event.x, 0).x }
                    onPositionChanged: (event) => { if (pressed && pressedButtons & Qt.LeftButton) label.dragDx = Math.round((mapToItem(lane, event.x, 0).x - pressX) / track.ppf) * track.ppf }
                    onReleased: (event) => {
                        // Right-click opens Rename/Color/Delete, as the ruler's
                        // markers do (it deleted the label at once).
                        if (event.button === Qt.RightButton) {
                            labelMenu.target = label
                            labelMenu.popup()
                            return
                        }
                        const frames = Math.round(label.dragDx / track.ppf)
                        label.dragDx = 0
                        const m = label.modelData
                        const to = Math.max(0, m.frame + frames)
                        if (frames !== 0 && timeline.markerIndexAt(to) < 0)
                            timeline.editMarker(m.frame, to, m.duration, m.name, m.comment, m.color)
                        else if (frames !== 0)
                            Ui.toast(qsTr("A label is already at %1").arg(timeline.timecode(to))) // it snapped back: say why
                    }
                    onCanceled: label.dragDx = 0 // nothing left shifted to add to the next drag
                    onDoubleClicked: label.rename()
                }
                // The right edge: the label's length. 8 px, just outside the
                // body (a point label's 8 px was mostly edge), there for a
                // range label or once the label is hovered.
                MouseArea {
                    anchors.left: parent.right
                    anchors.leftMargin: -2
                    width: 8
                    visible: label.modelData.duration > 0 || labelBodyHover.hovered || edgeHover.hovered
                    HoverHandler { id: edgeHover }
                    height: parent.height
                    cursorShape: Qt.SizeHorCursor
                    property real pressX: 0
                    onPressed: (event) => { pressX = mapToItem(lane, event.x, 0).x }
                    onPositionChanged: (event) => { if (pressed) label.dragDw = Math.max(-label.baseW, Math.round((mapToItem(lane, event.x, 0).x - pressX) / track.ppf) * track.ppf) }
                    onReleased: {
                        const frames = Math.round(label.dragDw / track.ppf)
                        label.dragDw = 0
                        const m = label.modelData
                        if (frames !== 0)
                            timeline.editMarker(m.frame, m.frame, Math.max(0, m.duration + frames), m.name, m.comment, m.color)
                    }
                    onCanceled: label.dragDw = 0
                }
            }
        }
    }
    PMenu {
        id: labelMenu
        property Item target: null
        readonly property var marker: target ? target.modelData : ({})
        PMenuItem { text: qsTr("Rename"); onTriggered: if (labelMenu.target) labelMenu.target.rename() }
        PMenu {
            title: qsTr("Color")
            Repeater {
                model: Style.markerColors.length
                PMenuItem {
                    required property int index
                    text: [qsTr("Green"), qsTr("Red"), qsTr("Purple"), qsTr("Orange"), qsTr("Yellow"), qsTr("White"), qsTr("Blue"), qsTr("Cyan")][index]
                    checkable: true
                    checked: labelMenu.marker.color === index
                    onTriggered: {
                        const m = labelMenu.marker
                        timeline.editMarker(m.frame, m.frame, m.duration, m.name, m.comment, index)
                    }
                }
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Delete Label"); onTriggered: timeline.removeMarker(labelMenu.marker.frame) }
    }
}
