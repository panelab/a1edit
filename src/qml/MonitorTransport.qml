import QtQuick
import QtQuick.Layouts

// A monitor's transport row, laid out from Preferences so the Button Editor
// can change it: each entry is a button id, or "spacer" for a gap. The "+"
// at the right opens the Button Editor, as in Premiere.
RowLayout {
    id: transport
    required property Item host
    readonly property string prefKey: host.isSource ? "monitorSourceButtons" : "monitorProgramButtons"
    readonly property var layout: prefs[prefKey] || []
    spacing: 2

    // Every button a monitor can carry. `where` limits a button to one
    // monitor; `command` runs through the registry after the monitor takes
    // the keyboard, so Mark In on the Source monitor marks the source clip.
    readonly property var catalog: [
        { id: "addMarker", icon: "addMarker", command: "markers.add" },
        { id: "markIn", icon: "markIn", command: "markers.in" },
        { id: "markOut", icon: "markOut", command: "markers.out" },
        { id: "markClip", icon: "markClip", command: "markers.clip", where: "program" },
        { id: "clearIn", icon: "clearIn", command: "markers.clearIn" },
        { id: "clearOut", icon: "clearOut", command: "markers.clearOut" },
        { id: "goIn", icon: "goIn", command: "markers.goIn" },
        { id: "goOut", icon: "goOut", command: "markers.goOut" },
        { id: "previousMarker", icon: "prevMarker", command: "markers.previous", where: "program" },
        { id: "nextMarker", icon: "nextMarker", command: "markers.next", where: "program" },
        { id: "previousEdit", icon: "toStart", command: "play.previousEdit", where: "program" },
        { id: "nextEdit", icon: "toEnd", command: "play.nextEdit", where: "program" },
        { id: "shuttleLeft", icon: "shuttleLeft", command: "play.shuttleLeft" },
        { id: "stepBack", icon: "stepBack", command: "play.stepBack" },
        { id: "play", icon: "play", command: "play.toggle" },
        { id: "stepForward", icon: "stepForward", command: "play.stepForward" },
        { id: "shuttleRight", icon: "shuttleRight", command: "play.shuttleRight" },
        { id: "playInToOut", icon: "playInOut", command: "play.inToOut" },
        { id: "playAround", icon: "playAround", command: "play.around" },
        { id: "loop", icon: "loop", label: qsTr("Loop Playback") },
        { id: "insert", icon: "insert", command: "clip.insert", where: "source" },
        { id: "overwrite", icon: "overwrite", command: "clip.overwrite", where: "source" },
        { id: "lift", icon: "lift", command: "sequence.lift", where: "program" },
        { id: "extract", icon: "extract", command: "sequence.extract", where: "program" },
        { id: "exportFrame", icon: "camera", command: "file.exportFrame", where: "program" },
        { id: "safe", icon: "safe", command: "view.safeMargins" },
        { id: "proxy", icon: "proxy", label: qsTr("Toggle Proxies") },
        { id: "comparison", icon: "compare", command: "view.comparison", where: "program" },
        { id: "multicam", icon: "multicam", command: "multicam.view", where: "program" },
        { id: "trimMode", icon: "trim", command: "sequence.trimMode", where: "program" },
        { id: "rulers", icon: "ruler", command: "view.rulers", where: "program" },
        // Color Monitor (Color Mode): effects off with color management on,
        // the playback sound off, a Color Reference marker, the comparison.
        { id: "fxMute", icon: "fx", label: qsTr("Global FX Mute"), where: "program" },
        { id: "audioMute", icon: "speakerMuted", label: qsTr("Mute Audio") },
        { id: "colorReference", icon: "marker", command: "markers.addColorReference", where: "program" },
        { id: "colorCompare", icon: "colorControls", command: "view.colorComparison", where: "program" },
        { id: "colorSolo", icon: "eye", label: qsTr("Solo (only the current clip)"), where: "program" },
        { id: "colorClipMode", icon: "clipBars", label: qsTr("Clip Mode (ruler and loop on the current clip)"), where: "program" }
    ]
    function find(id) { return catalog.find(b => b.id === id) || null }
    function allowed(button) { return button !== null && (!button.where || button.where === host.role) }
    function label(button) { return button.label || Ui.commandLabel(button.command) }
    // On or off for the buttons that toggle something.
    function checked(id) {
        switch (id) {
        case "loop": return host.player.loop
        case "proxy": return host.player.useProxies
        case "safe": return Ui.safeMargins
        case "comparison": return Ui.comparisonView
        case "multicam": return Ui.multicamView
        case "trimMode": return Ui.trimMode
        case "rulers": return prefs.programRulers === true
        case "fxMute": return host.player.fxMute
        case "audioMute": return prefs.playbackMonitorMute === true
        case "colorCompare": return host.player.compare && Ui.compareSource !== ""
        case "colorSolo": return prefs.colorSolo === true
        case "colorClipMode": return prefs.colorClipMode === true
        }
        return false
    }
    // The buttons that toggle (checked() knows them): checkable in the
    // overflow menu whether on or off.
    readonly property var toggles: ["loop", "proxy", "safe", "comparison", "multicam", "trimMode", "rulers", "fxMute", "audioMute",
                                    "colorCompare", "colorSolo", "colorClipMode"]
    function isEnabled(id) {
        switch (id) {
        case "goIn": return host.markIn >= 0
        case "goOut": return host.markOut >= 0
        case "insert": case "overwrite": return !host.empty
        }
        return true
    }
    function trigger(button) {
        host.activate()
        if (button.id === "loop")
            host.player.loop = !host.player.loop
        else if (button.id === "proxy")
            host.player.useProxies = !host.player.useProxies
        else if (button.id === "fxMute")
            host.player.fxMute = !host.player.fxMute
        else if (button.id === "audioMute")
            prefs.set("playbackMonitorMute", !prefs.playbackMonitorMute)
        else if (button.id === "colorSolo" || button.id === "colorClipMode")
            prefs.set(button.id, !prefs[button.id])
        else
            Ui.run(button.command)
    }

    // Premiere's overflow: the buttons that don't fit the monitor's width
    // move into the >> menu, from the right end inward.
    readonly property int slotWidth: 30
    readonly property int spacerWidth: 12
    readonly property var shownIds: layout.filter(id => id === "spacer" || allowed(find(id)))
    readonly property int fitCount: {
        // Reserve space for the direct-manipulation button (Program),
        // source V/A stream toggles (Source), overflow chevron, Button Editor "+" (#115, #79).
        const reserved = (manipulation.visible ? 26 + spacing : 0) + (sourceStreamRow.visible ? sourceStreamRow.implicitWidth + spacing : 0) + 26 + spacing + 26 + spacing + 8
        const room = Math.max(0, width - reserved)
        let used = 0
        for (let i = 0; i < shownIds.length; ++i) {
            const w = shownIds[i] === "spacer" ? spacerWidth : slotWidth
            const next = used + (i > 0 ? spacing : 0) + w
            if (next > room)
                return i
            used = next
        }
        return shownIds.length
    }
    readonly property var overflow: shownIds.slice(fitCount).filter(id => id !== "spacer")

    // #79: Source Monitor V / A stream patch buttons for Insert (,) and Overwrite (.).
    Row {
        id: sourceStreamRow
        objectName: "sourceStreamButtons"
        visible: transport.host.isSource
        spacing: 2
        readonly property bool vOn: Ui.sourceStreamMode !== 2
        readonly property bool aOn: Ui.sourceStreamMode !== 1
        function toggleStream(isVideo) {
            if (isVideo) {
                if (vOn && aOn) Ui.sourceStreamMode = 2       // audio only
                else if (!vOn) Ui.sourceStreamMode = 0        // both
                else Ui.sourceStreamMode = 0                  // keep at least one
            } else {
                if (vOn && aOn) Ui.sourceStreamMode = 1       // video only
                else if (!aOn) Ui.sourceStreamMode = 0        // both
                else Ui.sourceStreamMode = 0
            }
        }
        IconButton {
            objectName: "sourcePatchVideo"
            chip: true
            text: "V"
            implicitWidth: 20
            implicitHeight: 22
            checked: sourceStreamRow.vOn
            tip: sourceStreamRow.vOn ? qsTr("Include Video on Insert/Overwrite (click for Audio Only)")
                                     : qsTr("Video Excluded (click to include Video)")
            onClicked: sourceStreamRow.toggleStream(true)
        }
        IconButton {
            objectName: "sourcePatchAudio"
            chip: true
            text: "A"
            implicitWidth: 20
            implicitHeight: 22
            checked: sourceStreamRow.aOn
            tip: sourceStreamRow.aOn ? qsTr("Include Audio on Insert/Overwrite (click for Video Only)")
                                     : qsTr("Audio Excluded (click to include Audio)")
            onClicked: sourceStreamRow.toggleStream(false)
        }
    }
    // Choose direct manipulation, as Premiere's Program Monitor has it at the
    // left of the row: what dragging the picked clip's picture does.
    IconButton {
        id: manipulation
        objectName: "directManipulation"
        visible: !transport.host.isSource
        icon: Ui.directManipulation === "crop" ? "crop" : "transformBox"
        iconSize: 15
        implicitWidth: 26
        implicitHeight: 28
        checked: manipulationMenu.opened
        tip: qsTr("Choose direct manipulation: %1").arg(Ui.directManipulation === "crop" ? qsTr("Crop") : qsTr("Transform"))
        onClicked: manipulationMenu.popup(this, 0, height)
        PMenu {
            id: manipulationMenu
            PMenuItem { text: qsTr("Choose direct manipulation"); enabled: false }
            PMenuItem {
                objectName: "manipulateTransform"
                iconName: "transformBox"
                text: qsTr("Transform")
                checkable: true
                checked: Ui.directManipulation === "transform"
                onTriggered: transport.host.chooseManipulation("transform")
            }
            PMenuItem {
                objectName: "manipulateCrop"
                iconName: "crop"
                text: qsTr("Crop")
                checkable: true
                checked: Ui.directManipulation === "crop"
                onTriggered: transport.host.chooseManipulation("crop")
            }
        }
    }
    Item { Layout.fillWidth: true }
    Repeater {
        model: transport.shownIds
        Item {
            id: slot
            required property string modelData
            required property int index
            readonly property var button: transport.find(modelData)
            readonly property bool spacer: modelData === "spacer"
            visible: index < transport.fitCount
            implicitWidth: visible ? (spacer ? transport.spacerWidth : transport.slotWidth) : 0
            Layout.preferredWidth: implicitWidth
            Layout.maximumWidth: implicitWidth
            implicitHeight: 28
            IconButton {
                anchors.fill: parent
                visible: !slot.spacer && slot.button !== null
                objectName: "transport-" + slot.modelData
                icon: slot.spacer || !slot.button ? "" : slot.modelData === "play" && transport.host.player.playing ? "pause" : slot.button.icon
                iconSize: slot.modelData === "play" ? 18 : 17
                tip: slot.button ? transport.label(slot.button) : ""
                shortcut: slot.button && slot.button.command ? (keymap.revision, keymap.shortcutText(slot.button.command)) : ""
                checked: transport.checked(slot.modelData)
                enabled: transport.isEnabled(slot.modelData)
                onClicked: if (slot.button) transport.trigger(slot.button)
            }
        }
    }
    Item { Layout.fillWidth: true }
    IconButton {
        objectName: "transportOverflow"
        visible: transport.overflow.length > 0
        icon: "chevronsRight"
        iconSize: 15
        implicitWidth: 26
        tip: qsTr("More Buttons")
        onClicked: overflowMenu.popup(this, 0, -overflowMenu.implicitHeight)
        PMenu {
            id: overflowMenu
            implicitWidth: 260
            Instantiator {
                model: transport.overflow
                onObjectAdded: (index, object) => overflowMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => overflowMenu.removeItem(object)
                delegate: PMenuItem {
                    readonly property var button: transport.find(modelData)
                    text: transport.label(button)
                    shortcut: button.command ? (keymap.revision, keymap.shortcutText(button.command)) : ""
                    checkable: transport.toggles.includes(modelData)
                    checked: transport.checked(modelData)
                    enabled: transport.isEnabled(modelData)
                    onTriggered: transport.trigger(button)
                }
            }
        }
    }
    IconButton {
        objectName: "buttonEditorButton"
        icon: "plus"
        iconSize: 16
        implicitWidth: 26
        tip: qsTr("Button Editor")
        onClicked: { transport.host.activate(); Ui.buttonEditorRequested(transport.host.role) }
    }
}
