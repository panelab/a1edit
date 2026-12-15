import QtQuick
WheelHandler {
    id: scroller
    property Flickable flick: null
    Component.onCompleted: {
        let item = parent
        while (item && !(item instanceof Flickable)) item = item.parent
        flick = item
        if (flick && parent !== flick) parent = flick
        if (flick) flick.boundsBehavior = Flickable.StopAtBounds
    }
    enabled: flick !== null
    property real lineStep: 20 * 3
    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    function clampX(x) { return Math.max(flick.originX, Math.min(x, flick.originX + Math.max(0, flick.contentWidth - flick.width))) }
    function clampY(y) { return Math.max(flick.originY, Math.min(y, flick.originY + Math.max(0, flick.contentHeight - flick.height))) }
    readonly property bool canX: !!flick && flick.flickableDirection !== Flickable.VerticalFlick && flick.contentWidth > flick.width + 0.5
    readonly property bool canY: !!flick && flick.flickableDirection !== Flickable.HorizontalFlick && flick.contentHeight > flick.height + 0.5
    property real targetX: 0
    property real targetY: 0
    readonly property NumberAnimation glideX: NumberAnimation { target: scroller.flick; property: "contentX"; duration: Style.motion(110); easing.type: Easing.OutCubic }
    readonly property NumberAnimation glideY: NumberAnimation { target: scroller.flick; property: "contentY"; duration: Style.motion(110); easing.type: Easing.OutCubic }
    onWheel: (event) => {
        const pixel = event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0
        if (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) {
            event.accepted = false
            return
        }
        let dx = pixel ? -event.pixelDelta.x : -event.angleDelta.x / 120 * lineStep
        let dy = pixel ? -event.pixelDelta.y : -event.angleDelta.y / 120 * lineStep
        if (event.modifiers & Qt.ShiftModifier || (!canY && canX && dx === 0)) {
            dx = dx || dy
            dy = 0
        }
        if (!canX) dx = 0
        if (!canY) dy = 0
        const fromX = glideX.running ? targetX : flick.contentX
        const fromY = glideY.running ? targetY : flick.contentY
        const toX = clampX(fromX + dx)
        const toY = clampY(fromY + dy)
        if (Math.abs(toX - fromX) < 0.01 && Math.abs(toY - fromY) < 0.01) {
            event.accepted = (event.phase === Qt.ScrollBegin || event.phase === Qt.ScrollMomentum) && (canX || canY)
            return
        }
        flick.cancelFlick()
        if (pixel) {
            glideX.stop(); glideY.stop()
            flick.contentX = toX
            flick.contentY = toY
            return
        }
        if (toX !== fromX) { targetX = toX; glideX.stop(); glideX.to = toX; glideX.start() }
        if (toY !== fromY) { targetY = toY; glideY.stop(); glideY.to = toY; glideY.start() }
    }
}
