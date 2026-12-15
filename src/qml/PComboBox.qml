import QtQuick
import QtQuick.Controls.Basic
ComboBox {
    id: box
    property var sections: []
    property var images: []
    readonly property bool hasImages: images.length > 0 && images.some(u => !!u)
    property bool boxed: true
    property bool searchable: count > 12
    property string query: ""
    readonly property string needle: query.trim().toLowerCase()
    function matches(i) { return needle === "" || String(textAt(i)).toLowerCase().indexOf(needle) >= 0 }
    property int searchPick: -1
    function firstMatch(from, step) {
        for (let i = from; i >= 0 && i < count; i += step)
            if (matches(i)) return i
        return -1
    }
    onNeedleChanged: searchPick = needle === "" ? -1 : firstMatch(0, 1)
    function pickSearched() {
        const i = searchPick >= 0 ? searchPick : firstMatch(0, 1)
        if (i < 0) return
        activated(i)
        if (currentIndex !== i) currentIndex = i
        popup.close()
    }
    property string tip: ""
    Accessible.name: tip !== "" ? tip : displayText
    Loader {
        active: box.tip !== "" && box.hovered
        sourceComponent: PTip {
            visible: box.hovered && !box.pressed && !box.popup.visible && (typeof prefs === "undefined" || prefs.generalTooltips); text: box.tip
        }
    }
    implicitHeight: 24; implicitWidth: 140; font.family: Style.font; font.pixelSize: Style.body; focusPolicy: Qt.TabFocus
    signal escaped()
    contentItem: editItem ? editItem : labelItem
    readonly property Item labelItem: Text {
        height: box.height; leftPadding: 8; rightPadding: 24; topPadding: 0; bottomPadding: 0; text: box.displayText; font: box.font
        color: box.enabled ? Style.text : Style.textFaint; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; renderType: Text.NativeRendering
    }
    readonly property Item editItem: editable ? editComponent.createObject(box) : null
    Component {
        id: editComponent
        TextInput {
            id: editField; height: box.height; leftPadding: 8; rightPadding: 24; topPadding: 0; bottomPadding: 0; text: box.editText; font: box.font
            color: box.enabled ? Style.text : Style.textFaint; selectionColor: Style.accent; selectedTextColor: "white"; verticalAlignment: Text.AlignVCenter
            clip: true; selectByMouse: true; persistentSelection: true; renderType: Text.NativeRendering; ContextMenu.menu: null
            ContextMenu.onRequested: (position) => Ui.openTextMenu(editField, position)
            validator: box.validator; inputMethodHints: box.inputMethodHints
            Keys.onShortcutOverride: (event) => {
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Escape) event.accepted = true
            }
            Keys.onEscapePressed: { text = box.editText; box.escaped() }
        }
    }
    indicator: Icon {
        x: box.width - width - 6; anchors.verticalCenter: parent.verticalCenter; name: "chevronDown"; size: 14
        color: box.enabled ? (box.hovered ? Style.strong : Style.text) : Style.textFaint
    }
    background: Rectangle {
        radius: 4; color: box.down ? Style.pressed : box.hovered ? Style.hover : box.boxed ? Style.gray(0.115) : "transparent"
        border.width: box.hovered || box.boxed || box.visualFocus ? 1 : 0
        border.color: box.visualFocus ? Style.focus : box.hovered ? Style.gray(0.50) : Style.gray(0.38); opacity: box.enabled ? 1 : 0.5
    }
    readonly property int rowHeight: Style.menuRow
    delegate: ItemDelegate {
        id: option
        required property int index
        required property var modelData
        readonly property bool shown: box.matches(index)
        readonly property bool divided: box.sections.indexOf(index) >= 0 && box.needle === ""
        readonly property bool current: box.currentIndex === index
        width: ListView.view ? ListView.view.width : box.width; visible: shown; height: shown ? box.rowHeight + (divided ? 11 : 0) : 0
        highlighted: box.needle !== "" ? (box.searchPick === index || hovered) : box.highlightedIndex === index; hoverEnabled: true; padding: 0
        contentItem: Item {
            Rectangle { visible: option.divided; y: 5; x: Style.menuLabelInset; width: parent.width - 2 * Style.menuLabelInset; height: 1; color: Style.menuSeparator }
            Icon {
                x: 9; y: (option.divided ? 11 : 0) + (box.rowHeight - height) / 2; name: "check"; size: 12; color: option.highlighted ? "white" : Style.strong
                visible: option.current
            }
            Image {
                visible: box.hasImages && status === Image.Ready; x: 26; y: (option.divided ? 11 : 0) + (box.rowHeight - height) / 2; width: 40
                height: Math.min(22, box.rowHeight - 2); fillMode: Image.PreserveAspectFit; asynchronous: true
                source: box.hasImages ? (box.images[option.index] || "") : ""
            }
            Text {
                x: box.hasImages ? 72 : 28; y: option.divided ? 11 : 0; width: parent.width - x - Style.menuLabelInset; height: box.rowHeight
                verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                text: box.textRole ? (Array.isArray(box.model) ? option.modelData[box.textRole] : option.model[box.textRole]) : option.modelData
                color: option.highlighted ? "white" : Style.strong; font.family: box.font.family; font.pixelSize: Style.menuFont; renderType: Text.NativeRendering
            }
        }
        background: Rectangle {
            y: option.divided ? 11 : 0; width: parent.width; height: box.rowHeight; radius: Style.menuRowRadius
            color: option.highlighted ? Style.accent : "transparent"
        }
    }
    property Item focusBefore: null
    Keys.onShortcutOverride: (event) => {
        if (box.popup.visible && [Qt.Key_Up, Qt.Key_Down, Qt.Key_PageUp, Qt.Key_PageDown, Qt.Key_Home, Qt.Key_End,
                                  Qt.Key_Return, Qt.Key_Enter, Qt.Key_Escape, Qt.Key_Space].includes(event.key))
            event.accepted = true
    }
    popup: Popup {
        popupType: Popup.Item; closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onAboutToShow: {
            box.focusBefore = box.activeFocus ? null : box.Window.activeFocusItem
            box.forceActiveFocus()
            box.query = ""
        }
        onOpened: if (box.searchable) Qt.callLater(() => { const f = listLoader.item ? listLoader.item.searchField : null; if (f) f.forceActiveFocus() })
        onClosed: {
            const back = box.focusBefore
            box.focusBefore = null
            if (back && box.activeFocus) back.forceActiveFocus()
        }
        y: box.height + 2; width: Math.max(box.width, 160); leftPadding: Style.menuInsetX; rightPadding: Style.menuInsetX; topPadding: Style.menuInsetY
        bottomPadding: Style.menuInsetY; leftMargin: 6; rightMargin: 6; topMargin: 6; bottomMargin: 6
        implicitHeight: Math.min((listLoader.item ? listLoader.item.contentHeight + listLoader.item.searchHeight : 0) + topPadding + bottomPadding, 520,
                                 Overlay.overlay ? Overlay.overlay.height - 12 : 520)
        enter: null; exit: null
        contentItem: Loader {
            id: listLoader; active: shown || box.popup.visible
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
                    id: search; objectName: "comboSearch"; visible: box.searchable; x: 2; width: parent.width - 4; height: 26; placeholderText: qsTr("Search")
                    text: box.query
                    onTextEdited: box.query = text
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
                id: list; y: listRoot.searchHeight; width: parent.width; height: parent.height - listRoot.searchHeight; clip: true; reuseItems: true
                cacheBuffer: 400; interactive: contentHeight > height + 1
                onInteractiveChanged: if (!interactive) contentY = originY
                onContentYChanged: if (!interactive && contentY !== originY) contentY = originY
                model: listLoader.shown ? box.delegateModel : null; boundsBehavior: Flickable.StopAtBounds; highlightFollowsCurrentItem: false
                onCountChanged: if (count > 0 && box.currentIndex >= 0) positionViewAtIndex(box.currentIndex, ListView.Contain)
                WheelScroller { enabled: list.interactive }
                ScrollBar.vertical: PScrollBar {}
            }
            }
        }
        background: Item {
            Rectangle {
                anchors { fill: parent; topMargin: 2; leftMargin: -4; rightMargin: -4; bottomMargin: -10 }
                radius: Style.menuRadius + 6; color: Style.light ? "#0f000000" : "#26000000"
            }
            Rectangle {
                anchors { fill: parent; margins: -1 }
                radius: Style.menuRadius + 1; color: Style.menuOutline
            }
            Rectangle { anchors.fill: parent; color: Style.menu; border.color: Style.menuRim; radius: Style.menuRadius }
        }
    }
}
