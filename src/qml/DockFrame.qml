import QtQuick
import QtQuick.Layouts
Item {
    id: frame
    property string slot
    readonly property alias headerSlot: headerSlotItem
    property real headerExtraWidth: 0
    property string showSlot: slot
    readonly property var panels: Ui.stable("frame:" + showSlot, (Ui.layout.frames || {})[showSlot] || [])
    readonly property string currentId: { Ui.layout; return Ui.currentOf(showSlot) }
    readonly property string panelId: currentId
    readonly property bool floating: Ui.isFloating(showSlot)
    readonly property var split: slot === "max" || floating ? null : ((Ui.layout.splits || {})[showSlot] || null)
    readonly property bool stacked: ((Ui.layout.stacked || {})[showSlot]) === true
    function undockGeometry(offsetX, offsetY) {
        const p = own.mapToGlobal(offsetX || 0, offsetY || 0)
        return { x: Math.round(p.x), y: Math.round(p.y), width: Math.max(320, Math.round(own.width)), height: Math.max(240, Math.round(own.height)) }
    }
    property real splitSize: split ? split.size : 0.5
    onSplitChanged: splitSize = split ? split.size : 0.5
    readonly property bool splitAcross: split !== null && (split.edge === "left" || split.edge === "right")
    readonly property real splitExtent: split === null ? 0 : Math.round((splitAcross ? width : height) * Math.max(0.15, Math.min(0.85, splitSize)))
    readonly property int gap: 4
    function claim() {
        if (!visible || !holder) return
        const item = Ui.ensurePanel(currentId)
        for (let i = holder.children.length - 1; i >= 0; --i) {
            const child = holder.children[i]
            if (child !== item && Ui.panelPool) child.parent = Ui.panelPool
        }
        if (item && item.parent !== holder) {
            item.parent = holder
            item.anchors.fill = holder
        }
    }
    onCurrentIdChanged: Qt.callLater(claim)
    onVisibleChanged: Qt.callLater(claim)
    Component.onCompleted: Qt.callLater(claim)
    Connections {
        target: Ui
        function onPanelItemsChanged() { Qt.callLater(frame.claim) }
        function onLayoutApplied() { Qt.callLater(frame.claim) }
    }
    Loader {
        id: splitLoader; active: frame.split !== null; source: "DockFrame.qml"
        x: !frame.split ? 0 : frame.split.edge === "right" ? frame.width - frame.splitExtent : 0
        y: !frame.split ? 0 : frame.split.edge === "bottom" ? frame.height - frame.splitExtent : 0
        width: !frame.split ? 0 : frame.splitAcross ? frame.splitExtent - frame.gap : frame.width
        height: !frame.split ? 0 : frame.splitAcross ? frame.height : frame.splitExtent - frame.gap
        onLoaded: item.slot = Qt.binding(() => frame.split ? frame.split.slot : "")
    }
    Rectangle {
        visible: frame.split !== null; objectName: "splitHandle"
        color: splitDrag.pressed ? Style.accent : splitDrag.containsMouse ? Style.splitHover : "transparent"
        x: !frame.split ? 0 : frame.splitAcross ? (frame.split.edge === "left" ? frame.splitExtent - frame.gap : frame.width - frame.splitExtent) : 0
        y: !frame.split ? 0 : frame.splitAcross ? 0 : (frame.split.edge === "top" ? frame.splitExtent - frame.gap : frame.height - frame.splitExtent)
        width: frame.splitAcross ? frame.gap : frame.width; height: frame.splitAcross ? frame.height : frame.gap
        MouseArea {
            id: splitDrag; anchors.fill: parent; hoverEnabled: true; cursorShape: frame.splitAcross ? Qt.SplitHCursor : Qt.SplitVCursor
            onPositionChanged: (event) => {
                if (!pressed) return
                const p = mapToItem(frame, event.x, event.y)
                const along = frame.splitAcross ? p.x / frame.width : p.y / frame.height
                frame.splitSize = Math.max(0.15, Math.min(0.85, frame.split.edge === "left" || frame.split.edge === "top" ? along : 1 - along))
            }
            onReleased: Ui.setSplitSize(frame.showSlot, frame.splitSize)
        }
    }
    readonly property bool collapsedRail: !floating && slot !== "max" && !frame.stacked
                                          && frame.panels.length > 0 && own.width > 0 && own.width < 110
                                          && frame.currentId !== "program" && frame.currentId !== "source"
    Rectangle {
    id: own; x: frame.split && frame.split.edge === "left" ? frame.splitExtent : 0; y: frame.split && frame.split.edge === "top" ? frame.splitExtent : 0
    width: frame.splitAcross ? frame.width - frame.splitExtent : frame.width
    height: frame.split && !frame.splitAcross ? frame.height - frame.splitExtent : frame.height; color: Style.panel; radius: Style.frameRadius; border.width: 1
    border.color: Ui.activePanel === frame.currentId && frame.currentId !== "" ? Style.focus : Style.border; clip: true
    RoundCorners { borderColor: own.border.color }
    HoverHandler { onHoveredChanged: if (hovered && frame.currentId !== "") Ui.hoveredPanel = frame.currentId }
    Rectangle {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 1 }
        height: frame.stacked || frame.collapsedRail ? 0 : 28; visible: !frame.stacked && !frame.collapsedRail
        color: headerDrop.containsDrag ? Qt.alpha(Style.accent, 0.25) : Style.header
        Flickable {
            id: tabStrip
            anchors { left: parent.left; leftMargin: 4; top: parent.top; bottom: parent.bottom; right: headerSlotItem.left }
            contentWidth: tabRow.width; contentHeight: height; flickableDirection: Flickable.HorizontalFlick; boundsBehavior: Flickable.StopAtBounds
            interactive: false; clip: true
            function activeTabItem() {
                for (let i = 0; i < tabRepeater.count; ++i) {
                    const it = tabRepeater.itemAt(i)
                    if (it && it.current) return it
                }
                return null
            }
            function ensureVisible(item, instant) {
                if (!item || contentWidth <= width) {
                    if (contentWidth <= width) contentX = 0
                    return
                }
                let target = contentX
                if (item.x < contentX)
                    target = item.x
                else if (item.x + item.width > contentX + width) target = item.x + item.width - width
                target = Math.max(0, Math.min(contentWidth - width, target))
                if (instant) {
                    scrollAnim.stop()
                    contentX = target
                } else { scrollTo(target) }
            }
            function scrollTo(x) {
                scrollAnim.stop()
                scrollAnim.to = Math.max(0, Math.min(contentWidth - width, x))
                scrollAnim.start()
            }
            NumberAnimation { id: scrollAnim; target: tabStrip; property: "contentX"; duration: Style.motion(140); easing.type: Easing.OutCubic }
            onWidthChanged: {
                if (contentX > Math.max(0, contentWidth - width)) contentX = Math.max(0, contentWidth - width)
                const cur = activeTabItem()
                if (cur) ensureVisible(cur, true)
            }
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: (event) => {
                    const pixel = event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0
                    const d = pixel ? (Math.abs(event.pixelDelta.x) > Math.abs(event.pixelDelta.y) ? -event.pixelDelta.x : -event.pixelDelta.y)
                                    : -(Math.abs(event.angleDelta.x) > Math.abs(event.angleDelta.y) ? event.angleDelta.x : event.angleDelta.y) / 2
                    scrollAnim.stop()
                    tabStrip.contentX = Math.max(0, Math.min(tabStrip.contentWidth - tabStrip.width, tabStrip.contentX + d))
                }
            }
        Row {
            id: tabRow; height: tabStrip.height; spacing: 0
            Repeater {
                id: tabRepeater; model: frame.panels
                Item {
                    id: tab; objectName: "dockTab_" + modelData
                    required property string modelData
                    required property int index
                    readonly property bool current: modelData === frame.currentId
                    onCurrentChanged: if (current) Qt.callLater(tabStrip.ensureVisible, tab)
                    TextMetrics { id: boldMetrics; font.family: Style.font; font.pixelSize: Style.body; font.weight: Font.DemiBold; text: tabLabel.text }
                    activeFocusOnTab: true; Accessible.role: Accessible.PageTab; Accessible.name: tabLabel.text; Accessible.selected: tab.current
                    Accessible.onPressAction: Ui.setCurrent(frame.showSlot, tab.modelData)
                    function showNeighbour(step) {
                        const next = frame.panels[tab.index + step]
                        if (next === undefined) return
                        Ui.setCurrent(frame.showSlot, next)
                        Ui.activePanel = next
                        const item = tabRepeater.itemAt(tab.index + step)
                        if (item) item.forceActiveFocus(Qt.TabFocusReason)
                    }
                    Keys.onLeftPressed: showNeighbour(-1)
                    Keys.onRightPressed: showNeighbour(1)
                    Keys.onSpacePressed: { Ui.setCurrent(frame.showSlot, tab.modelData); Ui.activePanel = tab.modelData }
                    Keys.onReturnPressed: { Ui.setCurrent(frame.showSlot, tab.modelData); Ui.activePanel = tab.modelData }
                    Rectangle { anchors.fill: parent; anchors.margins: 2; visible: tab.activeFocus; color: "transparent"; border.color: Style.accent; radius: Style.radius }
                    readonly property real naturalWidth: Math.ceil(boldMetrics.advanceWidth) + 22
                    width: tabStrip.width > 0 ? Math.min(naturalWidth, Math.max(48, tabStrip.width)) : naturalWidth; height: parent.height
                    Text {
                        id: tabLabel; anchors.verticalCenter: parent.verticalCenter; anchors.left: parent.left; anchors.right: parent.right; anchors.leftMargin: 10
                        anchors.rightMargin: 10; horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight; text: Ui.panelTitle(tab.modelData)
                        color: tab.current ? Style.strong : tabMouse.containsMouse ? Style.text : Style.textDim; font.family: Style.font; font.pixelSize: Style.body
                        font.weight: tab.current ? Font.DemiBold : Font.Normal; renderType: Text.NativeRendering
                    }
                    PTip { visible: tabMouse.containsMouse && tabLabel.truncated; text: tabLabel.text }
                    Rectangle {
                        visible: tab.current
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 8; rightMargin: 8 }
                        height: 2; radius: 1; color: Ui.activePanel === tab.modelData ? Style.accent : Style.gray(0.55)
                    }
                    MouseArea {
                        id: tabMouse; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton
                        drag.target: frame.floating ? null : Ui.dragProxy; drag.threshold: 10
                        onPressed: (event) => {
                            Ui.placeDragProxy(this, event.x, event.y)
                            Ui.setCurrent(frame.showSlot, tab.modelData)
                            Ui.activePanel = tab.modelData
                            if (event.button === Qt.RightButton) {
                                frame.menuPanel = tab.modelData
                                panelMenu.popup()
                            }
                        }
                        drag.onActiveChanged: {
                            if (drag.active) {
                                Ui.dragPanel = tab.modelData
                                Ui.dragProxy.label = Ui.panelTitle(tab.modelData)
                                Ui.dragProxy.Drag.keys = ["a1edit/panel"]
                                Ui.dragProxy.Drag.active = true
                            } else if (keymap.keyboardModifiers() & Qt.ControlModifier) {
                                Ui.dragProxy.Drag.cancel()
                                Ui.dragProxy.Drag.active = false
                                Ui.dragPanel = ""
                                const p = Ui.dragProxy.mapToGlobal(0, 0)
                                Ui.undockPanel(tab.modelData, { x: Math.round(p.x), y: Math.round(p.y),
                                                                width: Math.max(320, Math.round(frame.width)), height: Math.max(240, Math.round(frame.height)) })
                            } else {
                                if (Ui.dragProxy.Drag.active)
                                    Ui.dragProxy.Drag.drop()
                                Ui.dragProxy.Drag.active = false
                                Ui.dragPanel = ""
                            }
                        }
                        onDoubleClicked: if (!frame.floating) Ui.maximizedPanel = Ui.maximizedPanel === tab.modelData ? "" : tab.modelData
                    }
                }
            }
        }
        }
        Rectangle {
            visible: tabStrip.contentX > 1
            anchors { left: tabStrip.left; top: tabStrip.top; bottom: tabStrip.bottom }
            width: 18
            gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: Style.header } GradientStop { position: 1; color: Qt.alpha(Style.header, 0) } }
        }
        Rectangle {
            visible: tabStrip.contentX < tabStrip.contentWidth - tabStrip.width - 1
            anchors { right: tabStrip.right; top: tabStrip.top; bottom: tabStrip.bottom }
            width: 18
            gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: Qt.alpha(Style.header, 0) } GradientStop { position: 1; color: Style.header } }
        }
        Item {
            id: headerSlotItem
            anchors { right: tabTools.left; rightMargin: frame.headerExtraWidth > 0 ? 4 : 0; top: parent.top; bottom: parent.bottom }
            width: frame.headerExtraWidth
        }
        Row {
            id: tabTools
            anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
            IconButton {
                objectName: "tabOverflow"; width: 22; implicitHeight: 22; visible: tabStrip.contentWidth > tabStrip.width + 1; icon: "chevronsRight"; iconSize: 13
                tip: qsTr("All Panels in Group")
                onClicked: tabListMenu.popup(this, 0, height)
                PMenu {
                    id: tabListMenu
                    Instantiator {
                        model: frame.panels
                        onObjectAdded: (index, object) => tabListMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => tabListMenu.removeItem(object)
                        delegate: PMenuItem {
                            text: Ui.panelTitle(modelData); checkable: true; checked: modelData === frame.currentId
                            onTriggered: { Ui.setCurrent(frame.showSlot, modelData); Ui.activePanel = modelData }
                        }
                    }
                }
            }
            IconButton {
                width: 22; implicitHeight: 22; icon: "hamburger"; iconSize: 14; visible: frame.currentId !== ""; tip: qsTr("Panel menu")
                onClicked: {
                    frame.menuPanel = frame.currentId
                    panelMenu.popup(this, 0, height)
                }
            }
        }
        DropArea {
            id: headerDrop; anchors.fill: parent; keys: ["a1edit/panel"]
            onDropped: (drop) => {
                let index = frame.panels.length
                const x = drop.x - tabStrip.x + tabStrip.contentX
                for (let i = 0; i < tabRow.children.length; ++i) {
                    const child = tabRow.children[i]
                    if (child.modelData !== undefined && x < child.x + child.width / 2) {
                        index = child.index
                        break
                    }
                }
                Ui.movePanel(Ui.dragPanel, frame.showSlot, index)
            }
        }
    }
    Item {
        id: holder; visible: !frame.collapsedRail
        readonly property int stackAt: Math.max(0, frame.panels.indexOf(frame.currentId))
        x: 1; width: parent.width - 2; y: frame.stacked ? 1 + (stackAt + 1) * frame.stackRow : header.y + header.height
        height: frame.stacked ? parent.height - 2 - frame.panels.length * frame.stackRow : parent.height - y - 1
    }
    DropArea {
        id: bodyDrop; objectName: "dockBody_" + frame.showSlot; anchors.fill: holder; keys: ["a1edit/panel"]
        property string zone: ""
        function zoneAt(x, y) {
            if (frame.floating || frame.slot === "max" || width < 120 || height < 120) return ""
            const fx = x / width, fy = y / height
            const near = Math.min(fx, 1 - fx, fy, 1 - fy)
            if (near > 0.22) return ""
            return near === fx ? "left" : near === 1 - fx ? "right" : near === fy ? "top" : "bottom"
        }
        onPositionChanged: (drag) => zone = zoneAt(drag.x, drag.y)
        onExited: zone = ""
        onDropped: (drop) => {
            const edge = zoneAt(drop.x, drop.y)
            zone = ""
            if (edge !== "")
                Ui.splitFrame(frame.showSlot, edge, Ui.dragPanel)
            else
                Ui.movePanel(Ui.dragPanel, frame.showSlot, -1)
        }
        Rectangle {
            visible: bodyDrop.containsDrag; x: bodyDrop.zone === "right" ? parent.width / 2 : 0; y: bodyDrop.zone === "bottom" ? parent.height / 2 : 0
            width: bodyDrop.zone === "left" || bodyDrop.zone === "right" ? parent.width / 2 : parent.width
            height: bodyDrop.zone === "top" || bodyDrop.zone === "bottom" ? parent.height / 2 : parent.height
            color: Qt.alpha(Style.accent, bodyDrop.zone === "" ? 0.18 : 0.3); border.color: Style.accent; border.width: 2
        }
    }
    Column {
        objectName: "collapsedDockRail"; visible: frame.collapsedRail
        anchors { fill: parent; margins: 2 }
        spacing: 4; z: 15
        Repeater {
            model: frame.collapsedRail ? frame.panels : []
            Rectangle {
                required property string modelData
                width: parent.width; height: 28; radius: 4
                color: modelData === frame.currentId ? Style.accent : railMouse.containsMouse ? Style.hover : Style.header
                Text {
                    anchors.centerIn: parent; text: Ui.panelTitle(modelData).slice(0, 2).toUpperCase(); color: modelData === frame.currentId ? "white" : Style.text
                    font.pixelSize: Style.small; font.weight: Font.DemiBold
                }
                MouseArea {
                    id: railMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                    onClicked: { Ui.showPanel(modelData); Ui.activePanel = modelData; Ui.maximizedPanel = modelData }
                }
                PTip { visible: railMouse.containsMouse; text: qsTr("%1 (click to expand)").arg(Ui.panelTitle(modelData)) }
            }
        }
    }
    Text {
        anchors.centerIn: holder; visible: frame.panels.length === 0 && !frame.collapsedRail
        text: qsTr("Drag a panel's tab here, or open one from the Window menu."); color: Style.textFaint; font.pixelSize: Style.body
        width: Math.min(260, holder.width - 20); wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter
    }
    Repeater {
        model: frame.stacked ? frame.panels : []
        Rectangle {
            id: stackRow
            required property string modelData
            required property int index
            readonly property int at: frame.panels.indexOf(frame.currentId)
            readonly property bool current: modelData === frame.currentId
            objectName: "stackHeader"; x: 1; width: own.width - 2; height: frame.stackRow
            y: 1 + (index <= at ? index * frame.stackRow : own.height - 2 - (frame.panels.length - index) * frame.stackRow)
            color: current ? Style.header : stackMouse.containsMouse ? Style.gray(0.2) : Style.gray(0.16)
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Style.border }
            Text {
                anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
                text: (stackRow.current ? "\u25BE  " : "\u25B8  ") + Ui.panelTitle(stackRow.modelData); color: stackRow.current ? Style.strong : Style.textDim
                font.family: Style.font; font.pixelSize: Style.body; font.weight: stackRow.current ? Font.DemiBold : Font.Normal; renderType: Text.NativeRendering
            }
            MouseArea {
                id: stackMouse; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: (event) => {
                    Ui.setCurrent(frame.showSlot, stackRow.modelData)
                    Ui.activePanel = stackRow.modelData
                    if (event.button === Qt.RightButton) {
                        frame.menuPanel = stackRow.modelData
                        panelMenu.popup()
                    }
                }
            }
        }
    }
    }
    readonly property int stackRow: 24
    property string menuPanel: ""
    PMenu {
        id: panelMenu
        PMenuItem { text: qsTr("Close Panel"); onTriggered: Ui.closePanel(frame.menuPanel) }
        PMenuItem { text: qsTr("Undock Panel"); enabled: !frame.floating || frame.panels.length > 1; onTriggered: Ui.undockPanel(frame.menuPanel, frame.undockGeometry(24, 24)) }
        PMenuItem { text: qsTr("Undock Panel Group"); enabled: !frame.floating && frame.panels.length > 0; onTriggered: Ui.undockGroup(frame.showSlot, frame.undockGeometry(24, 24)) }
        PMenuItem { text: qsTr("Dock Panel"); visible: frame.floating; height: visible ? implicitHeight : 0; onTriggered: Ui.dockPanel(frame.menuPanel) }
        PMenuItem {
            text: qsTr("Close Panel Group"); enabled: frame.panels.length > 0
            onTriggered: { if (frame.floating) Ui.closeFloating(frame.showSlot); else for (const id of frame.panels.slice()) Ui.closePanel(id) }
        }
        PMenuItem {
            text: Ui.maximizedPanel !== "" ? qsTr("Restore Frame Size") : qsTr("Maximize Frame"); enabled: !frame.floating
            onTriggered: Ui.maximizedPanel = Ui.maximizedPanel !== "" ? "" : frame.menuPanel
        }
        PMenu {
            title: qsTr("Panel Group Settings")
            PMenuItem {
                objectName: "stackedPanelGroup"; text: qsTr("Stacked Panel Group"); checkable: true; checked: frame.stacked
                enabled: !frame.floating && frame.slot !== "max" || frame.stacked
                onTriggered: Ui.setStacked(frame.showSlot, !frame.stacked)
            }
            PMenuItem {
                text: qsTr("Close Other Panels in Group"); enabled: frame.panels.length > 1
                onTriggered: { for (const id of frame.panels.slice()) if (id !== frame.menuPanel) Ui.closePanel(id) }
            }
        }
        PMenu {
            title: qsTr("Move Panel To")
            Repeater {
                model: [{ slot: "A", name: qsTr("Top Left Frame") }, { slot: "B", name: qsTr("Top Middle Frame") },
                        { slot: "C", name: qsTr("Top Right Frame") }, { slot: "D", name: qsTr("Bottom Left Frame") }]
                PMenuItem {
                    required property var modelData
                    text: modelData.name; enabled: modelData.slot !== frame.showSlot
                    onTriggered: Ui.movePanel(frame.menuPanel, modelData.slot, -1)
                }
            }
        }
        PMenuSeparator {}
        Repeater {
            model: ({
                project: ["project.newBin", "file.import", "project.listView", "project.iconView", "project.freeformView",
                          "project.alignToGrid", "project.resetToGrid", "file.linkMedia", "project.newSearchBin",
                          "panel.project.toggleView", "panel.project.thumbnails", "project.multicamThumbsGrid",
                          "project.multicamThumbsCamera", "project.sourceEffectThumbs", "panel.project.hoverScrub", "panel.project.thumbControlsAll",
                          "panel.project.previewArea", "panel.project.refreshSort", "panel.project.metadataDisplay",
                          "panel.project.fontSmall", "panel.project.fontMedium", "panel.project.fontLarge",
                          "panel.project.fontExtraLarge", "project.automate", "project.readOnly"],
                markers: ["markers.add", "markers.clearAll"],
                mixer: ["mixer.showHideTracks", "mixer.loop", "mixer.meterInputs", "mixer.touchAfterWrite"],
                program: ["view.safeMargins", "file.exportFrame", "view.rulers", "view.guides", "view.addGuide", "monitor.buttonEditor"],
                source: ["view.safeMargins", "monitor.buttonEditor"],
                effects: ["effects.importPremiere", "effects.exportPresets"],
                lumetri: ["lumetri.browseLook", "lumetri.saveCube"],
                effectControls: ["effectControls.timelineView", "effectControls.pinToClip", "effectControls.snap", "effectControls.audioUnits",
                                 "effectControls.loopAudio", "effectControls.audioPlayback",
                                 "effectControls.filterKeyframed", "effectControls.effectEnabled", "effectControls.removeEffects",
                                 "effectControls.removeSelectedEffect", "effectControls.savePreset"],
                history: ["edit.undo", "edit.redo"]
            })[frame.menuPanel] || []
            PMenuItem {
                required property string modelData
                command: modelData
                readonly property var tick: Ui.commandChecked(modelData)
                checkable: tick !== undefined; checked: tick === true
            }
        }
    }
}
