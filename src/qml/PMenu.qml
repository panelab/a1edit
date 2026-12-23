import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtQuick.Window

// A menu drawn as macOS draws its own: an opaque rounded sheet with a
// hairline rim and a soft shadow, rows inset with a rounded blue highlight,
// a check column at the left, shortcut glyphs right-aligned in grey.
// On the template itself: every part the style's Menu sets is set here.
T.Menu {
    id: menu
    // As wide as its longest row (label, shortcut, submenu arrow), within
    // reason: a one-row menu stays a small sheet, a long label doesn't run
    // off the screen.
    property real minWidth: 180
    property real maxWidth: 440
    // Measured from the first opening on: while the menu is being built,
    // each new row would measure every row again, in menus never opened.
    property bool measured: false
    // The widest row, and whether any row needs the check column or the
    // submenu arrow's: each row lays out to them, so one menu's labels and
    // arrows line up. As macOS does, the check column is there only while a
    // row shows a check (or an icon), not for a checkable row that's off.
    // One pass over the rows once the menu has opened (still before its
    // first frame: it has no enter transition), and again (once per event
    // loop turn) when a row changes while it's open. Kept while the menu is
    // closed, when every row reads as hidden: dropping to nothing there
    // shrank the closed menu and laid out every row again on each close and
    // each opening. Columns first, then widths: a binding over every row's
    // width re-ran the whole pass for each row the new columns relaid
    // (O(n^2), 60 passes on the clip menu's first opening).
    function measureRows() {
        if (!measured || !opened || measuring)
            return
        measuring = true
        measureHeight()
        let checks = false, subs = false, any = false
        for (let i = 0; i < count; ++i) {
            const row = itemAt(i)
            if (!row || !row.visible)
                continue
            any = true
            if ((row.checkable && row.checked) || row.iconName)
                checks = true
            if (row.subMenu)
                subs = true
        }
        if (any) {
            hasChecks = checks
            hasSubmenus = subs
            let w = 0
            for (let i = 0; i < count; ++i) {
                const row = itemAt(i)
                if (row && row.visible)
                    w = Math.max(w, row.implicitWidth)
            }
            widestRow = w
        }
        measuring = false
    }
    property bool measuring: false
    // A row's width, check or visibility changed while open (PMenuItem
    // calls this): a wider row widens the menu at once, the full pass
    // (narrower rows, the columns) follows once for all of them.
    function rowChanged(row) {
        if (!opened || measuring)
            return
        if (row && row.visible && row.implicitWidth > widestRow)
            widestRow = row.implicitWidth
        Qt.callLater(measureRows)
    }
    // Opens at its top, the search showing: the view kept where it was
    // when last closed, and the search header is made at the first opening
    // (above a view still at the first row).
    onOpenedChanged: if (opened) { rows.contentY = rows.originY; measureRows() }
    property real widestRow: 0
    property bool hasChecks: false
    property bool hasSubmenus: false
    implicitWidth: Math.max(minWidth, Math.min(maxWidth, widestRow + leftPadding + rightPadding), searchable ? 260 : 0)
    // A long menu (an effect slot's, with its submenus) opens with a search
    // field that has the keyboard: typing lists the commands from the menu
    // and its submenus that match, with where each lives; Up and Down move,
    // Enter runs one, Escape clears then closes.
    property var leaves: []
    property bool isSubmenu: false // set by the menu it opens from
    readonly property bool searchable: leaves.length > 20
    property string query: ""
    // The search field and the gap below it, the hairline in that gap.
    readonly property int searchHeight: 37
    readonly property string needle: query.trim().toLowerCase()
    readonly property var results: needle === "" ? [] : leaves.filter(l => (l.label + " " + l.path).toLowerCase().indexOf(needle) >= 0).slice(0, 200)
    property int resultIndex: 0
    onResultsChanged: resultIndex = 0
    function collectLeaves(m, path, out) {
        for (let i = 0; i < m.count; ++i) {
            const it = m.itemAt(i)
            // A closed submenu's rows all read as hidden; only this menu's
            // own visibility says anything.
            if (!it || (path.length === 0 && it.visible === false))
                continue
            if (it.subMenu) {
                if (it.subMenu.isSubmenu !== undefined)
                    it.subMenu.isSubmenu = true
                collectLeaves(it.subMenu, path.concat([it.subMenu.title]), out)
            }
            else if (typeof it.text === "string" && it.text !== "" && it.enabled !== false && it.triggered !== undefined)
                out.push({ item: it, label: it.text.replace(/&/g, ""), path: path.join(" › ") })
        }
        return out
    }
    function runResult(index) {
        const r = results[index]
        if (!r)
            return
        const it = r.item
        dismiss()
        if (it.action)
            it.action.trigger()
        else {
            if (it.checkable)
                it.toggle()
            it.triggered()
        }
    }
    // Never taller than the window, kept a few points inside it: a menu
    // longer than that (the timeline clip menu at 1389 px) used to be
    // shoved into the window's top-left corner with its last rows cut
    // off. Now it opens at the pointer, as tall as there's room for, and
    // scrolls, with macOS's arrows at the cut edges.
    // Keep popups inside the QQuickWindow scene graph with PressOutside close
    // policy so X11/Wayland keep exact styling/placement and releasing the
    // opening right-click never dismisses the menu (#92).
    popupType: Popup.Item
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    leftMargin: 6
    rightMargin: 6
    topMargin: 6
    bottomMargin: 6
    readonly property real room: Overlay.overlay ? Overlay.overlay.height - topMargin - bottomMargin : 100000
    // The window, for the rows' icons (Icon.hostWindow): read once here from
    // the overlay, which never leaves it. Icons asking the Window attached
    // property each watched the window, and every close and opening (the
    // menu leaves the window and comes back) disconnected and reconnected
    // three watchers a row: a third of a menu's open and close.
    readonly property var hostWindow: Overlay.overlay ? Overlay.overlay.Window.window : null
    // The rows' full extent, summed from the rows themselves before the
    // menu is placed (a hidden row keeps its place in the list). Following
    // the list's contentHeight looped: it is an estimate until every row
    // is laid out, and the rows laid out depend on the height.
    property real rowsHeight: 0
    function measureHeight() {
        let h = 0
        for (let i = 0; i < count; ++i) {
            const row = itemAt(i)
            if (row)
                h += row.height
        }
        rowsHeight = h
    }
    onCountChanged: if (visible) Qt.callLater(measureHeight)
    implicitHeight: Math.min(room, rowsHeight + (searchable ? searchHeight : 0) + topPadding + bottomPadding)
    // Concentric corners: the sheet's radius is the rows' plus the side
    // inset; a little more above and below so the first and last rows'
    // highlight clears the curve, as native menus sit.
    leftPadding: Style.menuInsetX
    rightPadding: Style.menuInsetX
    topPadding: Style.menuInsetY
    bottomPadding: Style.menuInsetY
    // Submenus open flush against the parent's edge, their first row level
    // with the row that opened them.
    overlap: Style.menuInsetX
    font.family: Style.font
    font.pixelSize: Style.menuFont
    delegate: PMenuItem {}
    contentItem: ListView {
        id: rows
        implicitHeight: menu.rowsHeight + (menu.searchable ? menu.searchHeight : 0)
        model: menu.contentModel
        // Scrolls only when its rows don't fit by more than rounding: a
        // trackpad swipe over a menu that fits (rows a fraction of a pixel
        // taller than the sheet on a real screen) nudged its rows up into
        // the top padding, the first highlight touching the rim.
        interactive: contentHeight > height + 1
        clip: true
        onInteractiveChanged: if (!interactive) contentY = originY
        onContentYChanged: if (!interactive && contentY !== originY) contentY = originY
        currentIndex: menu.currentIndex
        boundsBehavior: Flickable.StopAtBounds
        // Arrow keys onto a row past the cut bring it into view.
        onCurrentIndexChanged: if (interactive && currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
        // The wheel, the scroll arrows, the search results and the sheet
        // are made at the first opening: the window holds about 180 menus
        // that mostly never open, and these were most of each one's start.
        Loader {
            active: menu.measured
            // In an Item: the handler moves itself onto the list, which
            // then owns it (as the Loader's own item it was deleted twice).
            sourceComponent: Item { WheelScroller { enabled: rows.interactive } }
        }
        header: menu.searchable ? searchHeader : null
        Component {
            id: searchHeader
            // As a macOS menu's search: a soft filled field with the menu's
            // own corner, a magnifier inside it, a clear button once
            // something is typed, and a hairline between it and the rows.
            Item {
                width: rows.width
                height: menu.searchHeight
                PTextField {
                    id: menuSearch
                    objectName: "menuSearch"
                    x: 0
                    y: 1
                    width: parent.width
                    height: 26
                    leftPadding: 27
                    rightPadding: text !== "" ? 26 : 9
                    font.pixelSize: Style.menuFont
                    color: Style.strong
                    placeholderText: qsTr("Search")
                    placeholderTextColor: Style.menuSecondary
                    text: menu.query
                    onTextEdited: menu.query = text
                    background: Rectangle {
                        radius: Style.menuRowRadius
                        color: Style.light ? Qt.rgba(0, 0, 0, 0.055) : Qt.rgba(1, 1, 1, 0.075)
                        border.width: 1
                        border.color: menuSearch.activeFocus ? (Style.light ? Qt.rgba(0, 0, 0, 0.12) : Qt.rgba(1, 1, 1, 0.12)) : "transparent"
                    }
                    Icon {
                        hostWindow: menu.hostWindow
                        x: 9
                        anchors.verticalCenter: parent.verticalCenter
                        name: "search"
                        size: 12
                        color: Style.menuSecondary
                    }
                    // Clears the search, the field keeps the keyboard.
                    Rectangle {
                        objectName: "menuSearchClear"
                        visible: menuSearch.text !== ""
                        anchors.right: parent.right
                        anchors.rightMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        width: 14
                        height: 14
                        radius: 7
                        color: clearMouse.containsMouse ? Style.menuSecondary : Style.menuDisabled
                        Icon {
                            hostWindow: menu.hostWindow
                            anchors.centerIn: parent
                            name: "close"
                            size: 8
                            color: Style.menu
                        }
                        MouseArea {
                            id: clearMouse
                            anchors.fill: parent
                            anchors.margins: -4
                            hoverEnabled: true
                            onClicked: { menu.query = ""; menuSearch.forceActiveFocus() }
                        }
                    }
                    Component.onCompleted: Qt.callLater(() => { if (menu.opened) forceActiveFocus() })
                    Connections { target: menu; function onOpened() { menuSearch.forceActiveFocus() } }
                    Keys.onShortcutOverride: (event) => {
                        if ([Qt.Key_Up, Qt.Key_Down, Qt.Key_Return, Qt.Key_Enter, Qt.Key_Escape].includes(event.key))
                            event.accepted = true
                    }
                    Keys.onPressed: (event) => {
                        if (menu.needle === "") {
                            // Nothing typed: the menu's own keys (arrows into its rows, Escape closes).
                            if (event.key === Qt.Key_Escape) { menu.dismiss(); event.accepted = true }
                            else if (event.key === Qt.Key_Down) { menu.currentIndex = 0; rows.forceActiveFocus(); event.accepted = true }
                            return
                        }
                        if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                            menu.resultIndex = Math.max(0, Math.min(menu.results.length - 1, menu.resultIndex + (event.key === Qt.Key_Down ? 1 : -1)))
                            if (resultsLoader.item)
                                resultsLoader.item.list.positionViewAtIndex(menu.resultIndex, ListView.Contain)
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
                Rectangle {
                    x: Style.menuLabelInset
                    y: menu.searchHeight - 5
                    width: parent.width - 2 * x
                    height: 1
                    color: Style.menuSeparator
                }
            }
        }
        // The matches, over the rows while something is typed.
        Loader {
            id: resultsLoader
            parent: rows
            active: menu.measured && menu.searchable
            z: 20
            sourceComponent: resultsComponent
        }
        Component {
            id: resultsComponent
            Rectangle {
                objectName: "menuResults"
                readonly property alias list: resultList
                visible: menu.needle !== ""
                y: menu.searchable ? menu.searchHeight : 0
                z: 20
                width: rows.width
                height: Math.max(menu.results.length > 0 ? 0 : Style.menuRow, rows.height - y)
                color: Style.menu
                Text {
                    visible: menu.results.length === 0
                    x: Style.menuLabelInset
                    height: Style.menuRow
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("No matches")
                    color: Style.menuDisabled
                    font.pixelSize: Style.menuFont
                }
                ListView {
                    id: resultList
                    anchors.fill: parent
                    clip: true
                    model: menu.results.length
                    boundsBehavior: Flickable.StopAtBounds
                    delegate: Rectangle {
                        required property int index
                        readonly property var entry: menu.results[index] || ({ label: "", path: "" })
                        readonly property bool lit: index === menu.resultIndex
                        width: ListView.view.width
                        height: Style.menuRow
                        radius: Style.menuRowRadius
                        color: lit ? Style.accent : "transparent"
                        // The command, and the submenu it lives in, dim at the right
                        // (where a shortcut sits).
                        Text {
                            id: pathText
                            anchors.right: parent.right
                            anchors.rightMargin: Style.menuTrailInset
                            height: parent.height
                            width: Math.min(implicitWidth, parent.width * 0.45)
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideLeft
                            textFormat: Text.PlainText
                            text: entry.path
                            color: lit ? Qt.alpha(Style.accentText, 0.85) : Style.menuSecondary
                            font.pixelSize: Style.menuFont
                        }
                        Text {
                            x: Style.menuLabelInset
                            width: pathText.x - x - 12
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: entry.label
                            color: lit ? Style.accentText : Style.strong
                            font.pixelSize: Style.menuFont
                        }
                        MouseArea {
                            anchors.fill: parent
                            hoverEnabled: true
                            onEntered: menu.resultIndex = index
                            onClicked: menu.runResult(index)
                        }
                    }
                }
            }
        }
        // On the view itself (not its scrolling content) so they stay put
        // over the cut edges.
        Loader {
            parent: rows
            active: menu.measured
            z: 10
            sourceComponent: Item {
                MenuScrollArrow { up: true; view: rows; hostWindow: menu.hostWindow }
                MenuScrollArrow { up: false; view: rows; hostWindow: menu.hostWindow }
            }
        }
    }
    // While it is open the menu has the keyboard: Escape closes it rather
    // than reaching the app's Escape (deselect), arrows move in it.
    property bool counted: false
    property double openedAt: 0
    property int _countOnShow: 0
    onAboutToShow: {
        openedAt = Date.now()
        measured = true
        query = ""
        _countOnShow = count
        measureHeight()
        // Submenus have no search of their own: the top menu's covers them.
        leaves = isSubmenu ? [] : collectLeaves(menu, [], [])
        // Only re-walk if other onAboutToShow handlers add rows/submenus dynamically.
        if (!isSubmenu)
            Qt.callLater(() => {
                if (menu.visible && (menu.count !== menu._countOnShow || menu.hasSubmenus))
                    menu.leaves = menu.collectLeaves(menu, [], [])
            })
        if (!counted) { counted = true; Ui.openMenus += 1 }
    }
    onAboutToHide: if (counted) { counted = false; Ui.openMenus = Math.max(0, Ui.openMenus - 1) }
    Component.onDestruction: if (counted) Ui.openMenus = Math.max(0, Ui.openMenus - 1)
    // Opens at once, as a native menu does; only the close fades.
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Style.motion(60) } }
    background: Loader {
        active: menu.measured
        sourceComponent: Item {
            // A soft shadow, two layers wide, so a submenu reads as a layer
            // above its parent; plain rectangles, no blur pass per opening.
            Rectangle {
                anchors { fill: parent; topMargin: 2; leftMargin: -4; rightMargin: -4; bottomMargin: -10 }
                radius: Style.menuRadius + 6
                color: Style.light ? "#0f000000" : "#26000000"
            }
            Rectangle {
                anchors { fill: parent; topMargin: 1; leftMargin: -1; rightMargin: -1; bottomMargin: -4 }
                radius: Style.menuRadius + 2
                color: Style.light ? "#1a000000" : "#40000000"
            }
            // Dark outline, then the sheet with its light rim just inside.
            Rectangle {
                anchors { fill: parent; margins: -1 }
                radius: Style.menuRadius + 1
                color: Style.menuOutline
            }
            Rectangle {
                anchors.fill: parent
                color: Style.menu
                border.color: Style.menuRim
                border.width: 1
                radius: Style.menuRadius
            }
        }
    }
}
