import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Metadata panel: everything known about the selected project item,
// from the file on disk and from probing it, and its typed-in clip fields
// (Description, Scene, Shot...), editable here for media and for merged
// clips and other sequences alike: the same fields as the Project panel's
// List view columns, saved with the project.
Item {
    id: panel
    // A subclip shows its media's file (mediaPool.get gave {} for its key).
    readonly property string path: Ui.mediaPathOf(Ui.selectedMedia)
    readonly property string key: Ui.selectedMedia
    readonly property var sequence: {
        if (!key.startsWith("sequence://"))
            return null
        const id = Number(key.slice(11))
        return timeline.sequences.find(s => s.id === id) || null
    }
    readonly property var fields: [["tapeName", qsTr("Tape Name")], ["description", qsTr("Description")], ["comment", qsTr("Comment")],
                                   ["logNote", qsTr("Log Note")], ["scene", qsTr("Scene")], ["shot", qsTr("Shot")], ["client", qsTr("Client")]]
    readonly property var values: (projectPanel.metadata || ({}))[key] || ({})
    readonly property bool shown: media !== null || sequence !== null
    readonly property var media: { mediaPool.revision; return path !== "" ? mediaPool.get(path) : null }
    // The disk is asked when the file shown changes or goes on/offline, not
    // on every probe of any file in the project (mediaPool.revision).
    readonly property var file: { mediaPool.offlineRevision; return path !== "" && visible ? prefs.fileDetails(path) : ({}) }
    function size(bytes) {
        if (!bytes) return ""
        const units = ["B", "KB", "MB", "GB", "TB"]
        let i = 0
        while (bytes >= 1024 && i < units.length - 1) { bytes /= 1024; ++i }
        return bytes.toLocaleString(Qt.locale(), 'f', i ? 1 : 0) + " " + units[i]
    }
    readonly property var rows: sequence ? [
        [qsTr("Sequence"), [[qsTr("Name"), sequence.name], [qsTr("Duration"), sequence.durationText || ""], [qsTr("Format"), sequence.summary || ""]]]
    ] : media ? [
        [qsTr("File"), [[qsTr("Name"), file.name || media.name], [qsTr("Folder"), file.folder || ""], [qsTr("Size"), size(file.size)],
                        [qsTr("Modified"), file.modified || ""], [qsTr("Created"), file.created || ""], [qsTr("Status"), media.offline ? qsTr("Offline") : qsTr("Online")]]],
        [qsTr("Media"), [[qsTr("Duration"), media.durationText || qsTr("Still")], [qsTr("Codecs"), media.codec || ""],
                         [qsTr("Video"), media.videoInfo || ""], [qsTr("Frame Rate"), media.fps > 0 && !media.isStill ? media.fps.toFixed(3) + " fps" : ""],
                         [qsTr("Audio"), media.audioInfo || ""]]],
        [qsTr("Project"), [[qsTr("Label"), media.label >= 0 ? Style.labels[media.label].name : qsTr("Default")],
                           [qsTr("Bin"), media.bin ? mediaPool.binName(media.bin) : qsTr("(root)")],
                           [qsTr("Media In"), media.inUs >= 0 ? mediaPool.formatDuration(media.inUs, media.fps) : ""],
                           [qsTr("Media Out"), media.outUs >= 0 ? mediaPool.formatDuration(media.outUs, media.fps) : ""]]]
    ].concat(extraRows) : []
    // Preferences > Media: the XMP sidecar (with metadata linking), iXML
    // channel names and Content Credentials, when they're turned on.
    readonly property var xmp: { mediaMeta.revision; return path !== "" && visible && prefs.mediaXmpLinking ? mediaMeta.xmp(path) : ({}) }
    readonly property var channelNames: { mediaMeta.revision; mediaMeta.readsRevision; return path !== "" && prefs.mediaShowIxml ? mediaMeta.channelNames(path) : [] }
    readonly property var credentials: { mediaMeta.revision; return path !== "" && prefs.mediaContentCredentials ? mediaMeta.credentials(path) : ({}) }
    readonly property var extraRows: {
        mediaMeta.readsRevision // the log profile and channel names arrive from workers
        const rows = []
        if (xmp.sidecar)
            rows.push([qsTr("XMP"), [[qsTr("Title"), xmp.title], [qsTr("Description"), xmp.description], [qsTr("Log Comment"), xmp.logComment],
                                     [qsTr("Keywords"), (xmp.keywords || []).join(", ")], [qsTr("Rating"), xmp.rating > 0 ? "★".repeat(xmp.rating) : ""],
                                     [qsTr("Markers"), (xmp.markers || []).length > 0 ? String(xmp.markers.length) : ""],
                                     [qsTr("Instance ID"), xmp.instanceId], [qsTr("Sidecar"), xmp.sidecar.split("/").pop()]]])
        if (channelNames.length > 0)
            rows.push([qsTr("iXML Channels"), channelNames.map((n, i) => [qsTr("Channel %1").arg(i + 1), n])])
        if (credentials.present === true)
            rows.push([qsTr("Content Credentials"), [[qsTr("Status"), credentials.valid === false ? qsTr("Present, but it doesn't validate") : qsTr("Present")],
                                                     [qsTr("Signed by"), credentials.signer || ""], [qsTr("Made with"), credentials.generator || ""],
                                                     [qsTr("Signed"), credentials.signed || ""], [qsTr("Actions"), credentials.detail || ""]]])
        const log = path !== "" ? mediaMeta.logProfile(path) : ""
        if (log !== "")
            rows.push([qsTr("Color"), [[qsTr("Camera Log"), log],
                                       [qsTr("Managed"), project.settings.colorManageLogRaw ? qsTr("Converted to Rec. 709") : qsTr("Off (Project Settings > Color)")]]])
        if (prefs.mediaIncludeCaptions && mediaMeta.hasCaptions(path))
            rows.push([qsTr("Captions"), [[qsTr("Included"), qsTr("Added under the clip when it's edited into a sequence")]]])
        return rows
    }

    Text {
        anchors.centerIn: parent
        visible: !panel.shown
        text: qsTr("Select an item in the Project panel to see its metadata.")
        color: Style.textFaint
        font.pixelSize: Style.body
        width: parent.width - 40
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
    }
    // Play (Space) and Loop (Ctrl+L) while the panel has the keyboard: the
    // clip plays in the Source monitor (panel.metadata.*).
    function command(name) {
        if (name === "loop") {
            source.loop = !source.loop
            return
        }
        if (name === "play" && path !== "") {
            if (session.sourcePath !== path)
                session.loadSource(path)
            Ui.activeMonitor = "source"
            source.togglePlay()
        }
    }
    PanelKeys { id: keys; panel: "metadata" }
    Keys.onShortcutOverride: (event) => keys.override(event)
    Keys.onPressed: (event) => keys.press(event)
    MouseArea {
        anchors.fill: parent
        z: 10
        onPressed: (event) => { Ui.activePanel = "metadata"; panel.forceActiveFocus(); event.accepted = false }
    }
    Rectangle {
        id: transport
        visible: panel.media !== null
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 30
        color: Style.header
        Row {
            anchors.centerIn: parent
            spacing: 4
            IconButton {
                icon: source.playing && session.sourcePath === panel.path ? "pause" : "play"
                tip: qsTr("Play (Space)")
                onClicked: { Ui.activePanel = "metadata"; panel.command("play") }
            }
            IconButton {
                icon: "loop"
                tip: qsTr("Loop (Ctrl+L)")
                checked: source.loop
                onClicked: panel.command("loop")
            }
        }
    }
    Flickable {
        WheelScroller {}
        anchors.fill: parent
        anchors.margins: 8
        anchors.bottomMargin: transport.visible ? transport.height + 4 : 8
        clip: true
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        Column {
            id: column
            width: parent.width
            spacing: 2
            Repeater {
                model: panel.rows
                Column {
                    required property var modelData
                    width: column.width
                    spacing: 1
                    Text { topPadding: 8; bottomPadding: 2; text: modelData[0]; color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
                    Repeater {
                        model: modelData[1].filter(r => r[1] !== "")
                        RowLayout {
                            required property var modelData
                            width: column.width
                            spacing: 8
                            Text { Layout.preferredWidth: 90; text: modelData[0]; color: Style.textDim; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
                            TextEdit {
                                Layout.fillWidth: true
                                text: modelData[1]
                                readOnly: true
                                selectByMouse: true
                                color: Style.text
                                font.pixelSize: Style.small
                                wrapMode: TextEdit.WrapAnywhere
                            }
                        }
                    }
                }
            }
            // Typed-in fields, editable.
            Text {
                visible: panel.shown
                topPadding: 8; bottomPadding: 2
                text: qsTr("Clip")
                color: Style.text
                font.pixelSize: Style.body
                font.weight: Font.DemiBold
            }
            Repeater {
                // Rows made again for each item: typing breaks a field's
                // binding, so a kept row would show the last item's text.
                model: panel.shown ? panel.fields.map(f => f.concat([panel.key])) : []
                RowLayout {
                    required property var modelData
                    width: column.width
                    spacing: 8
                    Text { Layout.preferredWidth: 90; text: modelData[1]; color: Style.textDim; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
                    PTextField {
                        objectName: "metadataField_" + modelData[0]
                        Layout.fillWidth: true
                        text: panel.values[modelData[0]] || ""
                        onEditingFinished: if (text !== (panel.values[modelData[0]] || "")) projectPanel.setMetadata(panel.key, modelData[0], text.trim())
                    }
                }
            }
        }
    }
}
