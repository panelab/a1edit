import QtQuick
import QtQuick.Controls.Basic

// Premiere's dropdown: a rounded, outlined box with a large chevron, the
// list grouped with dividers (`sections` holds the indexes that start a new
// group) and a check beside the current entry. `boxed: false` drops the
// outline until hover, for dropdowns sitting inside dense rows.
ComboBox {
    id: box
    property var sections: []
    // Optional picture per row (file URLs; "" for none), shown before the
    // text in the open list: style thumbnails. Bind it to the popup being
    // open so nothing is drawn for a closed box.
    property var images: []
    readonly property bool hasImages: images.length > 0 && images.some(u => !!u)
    property bool boxed: true
    // A long list (fonts, presets, devices) opens with a search field that
    // has the keyboard: typing narrows the entries, Up and Down move among
    // those left, Enter picks, Escape clears then closes.
    property bool searchable: count > 12
    property string query: ""
    readonly property string needle: query.trim().toLowerCase()
    function matches(i) { return needle === "" || String(textAt(i)).toLowerCase().indexOf(needle) >= 0 }
    property int searchPick: -1 // the entry Enter picks while searching
    function firstMatch(from, step) {
        for (let i = from; i >= 0 && i < count; i += step)
            if (matches(i))
                return i
        return -1
    }
    onNeedleChanged: searchPick = needle === "" ? -1 : firstMatch(0, 1)
    function pickSearched() {
        const i = searchPick >= 0 ? searchPick : firstMatch(0, 1)
        if (i < 0)
            return
        // Activated first: a box whose currentIndex is bound to its value
        // usually follows on its own, and then isn't assigned (assigning
        // broke that binding, so the box later showed a stale choice).
        activated(i)
        if (currentIndex !== i)
            currentIndex = i
        popup.close()
    }
    // A tooltip on hover, as Premiere names its dropdowns ("Select Zoom
    // Level"); made only once one is wanted.
    property string tip: ""
    Accessible.name: tip !== "" ? tip : displayText
    Loader {
        active: box.tip !== "" && box.hovered
        sourceComponent: PTip {
            visible: box.hovered && !box.pressed && !box.popup.visible && (typeof prefs === "undefined" || prefs.generalTooltips)
            text: box.tip
        }
    }
    implicitHeight: 24
    implicitWidth: 140
    font.family: Style.font
    font.pixelSize: Style.body
    focusPolicy: Qt.TabFocus
    // Escape in an editable box: its text goes back, and whoever owns the
    // box can hand the keyboard back to its panel.
    signal escaped()
    // Elided text normally; a TextInput when `editable` (Enter commits
    // through onAccepted, the list stays a click on the chevron away).
    contentItem: editItem ? editItem : labelItem
    readonly property Item labelItem: Text {
        height: box.height
        leftPadding: 8
        rightPadding: 24
        topPadding: 0
        bottomPadding: 0
        text: box.displayText
        font: box.font
        color: box.enabled ? Style.text : Style.textFaint
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        renderType: Text.NativeRendering
    }
    // The text input is made only for an editable box: most never are.
    readonly property Item editItem: editable ? editComponent.createObject(box) : null
    Component {
        id: editComponent
        TextInput {
            id: editField
            height: box.height
            leftPadding: 8
            rightPadding: 24
            topPadding: 0
            bottomPadding: 0
            text: box.editText
            font: box.font
            color: box.enabled ? Style.text : Style.textFaint
            selectionColor: Style.accent
            selectedTextColor: Style.accentText
            verticalAlignment: Text.AlignVCenter
            clip: true
            selectByMouse: true
            persistentSelection: true
            renderType: Text.NativeRendering
            ContextMenu.menu: null
            ContextMenu.onRequested: (position) => Ui.openTextMenu(editField, position)
            validator: box.validator
            inputMethodHints: box.inputMethodHints
            // Typing in the box, Enter commits and Escape leaves it: ahead
            // of the app-wide Return (Render) and Escape (Deselect).
            Keys.onShortcutOverride: (event) => {
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Escape)
                    event.accepted = true
            }
            Keys.onEscapePressed: { text = box.editText; box.escaped() }
        }
    }
    indicator: Icon {
        x: box.width - width - 6
        anchors.verticalCenter: parent.verticalCenter
        name: "chevronDown"
        size: 14
        color: box.enabled ? (box.hovered ? Style.strong : Style.text) : Style.textFaint
    }
    background: Rectangle {
        radius: 4
        color: box.down ? Style.pressed : box.hovered ? Style.hover : box.boxed ? Style.gray(0.115) : "transparent"
        border.width: box.hovered || box.boxed || box.visualFocus ? 1 : 0
        border.color: box.visualFocus ? Style.focus : box.hovered ? Style.gray(0.50) : Style.gray(0.38)
        opacity: box.enabled ? 1 : 0.5
    }
    // The same rows as PMenu: lit blue under the pointer, the current
    // entry marked by a check. Rows never move: the list is
    // exactly as tall as its rows, so it only scrolls when it can't fit.
    readonly property int rowHeight: Style.menuRow
    delegate: ItemDelegate {
        id: option
        required property int index
        required property var modelData
        readonly property bool shown: box.matches(index)
        readonly property bool divided: box.sections.indexOf(index) >= 0 && box.needle === ""
        readonly property bool current: box.currentIndex === index
        width: ListView.view ? ListView.view.width : box.width
        visible: shown
        height: shown ? box.rowHeight + (divided ? 11 : 0) : 0
        highlighted: box.needle !== "" ? (box.searchPick === index || hovered) : box.highlightedIndex === index
        hoverEnabled: true
        padding: 0
        contentItem: Item {
            // A divider as the menus draw theirs: 5 pt clear above and below,
            // inset to the labels.
            Rectangle { visible: option.divided; y: 5; x: Style.menuLabelInset; width: parent.width - 2 * Style.menuLabelInset; height: 1; color: Style.menuSeparator }
            Icon {
                x: 9
                y: (option.divided ? 11 : 0) + (box.rowHeight - height) / 2
                name: "check"
                size: 12
                color: option.highlighted ? Style.accentText : Style.strong
                visible: option.current
            }
            Image {
                visible: box.hasImages && status === Image.Ready
                x: 26
                y: (option.divided ? 11 : 0) + (box.rowHeight - height) / 2
                width: 40
                height: Math.min(22, box.rowHeight - 2)
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                source: box.hasImages ? (box.images[option.index] || "") : ""
            }
            Text {
                x: box.hasImages ? 72 : 28
                y: option.divided ? 11 : 0
                width: parent.width - x - Style.menuLabelInset
                height: box.rowHeight
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                text: box.textRole ? (Array.isArray(box.model) ? option.modelData[box.textRole] : option.model[box.textRole]) : option.modelData
                color: option.highlighted ? Style.accentText : Style.strong
                font.family: box.font.family
                font.pixelSize: Style.menuFont
                renderType: Text.NativeRendering
            }
        }
        background: Rectangle {
            y: option.divided ? 11 : 0
            width: parent.width
            height: box.rowHeight
            radius: Style.menuRowRadius
            color: option.highlighted ? Style.accent : "transparent"
        }
    }
    // An open list has the keyboard (arrows, Page keys, Enter, Escape),
    // claimed before the app's shortcuts: a click doesn't focus the box
    // (Tab does), so its arrows used to move the playhead instead. The
    // focus goes back where it was when the list closes.
    property Item focusBefore: null
    Keys.onShortcutOverride: (event) => {
        if (box.popup.visible && [Qt.Key_Up, Qt.Key_Down, Qt.Key_PageUp, Qt.Key_PageDown, Qt.Key_Home, Qt.Key_End,
                                  Qt.Key_Return, Qt.Key_Enter, Qt.Key_Escape, Qt.Key_Space].includes(event.key))
            event.accepted = true
    }
    popup: Popup {
        popupType: Popup.Item
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onAboutToShow: {
            box.focusBefore = box.activeFocus ? null : box.Window.activeFocusItem
            box.forceActiveFocus()
            box.query = ""
        }
        onOpened: if (box.searchable) Qt.callLater(() => { const f = listLoader.item ? listLoader.item.searchField : null; if (f) f.forceActiveFocus() })
        onClosed: {
            const back = box.focusBefore
            box.focusBefore = null
            if (back && box.activeFocus)
                back.forceActiveFocus()
        }
        y: box.height + 2
        width: Math.max(box.width, 160)
        leftPadding: Style.menuInsetX
        rightPadding: Style.menuInsetX
        topPadding: Style.menuInsetY
        bottomPadding: Style.menuInsetY
        // Kept inside the window (it flips above the box when there's no
        // room below); a list longer than that scrolls.
        leftMargin: 6
        rightMargin: 6
        topMargin: 6
        bottomMargin: 6
        implicitHeight: Math.min((listLoader.item ? listLoader.item.contentHeight + listLoader.item.searchHeight : 0) + topPadding + bottomPadding, 520,
                                 Overlay.overlay ? Overlay.overlay.height - 12 : 520)
        // Opens straight away, the list built once per opening.
        enter: null
        exit: null
        // The list view is made the first time the box opens.
        contentItem: Loader {
            id: listLoader
            active: shown || box.popup.visible
            property bool shown: false
            onLoaded: shown = true
            sourceComponent: listComponent
        }
        Component {
            id: listComponent
            Item {
                id: listRoot
                readonly property real contentHeight: list.contentHeight
                readonly property real searchHeight: box.searchable ? 32 : 0
                readonly property Item searchField: box.searchable ? search : null
                PTextField {
                    id: search
                    objectName: "comboSearch"
                    visible: box.searchable
                    x: 2
                    width: parent.width - 4
                    height: 26
                    placeholderText: qsTr("Search")
                    text: box.query
                    onTextEdited: box.query = text
                    // Ahead of the app's shortcuts, as the list's own keys are.
                    Keys.onShortcutOverride: (event) => {
                        if ([Qt.Key_Up, Qt.Key_Down, Qt.Key_Return, Qt.Key_Enter, Qt.Key_Escape, Qt.Key_PageUp, Qt.Key_PageDown].includes(event.key))
                            event.accepted = true
                    }
                    Keys.onPressed: (event) => {
                        if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                            const step = event.key === Qt.Key_Down ? 1 : -1
                            const from = box.searchPick >= 0 ? box.searchPick + step : (step > 0 ? 0 : box.count - 1)
                            const next = box.firstMatch(from, step)
                            if (next >= 0) {
                                box.searchPick = next
                                list.positionViewAtIndex(next, ListView.Contain)
                            }
                            event.accepted = true
                        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            box.pickSearched()
                            event.accepted = true
                        } else if (event.key === Qt.Key_Escape) {
                            if (box.query !== "")
                                box.query = ""
                            else
                                box.popup.close()
                            event.accepted = true
                        }
                    }
                }
            ListView {
                id: list
                y: listRoot.searchHeight
                width: parent.width
                height: parent.height - listRoot.searchHeight
                // Same as PMenu: a list that fits never shifts under a swipe.
                clip: true
                reuseItems: true
                cacheBuffer: 400
                interactive: contentHeight > height + 1
                onInteractiveChanged: if (!interactive) contentY = originY
                onContentYChanged: if (!interactive && contentY !== originY) contentY = originY
                model: listLoader.shown ? box.delegateModel : null
                boundsBehavior: Flickable.StopAtBounds
                highlightFollowsCurrentItem: false
                // A long list opens with the current entry in view.
                onCountChanged: if (count > 0 && box.currentIndex >= 0) positionViewAtIndex(box.currentIndex, ListView.Contain)
                WheelScroller { enabled: list.interactive }
                ScrollBar.vertical: PScrollBar {}
            }
            }
        }
        // As PMenu's sheet: concentric with the rows (5 plus the padding).
        background: Item {
            Rectangle {
                anchors { fill: parent; topMargin: 2; leftMargin: -4; rightMargin: -4; bottomMargin: -10 }
                radius: Style.menuRadius + 6
                color: Style.light ? "#0f000000" : "#26000000"
            }
            Rectangle {
                anchors { fill: parent; margins: -1 }
                radius: Style.menuRadius + 1
                color: Style.menuOutline
            }
            Rectangle {
                anchors.fill: parent
                color: Style.menu
                border.color: Style.menuRim
                radius: Style.menuRadius
            }
        }
    }
}
