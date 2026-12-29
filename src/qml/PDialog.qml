import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A Premiere dialog in a window of its own, as on macOS and Windows: the
// system draws the title bar, close button and shadow, and the window can
// leave the app's. It blocks the app while open. Put the content inside;
// put PButtons in `buttons`. Escape closes it. open() and close() and the
// aboutToShow, aboutToHide and closed signals and `opened` work as a Popup's.
Window {
    id: dialog
    default property alias content: body.data
    property alias buttons: buttonRow.data
    property alias footerLeft: footerLeftRow.data
    // A fixed content height makes the dialog resizable, its body taking
    // the extra room; otherwise it is as tall as its content.
    property real bodyHeight: -1
    property bool modal: true
    property int closePolicy: Popup.CloseOnEscape
    readonly property bool resizable: bodyHeight >= 0
    // A dialog with a category list (Preferences, Keyboard Shortcuts) names
    // it here: Ctrl+Tab puts the keyboard focus on it, as in Premiere.
    property Item categoryList: null

    // Enter anywhere that doesn't take it itself presses the default (blue)
    // button; true when there was one to press.
    function pressDefault() {
        // A one-line field has had its Return already (its onAccepted, which
        // may have closed the dialog), and TextInput passes the key on:
        // pressing again would accept twice.
        if (!dialog.visible || dialog.activeFocusItem instanceof TextInput)
            return false
        for (let i = 0; i < buttonRow.children.length; ++i) {
            const b = buttonRow.children[i]
            if (b && b.primary === true && b.visible && b.enabled) {
                b.clicked()
                return true
            }
        }
        return false
    }

    // As a Popup's: true from open() until close().
    readonly property bool opened: visible

    signal aboutToShow()
    signal aboutToHide()
    signal closed()

    flags: Qt.Dialog
    modality: modal ? Qt.ApplicationModal : Qt.NonModal
    color: Style.panel
    width: 520
    height: layout.implicitHeight
    minimumWidth: resizable ? Math.min(width, 420) : width
    maximumWidth: resizable ? 100000 : width
    minimumHeight: resizable ? Math.min(layout.implicitHeight, 300) : layout.implicitHeight
    maximumHeight: resizable ? 100000 : layout.implicitHeight

    // Centred over the window it belongs to, a little above the middle as
    // the system's own sheets sit.
    // Kept on the owner's screen: a tall dialog over a small or partly
    // off-screen window had its buttons below the edge (and the body
    // scrolls when it can't fit at all, see bodyCap).
    // A resizable dialog the user enlarged opens at that size again (it went
    // back to its default on every open); kept per title for the session.
    readonly property string sizeKey: objectName !== "" ? objectName : title
    function place() {
        const kept = resizable ? (Ui.dialogSizes || {})[sizeKey] : null
        if (kept) {
            width = kept.w
            height = kept.h
        } else {
            height = layout.implicitHeight
        }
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
    // The tallest body that leaves the title bar and the buttons on screen.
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
        if (!transientParent && Ui.mainWindow)
            transientParent = Ui.mainWindow
        aboutToShow()
        announced = true
        place()
        visible = true
        // Qt holds a Window back until the item it is declared in has a
        // window, and a panel waiting in the pool has none: its dialogs
        // belong to the app's window, and show() puts them up regardless.
        if (!visible)
            show()
    }
    function close() {
        if (!visible)
            return
        if (resizable && sizeKey !== "") {
            const sizes = Object.assign({}, Ui.dialogSizes || {})
            sizes[sizeKey] = { w: width, h: height }
            Ui.dialogSizes = sizes
        }
        aboutToHide()
        announced = true
        visible = false
    }
    // Subclasses and callers may also set `visible` directly; the signals,
    // placing and keyboard follow either way.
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
            if (!announced)
                aboutToHide()
            announced = false
            // The keyboard goes back to the window the dialog came from.
            if (transientParent)
                transientParent.requestActivate()
            closed()
        }
    }
    // The title bar's close button goes the same way, signals and all. The
    // close is accepted, never refused: quitting asks every window that has
    // been shown to close, and one refusal (even from a hidden dialog) left
    // the app running with its main window gone.
    onClosing: dialog.close()

    // Escape reaches here from any field that doesn't take it itself.
    FocusScope {
        id: scope
        anchors.fill: parent
        focus: true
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
            id: layout
            anchors.fill: parent
            spacing: 0

            Flickable {
                id: bodyFlick
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(dialog.resizable ? dialog.bodyHeight : body.childrenRect.height, dialog.bodyCap)
                Layout.fillHeight: dialog.resizable
                Layout.leftMargin: 18
                Layout.rightMargin: 18
                Layout.topMargin: 16
                Layout.bottomMargin: 18
                contentWidth: width
                contentHeight: dialog.resizable ? height : body.childrenRect.height
                // Scrolls only when the body can't fit on the screen.
                interactive: contentHeight > height + 0.5
                // Always clip the body so tall or scrolled panes never bleed
                // into the footer bar or past the dialog edges.
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: PScrollBar { visible: bodyFlick.interactive }
                Item {
                    id: body
                    width: bodyFlick.width
                    height: dialog.resizable ? bodyFlick.height : childrenRect.height
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: footerRow.implicitHeight + 25
                color: Style.panel
                z: 10
                Rectangle {
                    anchors { left: parent.left; right: parent.right; top: parent.top }
                    height: 1
                    color: Style.line
                    opacity: 0.6
                }
                RowLayout {
                    id: footerRow
                    anchors { fill: parent; leftMargin: 14; rightMargin: 14; topMargin: 13; bottomMargin: 12 }
                    spacing: 6
                    RowLayout { id: footerLeftRow; spacing: 6 }
                    Item { Layout.fillWidth: true; Layout.minimumWidth: 12 }
                    RowLayout { id: buttonRow; spacing: 8 }
                }
            }
        }
    }
}
