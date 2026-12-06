import QtQuick
import QtQuick.Controls.Basic

// Before/After split on the Program Monitor: the line between the picture
// with effects off (or Color Mode's reference: the ungraded original,
// another clip, a Color Reference marker's frame) and the picture as
// edited, dragged along the frame. Split left/right or top/bottom, either
// side first. Moving the line only redraws: the player keeps both pictures
// (Player::compare).
Item {
    id: split
    required property Item picture
    required property var player
    readonly property rect frame: picture.frameRect
    readonly property bool vertical: player.compareVertical
    readonly property real lineX: frame.x + frame.width * player.compareSplit
    readonly property real lineY: frame.y + frame.height * player.compareSplit
    readonly property string source: Ui.compareSource
    readonly property string what: source === "ungraded" ? qsTr("Ungraded")
                                   : source === "clip" ? qsTr("Clip · %1").arg(player.compareEffect.name || "")
                                   : source === "marker" ? qsTr("Reference · %1").arg(player.compareEffect.name || "")
                                   : qsTr("Before · %1 off").arg(player.compareEffect && player.compareEffect.clip > 0
                                                                   ? (player.compareEffect.name || qsTr("Effect")) : qsTr("All Effects"))
    readonly property string firstText: player.compareSwap ? qsTr("After") : what
    readonly property string secondText: player.compareSwap ? what : qsTr("After")

    function setAt(p) {
        player.compareSplit = vertical ? Math.max(0, Math.min(1, (p.y - frame.y) / Math.max(1, frame.height)))
                                       : Math.max(0, Math.min(1, (p.x - frame.x) / Math.max(1, frame.width)))
    }

    Rectangle {
        x: split.vertical ? split.frame.x : Math.round(split.lineX) - 1
        y: split.vertical ? Math.round(split.lineY) - 1 : split.frame.y
        width: split.vertical ? split.frame.width : 2
        height: split.vertical ? 2 : split.frame.height
        color: "white"
        opacity: 0.9
    }
    Rectangle {
        objectName: "compareHandle"
        x: split.vertical ? split.frame.x + split.frame.width / 2 - width / 2 : split.lineX - width / 2
        y: split.vertical ? split.lineY - height / 2 : split.frame.y + split.frame.height / 2 - height / 2
        width: split.vertical ? 36 : 18
        height: split.vertical ? 18 : 36
        radius: 4
        color: drag.pressed ? Style.accent : Qt.rgba(0, 0, 0, 0.55)
        border.color: "white"
        border.width: 1
        Icon { anchors.centerIn: parent; name: "compare"; size: 12; color: "white"; rotation: split.vertical ? 90 : 0 }
    }
    // The whole line can be grabbed, a few pixels each side; double-click
    // puts it back in the middle.
    MouseArea {
        id: drag
        objectName: "compareLine"
        x: split.vertical ? split.frame.x : split.lineX - 6
        y: split.vertical ? split.lineY - 6 : split.frame.y
        width: split.vertical ? split.frame.width : 12
        height: split.vertical ? 12 : split.frame.height
        cursorShape: split.vertical ? Qt.SizeVerCursor : Qt.SizeHorCursor
        preventStealing: true
        onPositionChanged: (mouse) => {
            if (pressed && split.frame.width > 0)
                split.setAt(mapToItem(split, mouse.x, mouse.y))
        }
        onDoubleClicked: split.player.compareSplit = 0.5
    }
    component Tag: Rectangle {
        property alias text: label.text
        width: label.implicitWidth + 12
        height: label.implicitHeight + 6
        radius: 3
        color: Qt.rgba(0, 0, 0, 0.6)
        Text { id: label; anchors.centerIn: parent; color: "white"; font.family: Style.font; font.pixelSize: Style.small }
    }
    Tag {
        objectName: "compareBefore"
        x: split.frame.x + 8
        y: split.frame.y + 8
        visible: split.vertical ? split.lineY - split.frame.y > height + 16 : split.lineX - split.frame.x > width + 16
        text: split.firstText
    }
    Tag {
        objectName: "compareAfter"
        x: split.vertical ? split.frame.x + 8 : split.frame.x + split.frame.width - width - 8
        y: split.vertical ? split.frame.y + split.frame.height - height - 40 : split.frame.y + 8
        visible: split.vertical ? split.frame.y + split.frame.height - split.lineY > height + 48
                                : split.frame.x + split.frame.width - split.lineX > width + 16
        text: split.secondText
    }

    // The comparison bar: what to compare with, swap, split direction,
    // scrub the reference, remove.
    Rectangle {
        id: bar
        objectName: "compareBar"
        anchors.horizontalCenter: parent.horizontalCenter
        y: split.frame.y + split.frame.height - height - 6
        width: barRow.width + 12
        height: 28
        radius: 5
        color: Qt.rgba(0, 0, 0, 0.7)
        Row {
            id: barRow
            anchors.centerIn: parent
            spacing: 4
            IconButton {
                id: sourceButton
                objectName: "compareSourceButton"
                width: 24; height: 22
                icon: "list"
                iconSize: 13
                tip: qsTr("Compare with")
                onClicked: sourceMenu.popup(sourceButton, 0, -sourceMenu.implicitHeight)
            }
            IconButton {
                objectName: "compareSwap"
                width: 24; height: 22
                icon: "compare"
                iconSize: 13
                checked: split.player.compareSwap
                tip: qsTr("Swap Sides")
                onClicked: split.player.compareSwap = !split.player.compareSwap
            }
            SplitButton { objectName: "compareSplitHorizontal"; down: false; tip: qsTr("Split Horizontal (side by side)") }
            SplitButton { objectName: "compareSplitVertical"; down: true; tip: qsTr("Split Vertical (top and bottom)") }
            // Scrub the reference: frames from the compared clip's start or the marker.
            PSlider {
                objectName: "compareScrub"
                visible: split.source === "clip" || split.source === "marker"
                width: 110
                anchors.verticalCenter: parent.verticalCenter
                handleSize: 11
                from: 0
                to: Math.max(1, Ui.compareSpan - 1)
                value: Ui.compareOffset
                stepSize: 1
                onMoved: Ui.setCompareOffset(Math.round(value))
            }
            IconButton {
                objectName: "compareRemove"
                width: 24; height: 22
                icon: "close"
                iconSize: 12
                tip: qsTr("Remove from Comparison")
                onClicked: Ui.stopCompare()
            }
        }
    }
    component SplitButton: Rectangle {
        id: sb
        property bool down: false
        property string tip
        readonly property bool on: split.vertical === down
        width: 24; height: 22; radius: 3
        color: on ? Style.gray(0.3) : sbMouse.containsMouse ? Style.hover : "transparent"
        Rectangle {
            anchors.centerIn: parent
            width: 14; height: 10
            color: "transparent"
            border.color: "white"
            Rectangle { visible: !sb.down; x: 6; width: 1; height: parent.height; color: "white" }
            Rectangle { visible: sb.down; y: 4; height: 1; width: parent.width; color: "white" }
        }
        MouseArea { id: sbMouse; anchors.fill: parent; hoverEnabled: true; onClicked: split.player.compareVertical = sb.down }
        PTip { visible: sbMouse.containsMouse; text: sb.tip }
        // A button to the keyboard and to screen readers, as the IconButtons
        // beside it are.
        activeFocusOnTab: true
        Accessible.role: Accessible.RadioButton
        Accessible.name: sb.tip
        Accessible.checked: sb.on
        Accessible.onPressAction: split.player.compareVertical = sb.down
        Keys.onSpacePressed: split.player.compareVertical = sb.down
        Keys.onReturnPressed: split.player.compareVertical = sb.down
        border.width: activeFocus ? 1 : 0
        border.color: Style.accent
    }

    // What to compare with: the ungraded original, the clip picked in the
    // Clip Grid, a Color Reference marker (or any marker with Show All).
    PMenu {
        id: sourceMenu
        objectName: "compareSourceMenu"
        readonly property var refs: opened ? timeline.markers.filter(m => prefs.compareAllMarkers || m.type === "Color Reference") : []
        PMenuItem { text: qsTr("Ungraded Original"); checkable: true; checked: split.source === "ungraded"; onTriggered: Ui.startCompare("ungraded", 0) }
        PMenuItem {
            text: Ui.clipGrid && Ui.clipGrid.picked.length > 0 ? qsTr("Picked Clip in Clip Grid") : qsTr("Picked Clip in Clip Grid (pick one first)")
            checkable: true
            checked: split.source === "clip"
            onTriggered: { const id = Ui.clipGrid && Ui.clipGrid.picked.length > 0 ? Ui.clipGrid.picked[Ui.clipGrid.picked.length - 1] : Ui.compareClipId; if (id > 0) Ui.startCompare("clip", id) }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Add Color Reference Marker"); onTriggered: Ui.run("markers.addColorReference") }
        Instantiator {
            model: sourceMenu.refs
            onObjectAdded: (index, object) => sourceMenu.insertItem(4 + index, object)
            onObjectRemoved: (index, object) => sourceMenu.removeItem(object)
            delegate: PMenuItem {
                required property var modelData
                text: (modelData.name || modelData.type) + "  " + modelData.timecode
                checkable: true
                checked: split.source === "marker" && Ui.compareMarkerFrame === modelData.frame
                onTriggered: Ui.startCompare("marker", modelData.frame)
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Show All Markers"); checkable: true; checked: prefs.compareAllMarkers; onTriggered: prefs.set("compareAllMarkers", checked) }
        PMenuItem { text: qsTr("Ignore Selection in Timeline"); checkable: true; checked: prefs.compareIgnoreSelection; onTriggered: prefs.set("compareIgnoreSelection", checked) }
        PMenuItem { text: qsTr("Clear Pinned Reference"); onTriggered: Ui.clearCompareReference() }
        PMenuItem { text: qsTr("Remove from Comparison"); onTriggered: Ui.stopCompare() }
    }
    // Following the timeline: a clip selected there becomes the compared
    // clip, unless Ignore Selection in Timeline is on.
    Connections {
        target: timeline
        enabled: split.source === "clip" && !prefs.compareIgnoreSelection
        function onSelectionChanged() {
            const sel = timeline.selection
            if (sel.length === 1 && sel[0] !== Ui.compareClipId && timeline.clipIsVideo(sel[0]) && sel[0] !== timeline.topVideoClipAt(program.position))
                Ui.startCompare("clip", sel[0])
        }
    }
}
