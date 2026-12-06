import QtQuick

// A small activity ring: a three-quarter arc turning, drawn once and
// rotated by the render thread (RotationAnimator), and only while shown,
// so an idle panel costs nothing.
Item {
    id: spinner
    property real size: 18
    property color color: Style.textDim
    property real lineWidth: Math.max(1.5, size / 9)
    implicitWidth: size
    implicitHeight: size
    Canvas {
        id: ring
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const r = width / 2 - spinner.lineWidth
            ctx.lineWidth = spinner.lineWidth
            ctx.lineCap = "round"
            ctx.strokeStyle = Qt.rgba(spinner.color.r, spinner.color.g, spinner.color.b, 0.22)
            ctx.beginPath()
            ctx.arc(width / 2, height / 2, r, 0, Math.PI * 2)
            ctx.stroke()
            ctx.strokeStyle = spinner.color
            ctx.beginPath()
            ctx.arc(width / 2, height / 2, r, -Math.PI / 2, Math.PI)
            ctx.stroke()
        }
        onWidthChanged: requestPaint()
        RotationAnimator on rotation {
            from: 0
            to: 360
            duration: 900
            loops: Animation.Infinite
            running: spinner.visible && spinner.opacity > 0
        }
    }
    onColorChanged: ring.requestPaint()
}
