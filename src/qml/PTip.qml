import QtQuick
import QtQuick.Controls.Basic

// Premiere-style tooltip: dark, sharp, small.
ToolTip {
    id: tip
    delay: 650
    timeout: 6000
    padding: 6
    // Kept inside the window.
    margins: 4
    // Beside the pointer instead of centred above the item it is on: always
    // with `atPointer`, and by itself for anything wide or tall, where the
    // middle (or a start scrolled out of view) is nowhere near the pointer.
    // A clip's tip used to open over the track headers once the clip's
    // start had scrolled away.
    property bool atPointer: false
    onAboutToShow: {
        const on = parent
        if (!on || typeof trimCursors === "undefined")
            return
        // A tip made on hover sits in a Loader, which has no size of its
        // own: the item around it is what it is on.
        const item = on.width > 0 || on.height > 0 || !on.parent ? on : on.parent
        if (!(atPointer || item.width > 200 || item.height > 80))
            return
        const at = trimCursors.pointerIn(on)
        x = at.x + 12
        y = at.y + 20
    }
    // The longest line it may come to show, for one whose text changes
    // while open: as wide as that from the start.
    property string roomFor: ""
    TextMetrics { id: longest; font: tip.font; text: tip.roomFor }
    contentWidth: Math.max(contentItem.implicitWidth, roomFor === "" ? 0 : Math.ceil(longest.advanceWidth))
    font.family: Style.font
    font.pixelSize: Style.small
    contentItem: Text {
        // Laid out only while shown: tips whose text follows a live value
        // (a level, a timecode) would otherwise lay it out on every change.
        text: tip.visible ? tip.text : ""
        color: Style.text
        font: tip.font
        renderType: Text.NativeRendering
    }
    background: Rectangle {
        color: Style.tipBack
        border.color: Style.tipBorder
        radius: Style.radius
    }
}
