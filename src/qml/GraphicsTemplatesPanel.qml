import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

// Premiere 25's Graphics Templates panel: every motion graphics template,
// built in and installed, as a still of how it looks, to search, add at
// the playhead (double-click, or Add at Playhead in the card menu) and manage.
// Editing what's added happens in the Properties panel and Essential
// Graphics.
Item {
    id: panel
    property string query: ""
    // 0 all, 1 built in, 2 my templates, 3 local template folders
    property int source: 0
    // 0 name, 1 date, 2 type
    property int sortBy: 0
    readonly property var shown: Ui.filterTemplates(library.templates, query, source, sortBy)
    property string selectedPath: ""
    // The template the shared card menu acts on.
    property var menuTemplate: null
    function editKeywords(t) {
        prompt.ask(qsTr("Keywords"), (t.keywords || []).join(", "), (text) => library.setTemplateKeywords(t.path, text.split(",")))
    }

    function add(path) {
        const id = library.insertTemplate(path, program.position)
        if (id)
            timeline.selectIds([id])
        return id
    }
    function durationText(seconds) {
        return seconds >= 60 ? qsTr("%1:%2").arg(Math.floor(seconds / 60)).arg(String(Math.round(seconds % 60)).padStart(2, "0"))
                             : qsTr("%1 s").arg(Math.round(seconds * 10) / 10)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PTextField {
                objectName: "templateSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search templates")
                text: panel.query
                onTextChanged: panel.query = text
            }
            PComboBox {
                objectName: "templateSort"
                Layout.preferredWidth: 96
                model: [qsTr("By Name"), qsTr("By Date"), qsTr("By Type")]
                currentIndex: panel.sortBy
                onActivated: (index) => panel.sortBy = index
            }
            PComboBox {
                objectName: "templateSource"
                Layout.preferredWidth: 130
                model: [qsTr("All"), qsTr("Built In"), qsTr("My Templates"), qsTr("Local Folders")]
                currentIndex: panel.source
                onActivated: (index) => panel.source = index
            }
            IconButton { icon: "folder"; tip: qsTr("Install Motion Graphics Template…"); onClicked: Ui.run("graphics.installTemplate") }
            IconButton { id: foldersButton; icon: "newBin"; tip: qsTr("Local Templates Folders"); onClicked: folderMenu.popup(foldersButton, 0, foldersButton.height) }
            TemplateFoldersMenu { id: folderMenu }
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            text: qsTr("%n template(s)", "", panel.shown.length)
            color: Style.textFaint
            font.pixelSize: Style.small
        }
        GridView {
            id: grid
            objectName: "templateGrid"
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 6
            clip: true
            cellWidth: Math.max(150, width / Math.max(1, Math.floor(width / 180)))
            cellHeight: cellWidth * 9 / 16 + 46
            model: panel.shown
            ScrollBar.vertical: PScrollBar {}
            delegate: Item {
                id: card
                required property var modelData
                width: GridView.view.cellWidth
                height: GridView.view.cellHeight
                objectName: "templateCard_" + modelData.name
                readonly property bool playing: mouse.containsMouse && panel.visible
                property int step: 0
                onPlayingChanged: step = 0
                Timer { interval: 250; repeat: true; running: card.playing; onTriggered: card.step = (card.step + 1) % 6 }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 4
                    radius: Style.radius
                    color: mouse.containsMouse ? Style.hover : Style.panelAlt
                    border.color: panel.selectedPath === card.modelData.path ? Style.accent : Style.border
                    Column {
                        anchors.fill: parent
                        anchors.margins: 6
                        spacing: 3
                        Image {
                            width: parent.width
                            height: width * 9 / 16
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                            // Decoded at the card's size and kept (each hover step
                            // re-decoded a full-size PNG before).
                            sourceSize: Qt.size(Math.ceil(width * Screen.devicePixelRatio), Math.ceil(height * Screen.devicePixelRatio))
                            cache: true
                            // Hovered, it plays: six stills through the template,
                            // each drawn once and kept (the panel's thumbnail cache).
                            source: library.templateThumbnail(card.modelData.path, card.playing ? (card.step + 0.5) / 6 : -1)
                            Text {
                                anchors { right: parent.right; bottom: parent.bottom; margins: 3 }
                                text: panel.durationText(card.modelData.seconds)
                                color: "white"
                                style: Text.Outline
                                styleColor: "black"
                                font.pixelSize: Style.small
                            }
                        }
                        Text { width: parent.width; text: card.modelData.name; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                        Text {
                            width: parent.width
                            text: card.modelData.description || (card.modelData.builtIn ? qsTr("Built in") : card.modelData.folder ? card.modelData.folder.split("/").pop() : qsTr("My template"))
                            color: Style.textFaint
                            font.pixelSize: Style.small
                            elide: Text.ElideRight
                        }
                    }
                    MouseArea {
                        id: mouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (event) => {
                            panel.selectedPath = card.modelData.path
                            if (event.button === Qt.RightButton) {
                                panel.menuTemplate = card.modelData
                                cardMenu.popup()
                            }
                        }
                        onDoubleClicked: panel.add(card.modelData.path)
                        PTip { visible: mouse.containsMouse && !mouse.pressed; text: qsTr("Double-click to add at the playhead") }
                    }
                }
            }
        }
        // One menu for every card (the one right-clicked is menuTemplate).
        PMenu {
            id: cardMenu
            objectName: "templateMenu"
            readonly property var t: panel.menuTemplate || ({})
            PMenuItem { text: qsTr("Add at Playhead"); onTriggered: panel.add(cardMenu.t.path) }
            PMenuItem { text: qsTr("Keywords…"); enabled: !cardMenu.t.builtIn; onTriggered: panel.editKeywords(cardMenu.t) }
            PMenu {
                title: qsTr("Copy To")
                PMenuItem { text: qsTr("My Templates"); enabled: !!cardMenu.t.builtIn || !!cardMenu.t.folder; onTriggered: library.copyTemplate(cardMenu.t.path, "", false) }
                Repeater {
                    model: library.templateFolders
                    PMenuItem { required property string modelData; text: modelData.split("/").filter(x => x !== "").slice(-2).join("/"); enabled: cardMenu.t.folder !== modelData; onTriggered: library.copyTemplate(cardMenu.t.path, modelData, false) }
                }
            }
            PMenu {
                title: qsTr("Move To")
                enabled: !cardMenu.t.builtIn
                PMenuItem { text: qsTr("My Templates"); enabled: !!cardMenu.t.folder; onTriggered: library.copyTemplate(cardMenu.t.path, "", true) }
                Repeater {
                    model: library.templateFolders
                    PMenuItem { required property string modelData; text: modelData.split("/").filter(x => x !== "").slice(-2).join("/"); enabled: cardMenu.t.folder !== modelData; onTriggered: library.copyTemplate(cardMenu.t.path, modelData, true) }
                }
            }
            PMenuItem {
                text: qsTr("Delete Template")
                enabled: !cardMenu.t.builtIn && !cardMenu.t.folder
                onTriggered: {
                    const path = cardMenu.t.path
                    confirm.ask(qsTr("Delete Template?"), qsTr("\"%1\" will be deleted. This can't be undone.").arg(cardMenu.t.name || path.split("/").pop()),
                                qsTr("Delete"), () => library.deleteTemplate(path))
                }
            }
        }
        Text {
            Layout.fillWidth: true
            Layout.margins: 8
            visible: panel.shown.length === 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: library.templates.length ? qsTr("No templates match.") : qsTr("No templates yet: save a graphic as one, or install one.")
            color: Style.textFaint
            font.pixelSize: Style.small
        }
    }
}
