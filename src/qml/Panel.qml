import QtQuick
import QtQuick.Layouts

// A Premiere panel frame: tabs along the top with the panel menu, the
// active panel outlined in blue, content below. `~` maximizes the panel
// under the pointer.
Rectangle {
    id: panel
    property var titles: []
    property int current: 0
    // The page shown: the current tab's, unless every tab shares one page
    // (the timeline's sequence tabs all show its one page).
    property int page: current
    property string panelId
    property alias extras: extraRow.data
    property var panelMenu: null
    property var closable: []          // tab indexes that show a close button
    // Tabs drag sideways to reorder (sequence tabs), emitting tabMoved.
    property bool reorderable: false
    property bool square: false
    property int dragFrom: -1
    property int dragTo: -1
    signal tabMoved(int from, int to)
    signal tabClicked(int index)
    signal tabClosed(int index)
    signal tabMenu(int index)
    default property alias content: stack.data

    // Screen readers: the panel by its current tab's name.
    Accessible.role: Accessible.Pane
    Accessible.name: titles[current] !== undefined ? String(titles[current]) : panelId
    color: Style.panel
    radius: panel.square ? 0 : Style.frameRadius
    border.width: 1
    border.color: Ui.activePanel === panelId ? Style.focus : Style.border
    clip: true
    RoundCorners { visible: !panel.square; borderColor: panel.border.color }

    // The panel under the pointer, given up on exit or hide unless
    // another has taken it since (as DockFrame's).
    HoverHandler {
        id: hover
        onHoveredChanged: panel.syncHover()
    }
    onVisibleChanged: syncHover()
    Component.onDestruction: if (hoverHeld && Ui.hoveredPanel === panelId) Ui.hoveredPanel = ""
    property bool hoverHeld: false
    function syncHover() {
        const on = hover.hovered && visible
        if (on)
            Ui.hoveredPanel = panelId
        else if (hoverHeld && Ui.hoveredPanel === panelId)
            Ui.hoveredPanel = ""
        hoverHeld = on
    }

    Rectangle {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 1 }
        height: 24
        color: Style.header

        // The tabs scroll sideways when they don't fit (the wheel turns
        // them; the list button and the current tab bring the rest in), with
        // the list and panel menu buttons kept right after them.
        Flickable {
            id: tabStrip
            objectName: "tabStrip"
            x: 4
            height: parent.height
            // Room left of the extras, less the panel menu button; the list
            // button takes its own room only when the tabs overflow.
            readonly property real room: extraRow.x - 6 - x - (panel.panelMenu !== null ? 22 : 0)
            readonly property bool overflows: tabRow.width > room + 0.5
            width: Math.max(0, Math.min(tabRow.width, room - (overflows ? 20 : 0)))
            contentWidth: tabRow.width
            contentHeight: height
            flickableDirection: Flickable.HorizontalFlick
            // Dragging a tab reorders it; only the wheel scrolls the strip.
            interactive: false
            clip: true
            WheelScroller {}
            // Brings a tab wholly into view: the current one when it changes,
            // a tab is added or the strip narrows.
            function reveal(index) {
                const t = tabs.itemAt(index)
                if (!t)
                    return
                if (t.x < contentX)
                    contentX = t.x
                else if (t.x + t.width > contentX + width)
                    contentX = Math.min(t.x + t.width - width, Math.max(0, contentWidth - width))
                contentX = Math.max(0, Math.min(contentX, Math.max(0, contentWidth - width)))
            }
            function revealCurrent() { reveal(panel.current) }
            onWidthChanged: Qt.callLater(revealCurrent)
            onContentWidthChanged: Qt.callLater(revealCurrent)
            Connections { target: panel; function onCurrentChanged() { Qt.callLater(tabStrip.revealCurrent) } }
        Row {
            id: tabRow
            height: tabStrip.height
            spacing: 0
            Repeater {
                id: tabs
                model: panel.titles
                Item {
                    id: tabItem
                    objectName: "tab" + index
                    // Always size to the DemiBold label width so switching tabs never shifts siblings.
                    TextMetrics {
                        id: boldMetrics
                        font.family: Style.font
                        font.pixelSize: Style.body
                        font.weight: Font.DemiBold
                        text: String(modelData)
                    }
                    width: Math.ceil(boldMetrics.advanceWidth) + 22 + (closeButton.visible ? 20 : 0)
                    height: parent.height
                    opacity: panel.dragFrom === index ? 0.5 : 1
                    Behavior on opacity { NumberAnimation { duration: Style.motion(90) } }
                    Rectangle {
                        anchors.fill: parent
                        color: index === panel.current ? Style.panel
                               : tabMouse.containsMouse ? Style.hover : "transparent"
                        Behavior on color { ColorAnimation { duration: Style.motion(90) } }
                    }
                    Rectangle {
                        visible: index < tabs.count - 1
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: 1
                        height: parent.height - 8
                        color: Style.border
                        opacity: index === panel.current || index + 1 === panel.current ? 0.35 : 0.65
                    }
                    Text {
                        id: tabLabel
                        x: 11
                        width: Math.ceil(boldMetrics.advanceWidth)
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData
                        color: index === panel.current ? Style.strong : tabMouse.containsMouse ? Style.text : Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.body
                        font.weight: index === panel.current ? Font.DemiBold : Font.Normal
                        renderType: Text.NativeRendering
                        Behavior on color { ColorAnimation { duration: Style.motion(90) } }
                    }
                    Rectangle {
                        visible: index === panel.current
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                        height: 2
                        color: Ui.activePanel === panel.panelId ? Style.accent : Style.gray(0.55)
                        Behavior on color { ColorAnimation { duration: Style.motion(90) } }
                    }
                    MouseArea {
                        id: tabMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
                        property real pressX: 0
                        onPressed: (event) => { pressX = event.x; panel.dragFrom = -1; panel.dragTo = -1 }
                        // Dragged past a few pixels: the tab it's over is
                        // where it goes, marked with a line until release.
                        onPositionChanged: (event) => {
                            if (!panel.reorderable || !(pressedButtons & Qt.LeftButton))
                                return
                            if (panel.dragFrom < 0 && Math.abs(event.x - pressX) < 8)
                                return
                            panel.dragFrom = index
                            const p = mapToItem(tabRow, event.x, height / 2)
                            let to = 0
                            for (let i = 0; i < tabs.count; ++i) {
                                const t = tabs.itemAt(i)
                                if (t && p.x > t.x + t.width / 2)
                                    to = i + 1
                            }
                            panel.dragTo = to
                        }
                        onReleased: {
                            const from = panel.dragFrom, to = panel.dragTo
                            panel.dragFrom = panel.dragTo = -1
                            if (from >= 0 && to >= 0 && to !== from && to !== from + 1)
                                panel.tabMoved(from, to > from ? to - 1 : to)
                        }
                        onClicked: (event) => {
                            // Middle-click closes a tab that has a close button.
                            if (event.button === Qt.MiddleButton) {
                                if (panel.closable.indexOf(index) >= 0)
                                    panel.tabClosed(index)
                                return
                            }
                            // The owner's model moves `current` (setting it
                            // here broke its binding to the active sequence).
                            Ui.activatePanel(panel.panelId)
                            panel.tabClicked(index)
                            if (event.button === Qt.RightButton)
                                panel.tabMenu(index)
                        }
                        onDoubleClicked: Ui.maximizedPanel = Ui.maximizedPanel === panel.panelId ? "" : panel.panelId
                    }
                    IconButton {
                        id: closeButton
                        visible: panel.closable.indexOf(index) >= 0
                        square: panel.square
                        anchors.right: parent.right
                        anchors.rightMargin: 4
                        anchors.verticalCenter: parent.verticalCenter
                        // Big and bright enough to find and hit: the cross of the
                        // tab in front in the text's color, the others dimmer
                        // until the pointer is on them.
                        width: 18; height: 18
                        icon: "close"; iconSize: 11
                        tint: index === panel.current ? Style.text : Style.textDim
                        opacity: index === panel.current || tabMouse.containsMouse || hovered ? 1 : 0.45
                        Behavior on opacity { NumberAnimation { duration: Style.motion(90) } }
                        onClicked: panel.tabClosed(index)
                    }
                }
            }
        }
            // Where a dragged tab will land.
            Rectangle {
                visible: panel.dragFrom >= 0 && panel.dragTo >= 0
                readonly property Item at: tabs.itemAt(Math.min(panel.dragTo, tabs.count - 1))
                x: (at ? (panel.dragTo >= tabs.count ? at.x + at.width : at.x) : 0) - 1
                width: 2
                height: parent.height
                color: Style.accent
            }
        }
        // Fades at a cut edge say more tabs lie that way.
        Rectangle {
            visible: tabStrip.overflows && tabStrip.contentX > 0.5
            x: tabStrip.x
            width: 14
            height: parent.height
            gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: Style.header } GradientStop { position: 1; color: "transparent" } }
        }
        Rectangle {
            visible: tabStrip.overflows && tabStrip.contentX + tabStrip.width < tabStrip.contentWidth - 0.5
            x: tabStrip.x + tabStrip.width - width
            width: 14
            height: parent.height
            gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: "transparent" } GradientStop { position: 1; color: Style.header } }
        }
        Row {
            id: tabTools
            x: tabStrip.x + tabStrip.width
            height: parent.height
            // Every tab, to pick one that's scrolled away.
            IconButton {
                objectName: "panelTabOverflow"
                visible: tabStrip.overflows
                square: panel.square
                anchors.verticalCenter: parent.verticalCenter
                width: 20
                icon: "chevronsRight"
                iconSize: 13
                tip: qsTr("All Tabs")
                onClicked: {
                    overflowLoader.active = true
                    overflowLoader.item.popup(this, 0, height)
                }
            }
            IconButton {
                visible: panel.panelMenu !== null
                square: panel.square
                anchors.verticalCenter: parent.verticalCenter
                width: 22
                icon: "list"
                iconSize: 12
                tip: qsTr("Panel menu")
                onClicked: if (panel.panelMenu) panel.panelMenu.popup(this, 0, height)
            }
        }
        Row {
            id: extraRow
            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
            spacing: 2
        }
    }

    // The tab list, made on its first opening.
    readonly property var overflowMenu: overflowLoader.item
    Loader {
        id: overflowLoader
        active: false
        sourceComponent: PMenu {
            id: overflowMenu
            Instantiator {
                model: panel.titles
                onObjectAdded: (index, object) => overflowMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => overflowMenu.removeItem(object)
                delegate: PMenuItem {
                    required property int index
                    required property var modelData
                    text: String(modelData)
                    checkable: true
                    bullet: true
                    checked: index === panel.current
                    onTriggered: {
                        // The click toggled the check: it follows the current tab again.
                        checked = Qt.binding(() => index === panel.current)
                        panel.current = index
                        Ui.activePanel = panel.panelId
                        panel.tabClicked(index)
                    }
                }
            }
        }
    }

    StackLayout {
        id: stack
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: parent.bottom; margins: 1 }
        currentIndex: panel.page
    }
}
