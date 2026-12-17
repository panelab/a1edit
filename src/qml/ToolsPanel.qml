import QtQuick
import QtQuick.Controls

// Premiere's Tools panel: rounded buttons that wrap into as many columns as
// the panel is wide, the active tool filled blue. Tools that share a slot
// (Track Select Forward and Backward, Ripple, Rolling and Rate Stretch, Slip
// and Slide, the shapes, the masks, Hand and Zoom) carry a small corner
// triangle; click it, press and hold, or right-click to pick another from a
// menu with their icons, and the slot keeps showing the last one used, as in
// Premiere. Drag a tool out of that menu onto the panel and it gets a slot
// of its own there (kept); drag it off the panel, or right-click it, to put
// it back in its group.
Rectangle {
    id: panel
    color: Style.panel
    radius: Style.frameRadius
    border.color: Style.border
    RoundCorners {}

    readonly property var tools: ({
        select: { icon: "select", tip: qsTr("Selection Tool"), key: "V" },
        trackForward: { icon: "trackForward", tip: qsTr("Track Select Forward Tool"), key: "A" },
        trackBackward: { icon: "trackBackward", tip: qsTr("Track Select Backward Tool"), key: "Shift+A" },
        ripple: { icon: "ripple", tip: qsTr("Ripple Edit Tool"), key: "B" },
        roll: { icon: "roll", tip: qsTr("Rolling Edit Tool"), key: "N" },
        rateStretch: { icon: "rateStretch", tip: qsTr("Rate Stretch Tool"), key: "R" },
        razor: { icon: "razor", tip: qsTr("Razor Tool"), key: "C" },
        spectralRepair: { icon: "spectralRepair", tip: qsTr("Spectral Repair Tool: drag over an audio clip's spectrogram to refill that area from the sound around it"), key: "" },
        slip: { icon: "slip", tip: qsTr("Slip Tool"), key: "Y" },
        slide: { icon: "slide", tip: qsTr("Slide Tool"), key: "U" },
        pen: { icon: "pen", tip: qsTr("Pen Tool: click a rubber band to add a keyframe"), key: "P" },
        hand: { icon: "hand", tip: qsTr("Hand Tool"), key: "H" },
        zoom: { icon: "zoom", tip: qsTr("Zoom Tool: click to zoom in, Alt-click to zoom out"), key: "Z" },
        type: { icon: "type", tip: qsTr("Type Tool: click in the Program Monitor"), key: "T" },
        verticalType: { icon: "verticalType", tip: qsTr("Vertical Type Tool: click in the Program Monitor"), key: "" },
        rectangle: { icon: "rectangle", tip: qsTr("Rectangle Tool: drag in the Program Monitor"), key: "" },
        ellipse: { icon: "ellipse", tip: qsTr("Ellipse Tool: drag in the Program Monitor"), key: "" },
        polygon: { icon: "polygon", tip: qsTr("Polygon Tool: drag in the Program Monitor"), key: "" },
        objectMask: { icon: "objectMask", tip: qsTr("Object Mask Tool: click an object in the Program Monitor to mask it"), key: "" },
        // Masks on the clip's Opacity, drawn in the Program Monitor.
        opacityEllipse: { icon: "maskEllipse", tip: qsTr("Ellipse Mask Tool: drag over the clip in the Program Monitor"), key: "" },
        opacityRect: { icon: "maskRect", tip: qsTr("Rectangle Mask Tool: drag over the clip in the Program Monitor"), key: "" },
        opacityPen: { icon: "maskPen", tip: qsTr("Pen Mask Tool: click points over the clip, Enter to close"), key: "" },
        // The Color workspace's mask tools: each adds a mask to the Color
        // panel's current Adjustment.
        maskObject: { icon: "objectMask", tip: qsTr("Object Mask Tool: click an object in the Program Monitor"), key: "" },
        maskEllipse: { icon: "maskEllipse", tip: qsTr("Ellipse Mask Tool: drag in the Program Monitor"), key: "" },
        maskRect: { icon: "maskRect", tip: qsTr("Rectangle Mask Tool: drag in the Program Monitor"), key: "" },
        maskPen: { icon: "maskPen", tip: qsTr("Pen Mask Tool: click points in the Program Monitor"), key: "" },
        maskHsl: { icon: "maskHsl", tip: qsTr("HSL Mask Tool: click a color in the Program Monitor"), key: "" },
        maskLuma: { icon: "maskLuma", tip: qsTr("Luminance Mask Tool: click a brightness in the Program Monitor"), key: "" }
    })
    readonly property var baseGroups: Ui.workspaceMode === "color"
        ? [["select"], ["maskObject", "maskEllipse", "maskRect", "maskPen", "maskHsl", "maskLuma"], ["hand", "zoom"]]
        : [["select"], ["trackForward", "trackBackward"], ["ripple", "roll", "rateStretch"],
           ["razor", "spectralRepair"], ["slip", "slide"], ["pen"], ["rectangle", "ellipse", "polygon"],
           ["opacityEllipse", "opacityRect", "opacityPen", "objectMask"], ["hand", "zoom"], ["type", "verticalType"]]
    // Switching to or from the Color workspace, a tool the new slots don't
    // offer (Razor, Slip, Pen... in Color; the mask tools outside it) gives
    // way to Select, so no tool is on without a button showing it.
    onBaseGroupsChanged: if (!baseGroups.some(g => g.indexOf(Ui.tool) >= 0)) Ui.tool = "select"
    // Tools taken out of their group, each with the slot index it sits at.
    readonly property var pinned: (prefs.toolsPinned || []).filter(p => baseGroups.some(g => g.length > 1 && g.indexOf(p.id) >= 0))
    readonly property var groups: {
        const ids = pinned.map(p => p.id)
        const out = []
        for (const g of baseGroups) {
            const rest = g.filter(t => ids.indexOf(t) < 0)
            if (rest.length)
                out.push(rest)
        }
        for (const p of pinned.slice().sort((a, b) => a.index - b.index))
            out.splice(Math.max(0, Math.min(p.index, out.length)), 0, [p.id])
        return out
    }
    function isPinned(id) { return pinned.some(p => p.id === id) }
    function groupName(id) {
        const g = baseGroups.find(g => g.indexOf(id) >= 0) || [id]
        return tools[g[0]].tip.split(":")[0]
    }
    function pinTool(id, index) {
        const list = (prefs.toolsPinned || []).filter(p => p.id !== id)
            .map(p => p.index >= index ? { id: p.id, index: p.index + 1 } : { id: p.id, index: p.index })
        prefs.set("toolsPinned", list.concat([{ id: id, index: index }]))
    }
    function unpinTool(id) {
        const gone = pinned.find(p => p.id === id)
        if (!gone)
            return
        prefs.set("toolsPinned", (prefs.toolsPinned || []).filter(p => p.id !== id)
                  .map(p => p.index > gone.index ? { id: p.id, index: p.index - 1 } : { id: p.id, index: p.index }))
    }
    // The slot a point (in the panel) drops at: before the nearest slot's
    // centre, or after the last; -1 off the panel.
    function dropIndex(x, y) {
        if (x < 0 || y < 0 || x > width || y > height)
            return -1
        let best = groups.length, bestDistance = 1e9
        for (let i = 0; i < slots.count; ++i) {
            const s = slots.itemAt(i)
            if (!s)
                continue
            const c = s.mapToItem(panel, s.width / 2, s.height / 2)
            const d = Math.hypot(c.x - x, c.y - y)
            if (d < bestDistance) {
                bestDistance = d
                best = x < c.x ? i : i + 1
            }
        }
        return best
    }
    // A tool being dragged out of a menu or off the panel.
    property string dragTool: ""
    property point dragAt: Qt.point(0, 0)
    function finishDrag(id, scene, fromSlot) {
        const at = panel.mapFromItem(null, scene.x, scene.y)
        const index = dropIndex(at.x, at.y)
        dragTool = ""
        if (index < 0) {
            if (fromSlot)
                unpinTool(id)
            return
        }
        if (fromSlot) {
            const current = groups.findIndex(g => g.length === 1 && g[0] === id)
            if (current >= 0 && (index === current || index === current + 1))
                return
            unpinTool(id)
            pinTool(id, index > current ? index - 1 : index)
        } else {
            pinTool(id, index)
        }
        Ui.tool = id
    }
    Rectangle {
        // The dragged tool under the pointer.
        parent: Overlay.overlay
        visible: panel.dragTool !== ""
        x: panel.dragAt.x - width / 2
        y: panel.dragAt.y - height / 2
        width: panel.cell
        height: panel.cell
        radius: 6
        z: 1000
        color: Style.accent
        opacity: 0.9
        Icon { anchors.centerIn: parent; name: panel.dragTool !== "" ? panel.tools[panel.dragTool].icon : ""; size: 15; color: Style.accentText }
    }

    // The tool each grouped slot shows: the last one picked from it.
    property var shown: ({})
    function front(group) {
        if (group.indexOf(Ui.tool) >= 0)
            return Ui.tool
        return shown[group[0]] || group[0]
    }
    function pick(group, id) {
        const next = Object.assign({}, shown)
        next[group[0]] = id
        shown = next
        Ui.tool = id
    }
    // A tool picked any other way (its shortcut, a menu) is remembered by
    // its slot too, so the slot doesn't flip back once another tool is on.
    Connections {
        target: Ui
        function onToolChanged() {
            for (const group of panel.groups)
                if (group.length > 1 && group.indexOf(Ui.tool) >= 0 && panel.shown[group[0]] !== Ui.tool) {
                    const next = Object.assign({}, panel.shown)
                    next[group[0]] = Ui.tool
                    panel.shown = next
                    break
                }
        }
    }

    readonly property int cell: 26
    readonly property int columns: Math.max(1, Math.floor((width - 8) / (cell + 4)))
    // The strip's width for a given width: just wide enough for its columns.
    function fitWidth(w) { const n = Math.max(1, Math.round((w - 10) / (cell + 4))); return n * (cell + 4) + 10 }

    // A window too short for every slot scrolls them (the wheel; the
    // active tool is brought into view when it changes), with fades at
    // the cut edges.
    Flickable {
        id: toolScroll
        anchors { fill: parent; topMargin: 8; bottomMargin: 4 }
        contentWidth: width
        contentHeight: toolFlow.height
        flickableDirection: Flickable.VerticalFlick
        // Slots drag out; only the wheel scrolls.
        interactive: false
        clip: true
        WheelScroller {}
        readonly property bool overflows: contentHeight > height + 0.5
        function revealActive() {
            for (let i = 0; i < slots.count; ++i) {
                const s = slots.itemAt(i)
                if (!s || !s.active)
                    continue
                if (s.y < contentY)
                    contentY = s.y
                else if (s.y + s.height > contentY + height)
                    contentY = s.y + s.height - height
                break
            }
            contentY = Math.max(0, Math.min(contentY, Math.max(0, contentHeight - height)))
        }
        onHeightChanged: Qt.callLater(revealActive)
        onContentHeightChanged: Qt.callLater(revealActive)
        Connections { target: Ui; function onToolChanged() { Qt.callLater(toolScroll.revealActive) } }
        Flow {
            id: toolFlow
            x: (toolScroll.width - width) / 2
            width: panel.columns * (panel.cell + 4) - 4
            spacing: 4
            Repeater {
                id: slots
                model: panel.groups
                IconButton {
                    id: slot
                    required property var modelData
                    readonly property string toolId: panel.front(modelData)
                    readonly property var tool: panel.tools[toolId]
                    readonly property bool active: Ui.tool === toolId
                    objectName: "tool-" + modelData[0]
                    width: panel.cell
                    height: panel.cell
                    icon: tool.icon
                    iconSize: 15
                    tip: tool.tip
                    shortcut: tool.key
                    selected: active
                    onClicked: Ui.tool = toolId
                    onPressAndHold: if (modelData.length > 1) slot.openGroup()
                    onRightClicked: if (modelData.length > 1) slot.openGroup()
                                    else if (panel.isPinned(toolId)) slot.openPin()
                    // A tool with a slot of its own: drag it to move it, off the
                    // panel to put it back in its group.
                    DragHandler {
                        enabled: slot.modelData.length === 1 && panel.isPinned(slot.toolId)
                        target: null
                        dragThreshold: 6
                        onActiveChanged: if (active) { panel.dragAt = centroid.scenePosition; panel.dragTool = slot.toolId } else panel.finishDrag(slot.toolId, panel.dragAt, true)
                        onCentroidChanged: if (active) panel.dragAt = centroid.scenePosition
                        onTranslationChanged: if (active) panel.dragAt = centroid.scenePosition
                    }
                    // The slot's menus are made when first opened (two per slot,
                    // with their items, were built at startup and on every change).
                    function openGroup() {
                        groupLoader.active = true
                        groupLoader.item.menu.popup(slot, slot.width, 0)
                    }
                    function openPin() {
                        pinLoader.active = true
                        pinLoader.item.menu.popup(slot, slot.width, 0)
                    }
                    Keys.onPressed: (event) => {
                        // The Menu key (or Alt+Down) opens a group's menu from the keyboard.
                        if (slot.modelData.length > 1 && (event.key === Qt.Key_Menu || (event.key === Qt.Key_Down && (event.modifiers & Qt.AltModifier)))) {
                            slot.openGroup()
                            event.accepted = true
                        }
                    }
                    Loader {
                        id: pinLoader
                        active: false
                        sourceComponent: Component {
                            Item {
                                readonly property alias menu: pinMenu
                                PMenu {
                                    id: pinMenu
                                    PMenuItem {
                                        objectName: "toolReturn"
                                        text: qsTr("Return to %1 Group").arg(panel.groupName(slot.toolId))
                                        onTriggered: panel.unpinTool(slot.toolId)
                                    }
                                }
                            }
                        }
                    }
                    // The corner triangle of a slot holding several tools; a click
                    // on it opens the slot's menu straight away.
                    Icon {
                        visible: slot.modelData.length > 1
                        anchors { right: parent.right; bottom: parent.bottom; margins: 1 }
                        name: "cornerTriangle"
                        size: 6
                        color: slot.active ? Style.accentText : Style.textDim
                    }
                    MouseArea {
                        visible: slot.modelData.length > 1
                        anchors { right: parent.right; bottom: parent.bottom }
                        // 14 px round the 6 px triangle.
                        width: 14
                        height: 14
                        onClicked: slot.openGroup()
                    }
                    Loader {
                        id: groupLoader
                        active: false
                        sourceComponent: Component {
                            Item {
                                readonly property alias menu: groupMenu
                    PMenu {
                        id: groupMenu
                        implicitWidth: 260
                        Instantiator {
                            model: slot.modelData.length > 1 ? slot.modelData : []
                            onObjectAdded: (index, object) => groupMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => groupMenu.removeItem(object)
                            delegate: PMenuItem {
                                readonly property string toolId: modelData
                                text: panel.tools[toolId].tip.split(":")[0]
                                iconName: panel.tools[toolId].icon
                                shortcut: panel.tools[toolId].key
                                checkable: true
                                bullet: true
                                checked: Ui.tool === toolId
                                onTriggered: panel.pick(slot.modelData, toolId)
                                // Dragged out onto the panel: a slot of its own. A
                                // plain click still picks the tool.
                                MouseArea {
                                    anchors.fill: parent
                                    preventStealing: true
                                    property point start
                                    property bool dragging: false
                                    onPressed: (mouse) => { start = Qt.point(mouse.x, mouse.y); dragging = false }
                                    onPositionChanged: (mouse) => {
                                        if (!dragging && Math.hypot(mouse.x - start.x, mouse.y - start.y) > 6) {
                                            dragging = true
                                            panel.dragTool = toolId
                                        }
                                        if (dragging)
                                            panel.dragAt = mapToItem(null, mouse.x, mouse.y)
                                    }
                                    onReleased: (mouse) => {
                                        if (!dragging)
                                            return
                                        const scene = mapToItem(null, mouse.x, mouse.y)
                                        dragging = false
                                        groupMenu.dismiss()
                                        panel.finishDrag(toolId, scene, false)
                                    }
                                    onClicked: if (!dragging) { panel.pick(slot.modelData, toolId); groupMenu.dismiss() }
                                }
                            }
                        }
                    }
                            }
                        }
                    }
                }
            }
        }
    }
    Rectangle {
        visible: toolScroll.overflows && toolScroll.contentY > 0.5
        x: 1; width: parent.width - 2; y: toolScroll.y; height: 12
        gradient: Gradient { GradientStop { position: 0; color: Style.panel } GradientStop { position: 1; color: "transparent" } }
    }
    Rectangle {
        visible: toolScroll.overflows && toolScroll.contentY + toolScroll.height < toolScroll.contentHeight - 0.5
        x: 1; width: parent.width - 2; y: toolScroll.y + toolScroll.height - height; height: 12
        gradient: Gradient { GradientStop { position: 0; color: "transparent" } GradientStop { position: 1; color: Style.panel } }
    }
}
