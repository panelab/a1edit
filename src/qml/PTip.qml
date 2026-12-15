import QtQuick
import QtQuick.Controls.Basic
ToolTip {
    id: tip; delay: 650; timeout: 6000; padding: 6; margins: 4
    property bool atPointer: false
    onAboutToShow: {
        const on = parent
        if (!on || typeof trimCursors === "undefined") return
        const item = on.width > 0 || on.height > 0 || !on.parent ? on : on.parent
        if (!(atPointer || item.width > 200 || item.height > 80)) return
        const at = trimCursors.pointerIn(on)
        x = at.x + 12
        y = at.y + 20
    }
    font.family: Style.font; font.pixelSize: Style.small
    contentItem: Text {
        text: tip.visible ? tip.text : ""; color: Style.text; font: tip.font; renderType: Text.NativeRendering
    }
    background: Rectangle {
        color: Style.tipBack; border.color: Style.tipBorder; radius: Style.radius
    }
}
