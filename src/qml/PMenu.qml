import QtQuick
import QtQuick.Controls.Basic

// A menu drawn as macOS draws its own: an opaque rounded sheet with a
// hairline rim and a soft shadow, rows inset with a rounded blue highlight,
// a check column at the left, shortcut glyphs right-aligned in grey.
Menu {
    id: menu
    // As wide as its longest row (label, shortcut, submenu arrow), within
    // reason: a one-row menu stays a small sheet, a long label doesn't run
    // off the screen.
    property real minWidth: 180
    property real maxWidth: 440
    // Measured from the first opening on: while the menu is being built,
    // each new row would measure every row again, in menus never opened.
    property bool measured: false
    readonly property real widestRow: {
        if (!measured)
            return 0
        let w = 0
        for (let i = 0; i < count; ++i) {
            const row = itemAt(i)
            if (row && row.visible)
                w = Math.max(w, row.implicitWidth)
        }
        return w
    }
    // Whether any row needs the check column or the submenu arrow's: each
    // row lays out to them, so one menu's labels and arrows line up. As
    // macOS does, the check column is there only while a row shows a check
    // (or an icon), not for a checkable row that's off.
    readonly property bool hasChecks: {
        if (!measured)
            return false
        for (let i = 0; i < count; ++i) {
            const row = itemAt(i)
            if (row && row.visible && ((row.checkable && row.checked) || row.iconName))
                return true
        }
        return false
    }
    readonly property bool hasSubmenus: {
        if (!measured)
            return false
        for (let i = 0; i < count; ++i) {
            const row = itemAt(i)
            if (row && row.visible && row.subMenu)
                return true
        }
        return false
    }
    implicitWidth: Math.max(minWidth, Math.min(maxWidth, widestRow + leftPadding + rightPadding))
    // Never taller than the window, kept a few points inside it: a menu
    // longer than that (the timeline clip menu at 1389 px) used to be
    // shoved into the window's top-left corner with its last rows cut
    // off. Now it opens at the pointer, as tall as there's room for, and
    // scrolls, with macOS's arrows at the cut edges.
    topMargin: 6
    bottomMargin: 6
    readonly property real room: Overlay.overlay ? Overlay.overlay.height - topMargin - bottomMargin : 100000
    implicitHeight: Math.min(room, (contentItem ? contentItem.implicitHeight : 0) + topPadding + bottomPadding)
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
        implicitHeight: contentHeight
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
        WheelScroller { enabled: rows.interactive }
        // Moved onto the view itself (not its scrolling content) so they
        // stay put over the cut edges.
        Component.onCompleted: { upArrow.parent = rows; downArrow.parent = rows }
        MenuScrollArrow { id: upArrow; up: true; view: rows }
        MenuScrollArrow { id: downArrow; up: false; view: rows }
    }
    // While it is open the menu has the keyboard: Escape closes it rather
    // than reaching the app's Escape (deselect), arrows move in it.
    property bool counted: false
    onAboutToShow: {
        measured = true
        if (!counted) { counted = true; Ui.openMenus += 1 }
    }
    onAboutToHide: if (counted) { counted = false; Ui.openMenus = Math.max(0, Ui.openMenus - 1) }
    Component.onDestruction: if (counted) Ui.openMenus = Math.max(0, Ui.openMenus - 1)
    // Opens at once, as a native menu does; only the close fades.
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 60 } }
    background: Item {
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
