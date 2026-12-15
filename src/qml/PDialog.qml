import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
Window {
    id: dialog
    default property alias content: body.data
    property alias buttons: buttonRow.data
    property alias footerLeft: footerLeftRow.data
    property real bodyHeight: -1
    property bool modal: true
    property int closePolicy: Popup.CloseOnEscape
    readonly property bool resizable: bodyHeight >= 0
    property Item categoryList: null
    function pressDefault() {
        if (!dialog.visible || dialog.activeFocusItem instanceof TextInput) return false
        for (let i = 0; i < buttonRow.children.length; ++i) {
            const b = buttonRow.children[i]
            if (b && b.primary === true && b.visible && b.enabled) {
                b.clicked()
                return true
            }
        }
        return false
    }
    readonly property bool opened: visible
    signal aboutToShow()
    signal aboutToHide()
    signal closed()
    flags: Qt.Dialog; modality: modal ? Qt.ApplicationModal : Qt.NonModal; color: Style.panel; width: 520; height: layout.implicitHeight
    minimumWidth: resizable ? Math.min(width, 420) : width; maximumWidth: resizable ? 100000 : width
    minimumHeight: resizable ? Math.min(layout.implicitHeight, 300) : layout.implicitHeight; maximumHeight: resizable ? 100000 : layout.implicitHeight
    readonly property string sizeKey: objectName !== "" ? objectName : title
    function place() {
        const kept = resizable ? (Ui.dialogSizes || {})[sizeKey] : null
        if (kept) {
            width = kept.w
            height = kept.h
        } else { height = layout.implicitHeight }
        const owner = transientParent
        if (owner) {
            x = owner.x + Math.round((owner.width - width) / 2)
            y = owner.y + Math.max(0, Math.round((owner.height - height) / 2.4))
            const sc = owner.screen
            if (sc && sc.width > 0) {
                x = Math.max(sc.virtualX, Math.min(x, sc.virtualX + sc.width - width))
                y = Math.max(sc.virtualY + 24, Math.min(y, sc.virtualY + sc.height - height - 8))
            }
        }
    }
    readonly property real bodyCap: {
        const sc = transientParent ? transientParent.screen : screen
        return sc && sc.height > 0 ? Math.max(160, sc.height - 150) : 100000
    }
    property bool announced: false
    function open() {
        if (visible) {
            raise()
            requestActivate()
            return
        }
        if (!transientParent && Ui.mainWindow) transientParent = Ui.mainWindow
        aboutToShow()
        announced = true
        place()
        visible = true
        if (!visible) show()
    }
    function close() {
        if (!visible) return
        if (resizable && sizeKey !== "") {
            const sizes = Object.assign({}, Ui.dialogSizes || {})
            sizes[sizeKey] = { w: width, h: height }
            Ui.dialogSizes = sizes
        }
        aboutToHide()
        announced = true
        visible = false
    }
    onVisibleChanged: {
        if (visible) {
            if (!announced) {
                aboutToShow()
                place()
            }
            announced = false
            raise()
            requestActivate()
        } else {
            if (!announced) aboutToHide()
            announced = false
            if (transientParent) transientParent.requestActivate()
            closed()
        }
    }
    onClosing: dialog.close()
    FocusScope {
        id: scope; anchors.fill: parent; focus: true
        Keys.onEscapePressed: (event) => {
            if (dialog.closePolicy & Popup.CloseOnEscape)
                dialog.close()
            else
                event.accepted = false
        }
        Keys.onReturnPressed: (event) => { event.accepted = dialog.pressDefault() }
        Keys.onEnterPressed: (event) => { event.accepted = dialog.pressDefault() }
        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_Tab && (event.modifiers & Qt.ControlModifier) && dialog.categoryList) {
                dialog.categoryList.forceActiveFocus(Qt.TabFocusReason)
                event.accepted = true
            }
        }
        ColumnLayout {
            id: layout; anchors.fill: parent; spacing: 0
            Flickable {
                id: bodyFlick; Layout.fillWidth: true
                Layout.preferredHeight: Math.min(dialog.resizable ? dialog.bodyHeight : body.childrenRect.height, dialog.bodyCap)
                Layout.fillHeight: dialog.resizable; Layout.leftMargin: 18; Layout.rightMargin: 18; Layout.topMargin: 16; Layout.bottomMargin: 18
                contentWidth: width; contentHeight: dialog.resizable ? height : body.childrenRect.height; interactive: contentHeight > height + 0.5
                clip: interactive; boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: PScrollBar { visible: bodyFlick.interactive }
                Item { id: body; width: bodyFlick.width; height: dialog.resizable ? bodyFlick.height : childrenRect.height }
            }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Style.line; opacity: 0.6 }
            RowLayout {
                Layout.fillWidth: true; Layout.leftMargin: 14; Layout.rightMargin: 14; Layout.topMargin: 12; Layout.bottomMargin: 12; spacing: 6
                RowLayout { id: footerLeftRow; spacing: 6 }
                Item { Layout.fillWidth: true; Layout.minimumWidth: 12 }
                RowLayout { id: buttonRow; spacing: 8 }
            }
        }
    }
}
