import QtQuick
import QtQuick.Controls.Basic
Menu {
    id: menu
    property real minWidth: 180
    property real maxWidth: 440
    property bool measured: false
    function measureRows() {
        if (!measured || !opened || measuring) return
        measuring = true
        let checks = false, subs = false, any = false
        for (let i = 0; i < count; ++i) {
            const row = itemAt(i)
            if (!row || !row.visible) continue
            any = true
            if ((row.checkable && row.checked) || row.iconName) checks = true
            if (row.subMenu) subs = true
        }
        if (any) {
            hasChecks = checks
            hasSubmenus = subs
            let w = 0
            for (let i = 0; i < count; ++i) {
                const row = itemAt(i)
                if (row && row.visible) w = Math.max(w, row.implicitWidth)
            }
            widestRow = w
        }
        measuring = false
    }
    property bool measuring: false
    function rowChanged(row) {
        if (!opened || measuring) return
        if (row && row.visible && row.implicitWidth > widestRow) widestRow = row.implicitWidth
        Qt.callLater(measureRows)
    }
    onOpenedChanged: if (opened) measureRows()
    property real widestRow: 0
    property bool hasChecks: false
    property bool hasSubmenus: false
    implicitWidth: Math.max(minWidth, Math.min(maxWidth, widestRow + leftPadding + rightPadding), searchable ? 260 : 0)
    property var leaves: []
    property bool isSubmenu: false
    readonly property bool searchable: leaves.length > 20
    property string query: ""
    readonly property int searchHeight: 37
    readonly property string needle: query.trim().toLowerCase()
    readonly property var results: needle === "" ? [] : leaves.filter(l => (l.label + " " + l.path).toLowerCase().indexOf(needle) >= 0).slice(0, 200)
    property int resultIndex: 0
    onResultsChanged: resultIndex = 0
    function collectLeaves(m, path, out) {
        for (let i = 0; i < m.count; ++i) {
            const it = m.itemAt(i)
            if (!it || (path.length === 0 && it.visible === false)) continue
            if (it.subMenu) {
                if (it.subMenu.isSubmenu !== undefined) it.subMenu.isSubmenu = true
                collectLeaves(it.subMenu, path.concat([it.subMenu.title]), out)
            }
            else if (typeof it.text === "string" && it.text !== "" && it.enabled !== false && it.triggered !== undefined)
                out.push({ item: it, label: it.text.replace(/&/g, ""), path: path.join(" › ") })
        }
        return out
    }
    function runResult(index) {
        const r = results[index]
        if (!r) return
        const it = r.item
        dismiss()
        if (it.action)
            it.action.trigger()
        else {
            if (it.checkable) it.toggle()
            it.triggered()
        }
    }
    popupType: Popup.Item; closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside; leftMargin: 6; rightMargin: 6; topMargin: 6; bottomMargin: 6
    readonly property real room: Overlay.overlay ? Overlay.overlay.height - topMargin - bottomMargin : 100000
    implicitHeight: Math.min(room, (contentItem ? contentItem.implicitHeight : 0) + topPadding + bottomPadding); leftPadding: Style.menuInsetX
    rightPadding: Style.menuInsetX; topPadding: Style.menuInsetY; bottomPadding: Style.menuInsetY; overlap: Style.menuInsetX; font.family: Style.font
    font.pixelSize: Style.menuFont
    delegate: PMenuItem {}
    contentItem: ListView {
        id: rows; implicitHeight: contentHeight; model: menu.contentModel; interactive: contentHeight > height + 1; clip: true
        onInteractiveChanged: if (!interactive) contentY = originY
        onContentYChanged: if (!interactive && contentY !== originY) contentY = originY
        currentIndex: menu.currentIndex; boundsBehavior: Flickable.StopAtBounds
        onCurrentIndexChanged: if (interactive && currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
        WheelScroller { enabled: rows.interactive }
        header: menu.searchable ? searchHeader : null
        Component {
            id: searchHeader
            Item {
                width: rows.width; height: menu.searchHeight
                PTextField {
                    id: menuSearch; objectName: "menuSearch"; x: 0; y: 1; width: parent.width; height: 26; leftPadding: 27; rightPadding: text !== "" ? 26 : 9
                    font.pixelSize: Style.menuFont; color: Style.strong; placeholderText: qsTr("Search"); placeholderTextColor: Style.menuSecondary; text: menu.query
                    onTextEdited: menu.query = text
                    background: Rectangle {
                        radius: Style.menuRowRadius; color: Style.light ? Qt.rgba(0, 0, 0, 0.055) : Qt.rgba(1, 1, 1, 0.075); border.width: 1
                        border.color: menuSearch.activeFocus ? (Style.light ? Qt.rgba(0, 0, 0, 0.12) : Qt.rgba(1, 1, 1, 0.12)) : "transparent"
                    }
                    Icon { x: 9; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 12; color: Style.menuSecondary }
                    Rectangle {
                        objectName: "menuSearchClear"; visible: menuSearch.text !== ""; anchors.right: parent.right; anchors.rightMargin: 6
                        anchors.verticalCenter: parent.verticalCenter; width: 14; height: 14; radius: 7
                        color: clearMouse.containsMouse ? Style.menuSecondary : Style.menuDisabled
                        Icon { anchors.centerIn: parent; name: "close"; size: 8; color: Style.menu }
                        MouseArea {
                            id: clearMouse; anchors.fill: parent; anchors.margins: -4; hoverEnabled: true
                            onClicked: { menu.query = ""; menuSearch.forceActiveFocus() }
                        }
                    }
                    Component.onCompleted: Qt.callLater(() => { if (menu.opened) forceActiveFocus() })
                    Connections { target: menu; function onOpened() { menuSearch.forceActiveFocus() } }
                    Keys.onShortcutOverride: (event) => {
                        if ([Qt.Key_Up, Qt.Key_Down, Qt.Key_Return, Qt.Key_Enter, Qt.Key_Escape].includes(event.key)) event.accepted = true
                    }
                    Keys.onPressed: (event) => {
                        if (menu.needle === "") {
                            if (event.key === Qt.Key_Escape) { menu.dismiss(); event.accepted = true }
                            else if (event.key === Qt.Key_Down) { menu.currentIndex = 0; rows.forceActiveFocus(); event.accepted = true }
                            return
                        }
                        if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                            menu.resultIndex = Math.max(0, Math.min(menu.results.length - 1, menu.resultIndex + (event.key === Qt.Key_Down ? 1 : -1)))
                            resultList.positionViewAtIndex(menu.resultIndex, ListView.Contain)
                            event.accepted = true
                        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            menu.runResult(menu.resultIndex)
                            event.accepted = true
                        } else if (event.key === Qt.Key_Escape) {
                            menu.query = ""
                            event.accepted = true
                        }
                    }
                }
                Rectangle { x: Style.menuLabelInset; y: menu.searchHeight - 5; width: parent.width - 2 * x; height: 1; color: Style.menuSeparator }
            }
        }
        Rectangle {
            objectName: "menuResults"; parent: rows; visible: menu.needle !== ""; y: menu.searchable ? menu.searchHeight : 0; z: 20; width: rows.width
            height: Math.max(menu.results.length > 0 ? 0 : Style.menuRow, rows.height - y); color: Style.menu
            Text {
                visible: menu.results.length === 0; x: Style.menuLabelInset; height: Style.menuRow; verticalAlignment: Text.AlignVCenter; text: qsTr("No matches")
                color: Style.menuDisabled; font.pixelSize: Style.menuFont
            }
            ListView {
                id: resultList; anchors.fill: parent; clip: true; model: menu.results.length; boundsBehavior: Flickable.StopAtBounds
                delegate: Rectangle {
                    required property int index
                    readonly property var entry: menu.results[index] || ({ label: "", path: "" })
                    readonly property bool lit: index === menu.resultIndex
                    width: ListView.view.width; height: Style.menuRow; radius: Style.menuRowRadius; color: lit ? Style.accent : "transparent"
                    Text {
                        id: pathText; anchors.right: parent.right; anchors.rightMargin: Style.menuTrailInset; height: parent.height
                        width: Math.min(implicitWidth, parent.width * 0.45); verticalAlignment: Text.AlignVCenter; elide: Text.ElideLeft; textFormat: Text.PlainText
                        text: entry.path; color: lit ? Qt.rgba(1, 1, 1, 0.85) : Style.menuSecondary; font.pixelSize: Style.menuFont
                    }
                    Text {
                        x: Style.menuLabelInset; width: pathText.x - x - 12; height: parent.height; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                        textFormat: Text.PlainText; text: entry.label; color: lit ? "white" : Style.strong; font.pixelSize: Style.menuFont
                    }
                    MouseArea {
                        anchors.fill: parent; hoverEnabled: true
                        onEntered: menu.resultIndex = index
                        onClicked: menu.runResult(index)
                    }
                }
            }
        }
        Component.onCompleted: { upArrow.parent = rows; downArrow.parent = rows }
        MenuScrollArrow { id: upArrow; up: true; view: rows }
        MenuScrollArrow { id: downArrow; up: false; view: rows }
    }
    property bool counted: false
    property double openedAt: 0
    property int _countOnShow: 0
    onAboutToShow: {
        openedAt = Date.now()
        measured = true
        query = ""
        _countOnShow = count
        leaves = isSubmenu ? [] : collectLeaves(menu, [], [])
        if (!isSubmenu)
            Qt.callLater(() => {
                if (menu.visible && (menu.count !== menu._countOnShow || menu.hasSubmenus)) menu.leaves = menu.collectLeaves(menu, [], [])
            })
        if (!counted) { counted = true; Ui.openMenus += 1 }
    }
    onAboutToHide: if (counted) { counted = false; Ui.openMenus = Math.max(0, Ui.openMenus - 1) }
    Component.onDestruction: if (counted) Ui.openMenus = Math.max(0, Ui.openMenus - 1)
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Style.motion(60) } }
    background: Item {
        Rectangle {
            anchors { fill: parent; topMargin: 2; leftMargin: -4; rightMargin: -4; bottomMargin: -10 }
            radius: Style.menuRadius + 6; color: Style.light ? "#0f000000" : "#26000000"
        }
        Rectangle {
            anchors { fill: parent; topMargin: 1; leftMargin: -1; rightMargin: -1; bottomMargin: -4 }
            radius: Style.menuRadius + 2; color: Style.light ? "#1a000000" : "#40000000"
        }
        Rectangle {
            anchors { fill: parent; margins: -1 }
            radius: Style.menuRadius + 1; color: Style.menuOutline
        }
        Rectangle { anchors.fill: parent; color: Style.menu; border.color: Style.menuRim; border.width: 1; radius: Style.menuRadius }
    }
}
