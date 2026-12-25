import QtQuick
import QtQuick.Layouts
import QtCore

// Home: the brand, new or open a project, and the recent ones with where
// they live and when they last changed. Right-click a recent project to
// reveal it or take it off the list.
Rectangle {
    id: home
    color: Style.window
    signal newProject()
    signal openProject()
    signal openRecent(string path, int modifiers)

    readonly property string homeFolder: StandardPaths.writableLocation(StandardPaths.HomeLocation).toString().replace(/^file:\/\//, "")
    readonly property var recents: prefs.recentProjects
    // Statted on a worker (a recent project on an unmounted volume blocked
    // each row's stat); a path not statted yet shows as present.
    onRecentsChanged: prefs.refreshRecentDetails()
    onVisibleChanged: if (visible) prefs.refreshRecentDetails()
    Component.onCompleted: prefs.refreshRecentDetails()
    function present(path) { const d = prefs.recentDetails[path]; return d === undefined || d.name !== undefined }
    property string filter: ""
    readonly property var shown: filter === "" ? recents
                                               : recents.filter(p => p.toLowerCase().includes(filter.toLowerCase()))
    property string menuPath: ""

    function folderOf(path) {
        const folder = path.substring(0, path.lastIndexOf("/"))
        return homeFolder !== "" && folder.startsWith(homeFolder) ? "~" + folder.substring(homeFolder.length) : folder
    }
    function nameOf(path) { return path.split("/").pop().replace(/\.(a1edit|pcro)$/i, "") }
    // "Just now", "12 minutes ago", "Today 14:32", "Yesterday", "3 days ago", or a date.
    function whenOf(ms) {
        if (!ms)
            return ""
        const then = new Date(ms), now = new Date()
        const minutes = Math.floor((now - then) / 60000)
        if (minutes < 1)
            return qsTr("Just now")
        if (minutes < 60)
            return qsTr("%n minute(s) ago", "", minutes)
        const day = 24 * 60 * 60 * 1000
        const startOfToday = new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime()
        if (ms >= startOfToday)
            return qsTr("Today %1").arg(Qt.formatTime(then, "hh:mm"))
        if (ms >= startOfToday - day)
            return qsTr("Yesterday %1").arg(Qt.formatTime(then, "hh:mm"))
        const days = Math.floor((startOfToday - ms) / day) + 1
        if (days < 7)
            return qsTr("%n day(s) ago", "", days)
        return Qt.formatDate(then, "d MMM yyyy")
    }
    function shortcut(command) { if (typeof keymap === "undefined") return ""; keymap.revision; return keymap.shortcutText(command) }

    Item {
        anchors.fill: parent
        anchors.topMargin: 64
        anchors.bottomMargin: 40
        anchors.leftMargin: 56
        anchors.rightMargin: 56

        RowLayout {
            width: Math.min(parent.width, 1080)
            height: parent.height
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 56

            // The brand and the ways in.
            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: 248
                Layout.maximumWidth: 248
                spacing: 0

                RowLayout {
                    spacing: 14
                    Image {
                        source: "qrc:/icon.svg"
                        sourceSize: Qt.size(56 * Screen.devicePixelRatio, 56 * Screen.devicePixelRatio)
                        Layout.preferredWidth: 56
                        Layout.preferredHeight: 56
                        // The mark sits on the macOS icon grid with room for
                        // its shadow; nudged so the squircle, not the
                        // canvas, lines up with the text below.
                        Layout.leftMargin: -6
                        smooth: true
                        mipmap: true
                    }
                    ColumnLayout {
                        spacing: 2
                        Row {
                            spacing: 6
                            Text { text: "A1"; color: Style.strong; font.pixelSize: Style.body * 2 + 2; font.weight: Font.Bold }
                            Text { text: "Edit"; color: Style.strong; opacity: 0.72; font.pixelSize: Style.body * 2 + 2; font.weight: Font.Medium }
                        }
                        Text { text: qsTr("Version %1").arg(Qt.application.version); color: Style.textFaint; font.pixelSize: Style.small }
                    }
                }

                Item { Layout.preferredHeight: 36 }

                HomeAction {
                    objectName: "homeNewProject"
                    Layout.fillWidth: true
                    primary: true
                    icon: "plus"
                    label: qsTr("New Project")
                    hint: home.shortcut("file.newProject")
                    onClicked: home.newProject()
                }
                Item { Layout.preferredHeight: 8 }
                HomeAction {
                    objectName: "homeOpenProject"
                    Layout.fillWidth: true
                    icon: "folder"
                    label: qsTr("Open Project…")
                    hint: home.shortcut("file.open")
                    onClicked: home.openProject()
                }

                Item { Layout.preferredHeight: 28 }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Style.line }
                Item { Layout.preferredHeight: 12 }

                HomeLink { icon: "keyboard"; label: qsTr("Keyboard Shortcuts"); onClicked: Ui.run("edit.keyboard") }
                HomeLink { icon: "settings"; label: qsTr("Preferences"); onClicked: Ui.run("edit.preferences") }
            }

            // Recent projects.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 28
                    spacing: 8
                    Text { text: qsTr("Recent Projects"); color: Style.strong; font.pixelSize: Style.title + 3; font.weight: Font.DemiBold }
                    Text { visible: home.recents.length > 0; text: home.recents.length; color: Style.textFaint; font.pixelSize: Style.body }
                    Item { Layout.fillWidth: true }
                    PTextField {
                        objectName: "homeFilter"
                        visible: home.recents.length > 6
                        Layout.preferredWidth: 200
                        placeholderText: qsTr("Filter")
                        onTextChanged: home.filter = text
                    }
                }
                Item { Layout.preferredHeight: 10 }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Style.line }
                Item { Layout.preferredHeight: 6 }

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    ListView {
                        id: recentList
                        objectName: "homeRecent"
                        WheelScroller {}
                        anchors.fill: parent
                        clip: true
                        spacing: 2
                        boundsBehavior: Flickable.StopAtBounds
                        model: home.shown
                        delegate: Rectangle {
                            id: row
                            required property string modelData
                            readonly property bool present: home.present(modelData)
                            readonly property var details: prefs.recentDetails[modelData] || ({})
                            width: ListView.view.width
                            height: 54
                            radius: 6
                            activeFocusOnTab: true
                            Accessible.role: Accessible.Button
                            Accessible.name: row.modelData.split("/").pop()
                            Accessible.onPressAction: home.openRecent(row.modelData, 0)
                            Keys.onReturnPressed: home.openRecent(row.modelData, 0)
                            Keys.onSpacePressed: home.openRecent(row.modelData, 0)
                            border.width: activeFocus ? 1 : 0
                            border.color: Style.accent
                            color: rowMouse.pressed ? Style.pressed : rowMouse.containsMouse ? Style.hover : "transparent"
                            // The project's badge: a film frame, faint when the file has gone.
                            Rectangle {
                                id: badge
                                x: 10
                                anchors.verticalCenter: parent.verticalCenter
                                width: 34
                                height: 34
                                radius: 7
                                color: Style.gray(0.16)
                                border.color: Style.gray(0.24)
                                opacity: row.present ? 1 : 0.45
                                Icon { anchors.centerIn: parent; name: "sequence"; size: 16; color: Style.text }
                            }
                            ColumnLayout {
                                anchors.left: badge.right
                                anchors.leftMargin: 12
                                anchors.right: when.left
                                anchors.rightMargin: 16
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 3
                                RowLayout {
                                    spacing: 8
                                    Layout.fillWidth: true
                                    Text {
                                        Layout.fillWidth: false
                                        Layout.maximumWidth: implicitWidth
                                        text: home.nameOf(row.modelData)
                                        color: row.present ? Style.strong : Style.textFaint
                                        font.pixelSize: Style.title + 1
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                    }
                                    Rectangle {
                                        visible: !row.present
                                        implicitWidth: missingText.implicitWidth + 12
                                        implicitHeight: 16
                                        radius: 8
                                        color: Qt.alpha(Style.danger, 0.18)
                                        Text { id: missingText; anchors.centerIn: parent; text: qsTr("Missing"); color: Style.danger; font.pixelSize: Style.small }
                                    }
                                    Item { Layout.fillWidth: true }
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: home.folderOf(row.modelData)
                                    color: Style.textDim
                                    font.pixelSize: Style.small
                                    elide: Text.ElideMiddle
                                }
                            }
                            Text {
                                id: when
                                anchors.right: parent.right
                                anchors.rightMargin: 14
                                anchors.verticalCenter: parent.verticalCenter
                                text: home.whenOf(row.details.modifiedMs || 0)
                                color: Style.textFaint
                                font.pixelSize: Style.small
                            }
                            MouseArea {
                                id: rowMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                onClicked: (event) => {
                                    if (event.button === Qt.RightButton) {
                                        home.menuPath = row.modelData
                                        recentMenu.popup()
                                    } else {
                                        home.openRecent(row.modelData, event.modifiers)
                                    }
                                }
                            }
                        }
                    }
                    // Nothing yet: a place for them, and the way to make one.
                    ColumnLayout {
                        objectName: "homeEmpty"
                        visible: home.recents.length === 0
                        anchors.centerIn: parent
                        anchors.verticalCenterOffset: -parent.height * 0.12
                        spacing: 10
                        Rectangle {
                            Layout.alignment: Qt.AlignHCenter
                            width: 56
                            height: 56
                            radius: 14
                            color: Style.gray(0.15)
                            border.color: Style.gray(0.22)
                            Icon { anchors.centerIn: parent; name: "sequence"; size: 24; color: Style.textDim }
                        }
                        Text { Layout.alignment: Qt.AlignHCenter; text: qsTr("No recent projects"); color: Style.strong; font.pixelSize: Style.title + 1; font.weight: Font.Medium }
                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("Projects you create or open show up here.")
                            color: Style.textDim
                            font.pixelSize: Style.body
                        }
                    }
                }
                Text {
                    visible: home.recents.length > 0 && home.shown.length === 0
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("No recent project matches “%1”.").arg(home.filter)
                    color: Style.textDim
                    font.pixelSize: Style.body
                }
            }
        }
    }

    PMenu {
        id: recentMenu
        PMenuItem { text: qsTr("Open"); enabled: home.present(home.menuPath); onTriggered: home.openRecent(home.menuPath, 0) }
        PMenuItem {
            text: Qt.platform.os === "osx" ? qsTr("Reveal in Finder") : Qt.platform.os === "windows" ? qsTr("Reveal in Explorer") : qsTr("Reveal in File Manager")
            enabled: home.present(home.menuPath)
            // The file itself, selected in the file manager (a "#" in a folder
            // name broke the file:// URL that was built here).
            onTriggered: theme.revealInFileManager(home.menuPath)
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Remove from Recent"); onTriggered: prefs.removeRecent(home.menuPath) }
    }

    // A big button with an icon, its label and its shortcut.
    component HomeAction: Rectangle {
        id: action
        property bool primary: false
        property string icon
        property string label
        property string hint
        signal clicked()
        implicitHeight: 40
        radius: 8
        color: primary ? (actionMouse.pressed ? Qt.darker(Style.accent, 1.15) : actionMouse.containsMouse ? Qt.lighter(Style.accent, 1.08) : Style.accent)
                       : (actionMouse.pressed ? Style.pressed : actionMouse.containsMouse ? Style.hover : Style.gray(0.15))
        border.width: primary ? 0 : 1
        border.color: actionMouse.containsMouse ? Style.gray(0.36) : Style.gray(0.26)
        Behavior on color { ColorAnimation { duration: Style.motion(90) } }
        Icon { id: actionIcon; x: 14; anchors.verticalCenter: parent.verticalCenter; name: action.icon; size: 16; color: action.primary ? Style.accentText : Style.text }
        Text {
            anchors.left: actionIcon.right
            anchors.leftMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: action.label
            color: action.primary ? Style.accentText : Style.strong
            font.pixelSize: Style.title
            font.weight: Font.Medium
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 14
            anchors.verticalCenter: parent.verticalCenter
            text: action.hint
            color: action.primary ? Qt.alpha(Style.accentText, 0.75) : Style.textFaint
            font.pixelSize: Style.small
        }
        MouseArea { id: actionMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: action.clicked() }
        // From the keyboard and screen readers too.
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: action.label
        Accessible.onPressAction: action.clicked()
        Keys.onSpacePressed: action.clicked()
        Keys.onReturnPressed: action.clicked()
        Rectangle { anchors.fill: parent; anchors.margins: -2; radius: 10; color: "transparent"; border.color: Style.accent; visible: action.activeFocus }
    }

    // A quiet text link with an icon.
    component HomeLink: Item {
        id: link
        property string icon
        property string label
        signal clicked()
        Layout.fillWidth: true
        implicitHeight: 30
        Rectangle { anchors.fill: parent; radius: 6; color: linkMouse.containsMouse ? Style.hover : "transparent" }
        Icon { id: linkIcon; x: 10; anchors.verticalCenter: parent.verticalCenter; name: link.icon; size: 15; color: linkMouse.containsMouse ? Style.strong : Style.textDim }
        Text {
            anchors.left: linkIcon.right
            anchors.leftMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: link.label
            color: linkMouse.containsMouse ? Style.strong : Style.text
            font.pixelSize: Style.body
        }
        MouseArea { id: linkMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: link.clicked() }
        activeFocusOnTab: true
        Accessible.role: Accessible.Link
        Accessible.name: link.label
        Accessible.onPressAction: link.clicked()
        Keys.onSpacePressed: link.clicked()
        Keys.onReturnPressed: link.clicked()
        Rectangle { anchors.fill: parent; radius: 6; color: "transparent"; border.color: Style.accent; visible: link.activeFocus }
    }
}
