import QtQuick

// A Behavior's block on its heading's lane in Effect Controls: the time it
// animates, as a bar I drag to move or trim at either end, like a clip on
// the timeline. `view` is Effect Controls, for the lane's geometry.
Item {
    id: block
    property var view
    property int clipId
    property int effectIndex
    readonly property var span: (timeline.historyIndex, motionTools.behaviorBlock(clipId, effectIndex))
    readonly property real startFrame: span.start !== undefined ? span.start : 0
    readonly property real lengthFrames: span.length !== undefined ? span.length : 0
    // While dragging: the edges being shown, in clip frames.
    property real dragFrom: -1
    property real dragTo: -1
    readonly property real shownFrom: dragFrom >= 0 ? dragFrom : startFrame
    readonly property real shownTo: dragTo >= 0 ? dragTo : startFrame + lengthFrames
    readonly property real framesPerPixel: view ? view.viewFrames / Math.max(1, view.laneWidth) : 1
    readonly property real clipFrames: view ? view.clipLength : 1

    function xOf(frame) { return view ? view.laneX(view.clipStart + frame) : 0 }

    Rectangle {
        id: bar
        objectName: "behaviorBlock"
        x: block.xOf(block.shownFrom)
        width: Math.max(4, block.xOf(block.shownTo) - x)
        anchors.verticalCenter: parent.verticalCenter
        height: 14
        radius: 2
        color: Qt.alpha(Style.accent, 0.45)
        border.color: Style.accent

        // The middle moves the block, the ends trim it.
        MouseArea {
            id: mover
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            cursorShape: Qt.SizeAllCursor
            MoveCursor {}
            property real pressX
            onPressed: (e) => { pressX = mapToItem(block, e.x, 0).x; block.begin() }
            onPositionChanged: (e) => {
                if (block.dragFrom < 0)
                    return // cancelled with Escape
                const delta = (mapToItem(block, e.x, 0).x - pressX) * block.framesPerPixel
                let shift = Math.max(-block.startFrame, Math.min(block.clipFrames - block.startFrame - block.lengthFrames, delta))
                // The start snaps (playhead, keys, markers), as keys do.
                const snapped = block.snap(block.startFrame + shift)
                if (snapped >= 0 && snapped + block.lengthFrames <= block.clipFrames)
                    shift = snapped - block.startFrame
                block.preview(block.startFrame + shift, block.startFrame + block.lengthFrames + shift)
            }
            onReleased: block.finish()
            onCanceled: block.finish()
        }
        Repeater {
            model: 2
            MouseArea {
                required property int index
                objectName: index === 0 ? "behaviorBlockIn" : "behaviorBlockOut"
                // 11 px, reaching 3 px past the bar's ends.
                x: index === 0 ? -3 : bar.width - width + 3
                width: 11
                height: bar.height
                cursorShape: Qt.SizeHorCursor
                property real pressX
                onPressed: (e) => { pressX = mapToItem(block, e.x, 0).x; block.begin() }
                onPositionChanged: (e) => {
                    if (block.dragFrom < 0)
                        return
                    const delta = (mapToItem(block, e.x, 0).x - pressX) * block.framesPerPixel
                    const end = block.startFrame + block.lengthFrames
                    if (index === 0)
                        block.preview(Math.max(0, Math.min(end - 1, block.snap(block.startFrame + delta))), end)
                    else
                        block.preview(block.startFrame, Math.min(block.clipFrames, Math.max(block.startFrame + 1, block.snap(end + delta))))
                }
                onReleased: block.finish()
                onCanceled: block.finish()
            }
        }
    }
    Text {
        anchors.verticalCenter: parent.verticalCenter
        x: bar.x + bar.width + 4
        visible: block.dragFrom >= 0
        text: timeline.timecode(Math.round(block.shownTo - block.shownFrom))
        color: Style.text
        font.pixelSize: Style.small
    }

    // Clip frame `f` through Effect Controls' key snapping (sequence frames).
    function snap(f) { return view && view.snapKeyFrame ? view.snapKeyFrame(view.clipStart + f) - view.clipStart : f }
    // Escape (general.escape, through Ui.scrubbing) drops the drag.
    function cancelScrub() {
        if (Ui.scrubbing === block)
            Ui.scrubbing = null
        dragFrom = -1
        dragTo = -1
    }
    function begin() { dragFrom = startFrame; dragTo = startFrame + lengthFrames; Ui.scrubbing = block }
    function preview(from, to) { dragFrom = Math.round(from); dragTo = Math.round(to) }
    function finish() {
        if (Ui.scrubbing === block)
            Ui.scrubbing = null
        if (dragFrom >= 0 && (dragFrom !== startFrame || dragTo !== startFrame + lengthFrames))
            motionTools.setBehaviorBlock(clipId, effectIndex, dragFrom, dragTo)
        dragFrom = -1
        dragTo = -1
    }
}
