import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Link Media: the project's offline files, found again by searching a
// folder or located one by one. Right-click a file for Locate, Make
// Offline (stop asking for it) and Reset (ask for it again).
PDialog {
    id: dialog
    title: qsTr("Link Media")
    width: 640
    property var offline: []
    // Bumped when an item is made offline or reset, so rows reread it.
    property int revision: 0
    readonly property alias rowMenu: rowMenu
    readonly property int missing: {
        revision
        let n = 0
        for (const path of offline)
            if (!mediaPool.isForcedOffline(path))
                ++n
        return n
    }
    // Only a real change replaces the list: thumbnail and waveform updates
    // across the pool reset its selection and scroll while a file was picked.
    function refresh() {
        const next = mediaPool.offlinePaths()
        if (next.length === offline.length && next.every((p, i) => p === offline[i]))
            return
        offline = next
        ++revision
    }
    onAboutToShow: refresh()
    Connections { target: mediaPool; function onDataChanged() { if (dialog.visible) dialog.refresh() } }
    Connections { target: mediaPool; function onOfflineChanged() { if (dialog.visible) dialog.refresh() } }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Text {
            Layout.fillWidth: true
            text: dialog.offline.length === 0 ? qsTr("Every file in this project is linked.")
                                              : qsTr("%n file(s) can't be found. Search a folder to link them by name, or locate each one.", "", dialog.missing)
            color: Style.text
            font.pixelSize: Style.body
            wrapMode: Text.Wrap
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(260, dialog.offline.length * 26 + 4)
            visible: dialog.offline.length > 0
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                id: list
                objectName: "linkMediaList"
                WheelScroller {}
                anchors.fill: parent
                anchors.margins: 2
                clip: true
                model: dialog.offline
                delegate: Rectangle {
                    id: row
                    required property string modelData
                    required property int index
                    readonly property bool kept: { dialog.revision; return mediaPool.isForcedOffline(modelData) }
                    width: ListView.view.width
                    height: 26
                    color: list.currentIndex === index ? Style.selection : "transparent"
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onPressed: (mouse) => {
                            list.currentIndex = row.index
                            if (mouse.button === Qt.RightButton) {
                                rowMenu.picked = row.modelData
                                rowMenu.popup()
                            }
                        }
                    }
                    RowLayout {
                        anchors.fill: parent
                        Icon { Layout.leftMargin: 6; name: "close"; size: 11; color: row.kept ? Style.textFaint : Style.danger }
                        Column {
                            Layout.fillWidth: true
                            Text { width: parent.width; text: row.modelData.split("/").pop(); color: row.kept ? Style.textDim : Style.text; font.pixelSize: Style.body; elide: Text.ElideMiddle }
                            Text {
                                width: parent.width
                                text: row.kept ? qsTr("Offline: %1").arg(row.modelData) : row.modelData
                                color: Style.textFaint
                                font.pixelSize: Style.small
                                elide: Text.ElideMiddle
                            }
                        }
                        PButton { text: qsTr("Locate…"); onClicked: Ui.run("internal.locate:" + row.modelData) }
                    }
                }
            }
            // One menu for every row.
            PMenu {
                id: rowMenu
                objectName: "linkMediaMenu"
                property string picked
                PMenuItem { text: qsTr("Locate…"); onTriggered: Ui.run("internal.locate:" + rowMenu.picked) }
                PMenuItem {
                    text: qsTr("Make Offline")
                    enabled: rowMenu.visible && !mediaPool.isForcedOffline(rowMenu.picked)
                    onTriggered: { mediaPool.makeOffline([rowMenu.picked]); dialog.refresh() }
                }
                PMenuItem {
                    text: qsTr("Reset")
                    enabled: rowMenu.visible && mediaPool.isForcedOffline(rowMenu.picked)
                    onTriggered: { project.resetOffline(rowMenu.picked); dialog.refresh() }
                }
            }
        }
        // Ambiguous folder-relink matches (#98): keep offline until the editor picks or skips.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: project.ambiguousRelinks.length > 0
            Text {
                Layout.fillWidth: true
                text: qsTr("Multiple matching files were found. Choose the right take or skip:")
                color: Style.warning
                font.pixelSize: Style.body
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
            Repeater {
                model: project.ambiguousRelinks
                Rectangle {
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: ambCol.implicitHeight + 12
                    color: Style.field
                    border.color: Style.fieldBorder
                    radius: Style.radius
                    ColumnLayout {
                        id: ambCol
                        anchors { fill: parent; margins: 6 }
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                text: modelData.fileName + "  (" + modelData.offlinePath + ")"
                                color: Style.text
                                font.pixelSize: Style.small
                                font.weight: Font.DemiBold
                                elide: Text.ElideMiddle
                            }
                            PButton { text: qsTr("Skip"); onClicked: project.skipAmbiguousRelink(modelData.offlinePath) }
                        }
                        Repeater {
                            model: modelData.candidates
                            RowLayout {
                                id: candRow
                                required property var modelData
                                readonly property string offlinePath: parent.parent.modelData.offlinePath
                                Layout.fillWidth: true
                                spacing: 6
                                Text {
                                    Layout.fillWidth: true
                                    text: {
                                        const c = candRow.modelData
                                        const sec = c.durationUs > 0 ? (c.durationUs / 1e6).toFixed(1) + "s" : ""
                                        const tc = c.timecode ? "TC " + c.timecode : ""
                                        const ch = c.channels > 0 ? c.channels + "ch" : ""
                                        const meta = [sec, tc, ch].filter(x => x !== "").join(" · ")
                                        return c.path + (meta ? "  [" + meta + "]" : "")
                                    }
                                    color: Style.textDim
                                    font.pixelSize: Style.small
                                    elide: Text.ElideMiddle
                                }
                                PButton {
                                    text: qsTr("Choose")
                                    onClicked: project.relinkFileLater(candRow.offlinePath, candRow.modelData.path)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    footerLeft: [
        PButton { visible: dialog.missing > 0; text: qsTr("Search Folder…"); onClicked: Ui.run("internal.relinkFolder") },
        PButton { visible: dialog.missing > 0; text: qsTr("Search Automatically"); onClicked: project.searchOffline() }
    ]
    buttons: PButton { text: dialog.missing > 0 ? qsTr("Offline All") : qsTr("OK"); primary: true; onClicked: dialog.close() }
}
