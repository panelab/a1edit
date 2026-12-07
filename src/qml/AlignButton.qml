import QtQuick

// An Align and Transform button (Essential Graphics, Properties): its
// little drawing shows the edge or center the layers line up on, or a
// distribute.
IconButton {
    id: alignButton
    property string how
    width: 24
    height: 22
    Canvas {
        id: glyph
        anchors.centerIn: parent
        width: 14
        height: 14
        // The theme's ink (and the hover ink), so the light theme shows it.
        property color ink: alignButton.ink
        onInkChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.fillStyle = ink
            const h = alignButton.how
            const horizontal = ["left", "hcenter", "right", "distributeH"].includes(h)
            if (h.startsWith("distribute")) {
                for (let i = 0; i < 3; ++i)
                    horizontal ? ctx.fillRect(i * 5.5, 2, 3, 10) : ctx.fillRect(2, i * 5.5, 10, 3)
                return
            }
            // The line the bars line up on.
            const at = h === "left" || h === "top" ? 0.5 : h === "right" || h === "bottom" ? 12.5 : 6.5
            horizontal ? ctx.fillRect(at, 0, 1, 14) : ctx.fillRect(0, at, 14, 1)
            const bars = [[10, 2], [6, 8]]
            for (const [length, offset] of bars) {
                const start = h === "left" || h === "top" ? 1.5 : h === "right" || h === "bottom" ? 12.5 - length : 7 - length / 2
                horizontal ? ctx.fillRect(start, offset + 1, length, 3) : ctx.fillRect(offset + 1, start, 3, length)
            }
        }
        Connections { target: alignButton; function onEnabledChanged() { parent.requestPaint() } }
    }
}
