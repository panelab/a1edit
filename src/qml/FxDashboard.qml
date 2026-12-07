import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Dashboard (Window > Extensions > Dashboard), after the panel Film
// Impact's modern effects came with: every modern effect and transition as
// a live preview tile. Resting on a tile plays it (transitions and the
// animated effects); a click picks it; Apply (or a double-click) puts an
// effect on the selected clips or a transition at the playhead's edit.
// The list is read when the window opens; closed, nothing runs.
PDialog {
    id: dashboard
    title: qsTr("Dashboard")
    modal: false
    width: 760
    bodyHeight: 520
    property bool transitions: false
    property string category: ""
    property string search: ""
    property var effectItems: []
    property var transitionItems: []
    property var picked: null
    property var hovered: null
    property real playAt: 0
    readonly property var items: (transitions ? transitionItems : effectItems)
        .filter(i => (category === "" || i.category === category) && (search === "" || i.name.toLowerCase().indexOf(search) >= 0))
    readonly property var categories: Array.from(new Set((transitions ? transitionItems : effectItems).map(i => i.category))).sort()
    function shortCategory(c) { return c.substring(c.lastIndexOf("/") + 1) }
    function load() {
        effectItems = timeline.effectCatalog().filter(e => e.video && String(e.category).startsWith("Video Effects/") && timeline.canSurprise(e.type))
            .map(e => ({ type: e.type, name: e.name, category: e.category, transition: false }))
        transitionItems = timeline.transitionCatalog().filter(t => t.video && timeline.canSurprise(t.type))
            .map(t => ({ type: t.type, name: t.name, category: t.category, transition: true }))
    }
    function open() {
        load()
        picked = null
        visible = true
    }
    function animates(item) {
        return !!item && (item.transition || String(item.type).startsWith("behavior") || ["lightLeaks", "strobeLightModern", "lightSweepFx"].indexOf(item.type) >= 0)
    }
    function apply(item) {
        if (!item)
            return
        if (item.transition) {
            // Said only when it was added: no edit at the playhead adds nothing.
            if (timeline.addTransition(program.position, true, false, item.type, Ui.transitionFrames(true), false))
                Ui.toast(qsTr("%1 added at the playhead's edit.").arg(item.name))
            else
                Ui.toast(qsTr("Move the playhead to an edit point to add a transition."))
            return
        }
        const ids = timeline.selection.filter(id => timeline.clipIsVideo(id))
        if (ids.length === 0) {
            Ui.toast(qsTr("Select a video clip in the timeline first."))
            return
        }
        timeline.addEffect(ids, item.type)
        Ui.effectControlsRequested()
    }
    // One timer for the tile under the pointer, only while it shows.
    Timer {
        interval: 110
        repeat: true
        running: dashboard.visible && dashboard.animates(dashboard.hovered)
        onTriggered: dashboard.playAt = dashboard.playAt >= 1 ? 0 : Math.min(1, dashboard.playAt + 0.08)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            PButton {
                objectName: "dashboardEffects"
                text: qsTr("Effects (%1)").arg(dashboard.effectItems.length)
                checkable: true
                checked: !dashboard.transitions
                onClicked: { dashboard.transitions = false; dashboard.category = "" }
            }
            PButton {
                objectName: "dashboardTransitions"
                text: qsTr("Transitions (%1)").arg(dashboard.transitionItems.length)
                checkable: true
                checked: dashboard.transitions
                onClicked: { dashboard.transitions = true; dashboard.category = "" }
            }
            PComboBox {
                objectName: "dashboardCategory"
                Layout.preferredWidth: 180
                model: [qsTr("All")].concat(dashboard.categories.map(c => dashboard.shortCategory(c)))
                currentIndex: dashboard.category === "" ? 0 : dashboard.categories.indexOf(dashboard.category) + 1
                onActivated: (index) => dashboard.category = index === 0 ? "" : dashboard.categories[index - 1]
            }
            PTextField {
                Layout.fillWidth: true
                placeholderText: qsTr("Search")
                onTextChanged: dashboard.search = text.toLowerCase()
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Style.field
            border.color: Style.fieldBorder
            GridView {
                id: grid
                objectName: "dashboardGrid"
                WheelScroller {}
                anchors.fill: parent
                anchors.margins: 6
                clip: true
                cellWidth: Math.floor(width / Math.max(1, Math.floor(width / 176)))
                cellHeight: 124
                model: dashboard.items
                ScrollBar.vertical: PScrollBar {}
                // Arrows move the current tile, Enter applies it.
                keyNavigationEnabled: true
                currentIndex: -1
                onCurrentIndexChanged: if (currentIndex >= 0) dashboard.picked = dashboard.items[currentIndex]
                Keys.onReturnPressed: dashboard.apply(dashboard.items[currentIndex])
                Text {
                    anchors.centerIn: parent
                    visible: grid.count === 0
                    text: qsTr("No effects match")
                    color: Style.textFaint
                    font.pixelSize: Style.body
                }
                delegate: Item {
                    id: tile
                    required property var modelData
                    width: grid.cellWidth
                    height: grid.cellHeight
                    readonly property bool isHovered: dashboard.hovered === modelData
                    readonly property bool isPicked: dashboard.picked === modelData
                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: 3
                        radius: 4
                        color: tile.isPicked ? Style.selection : tileMouse.containsMouse ? Style.hover : "transparent"
                        border.color: tile.isPicked ? Style.accent : "transparent"
                        Image {
                            id: preview
                            x: (parent.width - width) / 2
                            y: 5
                            width: 160
                            height: 90
                            asynchronous: true
                            retainWhileLoading: true
                            sourceSize: Qt.size(160, 90)
                            source: "image://fxpreview/" + (tile.modelData.transition ? "t" : "e") + "/" + tile.modelData.type + "/"
                                    + (tile.isHovered && dashboard.animates(tile.modelData) ? Math.round(dashboard.playAt * 1000) : 500)
                        }
                        Text {
                            anchors.top: preview.bottom
                            anchors.topMargin: 4
                            x: 6
                            width: parent.width - 12
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            text: tile.modelData.name
                            color: Style.text
                            font.pixelSize: Style.small
                        }
                        MouseArea {
                            id: tileMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onContainsMouseChanged: {
                                if (containsMouse) {
                                    dashboard.playAt = 0
                                    dashboard.hovered = tile.modelData
                                } else if (dashboard.hovered === tile.modelData) {
                                    dashboard.hovered = null
                                }
                            }
                            onClicked: dashboard.picked = tile.modelData
                            onDoubleClicked: dashboard.apply(tile.modelData)
                        }
                    }
                }
            }
        }
    }
    footerLeft: Text {
        text: dashboard.picked ? dashboard.picked.name + " · " + dashboard.shortCategory(dashboard.picked.category)
                               : qsTr("Rest on a tile to play it; double-click to apply.")
        color: Style.textDim
        font.pixelSize: Style.small
    }
    buttons: [
        PButton {
            objectName: "dashboardApply"
            text: dashboard.picked && dashboard.picked.transition ? qsTr("Add at Playhead") : qsTr("Apply to Selected Clips")
            enabled: dashboard.picked !== null
            onClicked: dashboard.apply(dashboard.picked)
        },
        PButton { text: qsTr("Close"); primary: true; onClicked: dashboard.close() }
    ]
}
