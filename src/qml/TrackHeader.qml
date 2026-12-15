import QtQuick
import QtQuick.Layouts
Rectangle {
    id: header
    property var track: ({})
    property int baseHeight: 36
    property Item panel: null
    property int row: -1
    readonly property bool isTarget: track.index === (track.video ? timeline.videoTarget : timeline.audioTarget)
    readonly property bool targeted: timeline.targetedTracks.indexOf(track.index) >= 0
    readonly property bool patched: track.video ? timeline.videoPatched : timeline.audioPatched
    readonly property var buttons: (track.video ? prefs.timelineVideoHeader : prefs.timelineAudioHeader) || []
    readonly property bool expanded: height >= baseHeight * 1.6
    readonly property bool nameRowFits: expanded && height >= baseHeight + 26
    readonly property bool knobRowFits: expanded && height >= baseHeight + 26 + 4 + 18 + 2
    readonly property bool inline: !knobRowFits && width >= 280
    readonly property string keyframeMode: track.keyframes || ""
    color: Style.panelAlt
    Behavior on height { enabled: prefs.timelineAnimateHeights && !(header.panel && header.panel.resizingRow === header.row); NumberAnimation { duration: Style.motion(120); easing.type: Easing.OutCubic } }
    function kindNumber(t) { return parseInt((t.name || "").slice(1)) || 1 }
    function trackOfKind(video, n) {
        if (!panel) return null
        for (const t of panel.tracks)
            if (t.video === video && kindNumber(t) === n) return t
        return null
    }
    function shiftPatches(delta) {
        if (!delta) return
        for (const video of [true, false]) {
            const from = timeline.tracks.find(t => t.index === (video ? timeline.videoTarget : timeline.audioTarget))
            if (!from) continue
            const to = trackOfKind(video, kindNumber(from) + delta)
            if (to) {
                const was = timeline.targetedTracks.indexOf(from.index) >= 0
                timeline.setTarget(to.index)
                if (!was) timeline.setTargeted(video, false)
            }
        }
    }
    function paintPatch(t, on, visited) {
        if (visited[t.index]) return
        visited[t.index] = true
        if (on) {
            timeline.setTarget(t.index)
            if (t.video) timeline.videoPatched = true
            else timeline.audioPatched = true
        } else if (t.index === (t.video ? timeline.videoTarget : timeline.audioTarget)) {
            if (t.video) timeline.videoPatched = false
            else timeline.audioPatched = false
        }
    }
    function paintGap(t, gap, visited) {
        const key = t.video ? "v" : "a"
        if (visited[key]) return
        visited[key] = true
        if (t.video) timeline.videoPatched = !gap
        else timeline.audioPatched = !gap
    }
    function clipHere() { return timeline.clipAt(track.index, program.position) }
    function bandIndex(id) {
        const b = timeline.bandOf(id)
        return b.effect !== undefined ? b.effect : -1
    }
    readonly property string autoKey: keyframeMode === "trackPan" ? "pan" : "volume"
    function goToKey(forward) {
        if (keyframeMode === "track" || keyframeMode === "trackPan") {
            const keys = timeline.trackAutomationKeys(track.index, autoKey)
            const now = program.position
            let best = -1
            for (const k of keys) {
                const f = Math.round(k.frame)
                if (forward ? f > now && (best < 0 || f < best) : f < now && f > best) best = f
            }
            if (best >= 0) program.seek(best)
            return
        }
        const id = clipHere()
        const from = id ? program.position : -1
        let target = id
        if (!id) {
            const frame = forward ? timeline.nextEdit(program.position) : timeline.previousEdit(program.position)
            target = timeline.clipAt(track.index, forward ? frame : Math.max(0, frame - 1))
        }
        if (!target) return
        const next = timeline.nextKey(target, id ? from : (forward ? -1 : 1e12), forward)
        if (next !== from && next >= 0) program.seek(next)
    }
    function toggleKey() {
        if (keyframeMode === "track" || keyframeMode === "trackPan") {
            const keys = timeline.trackAutomationKeys(track.index, autoKey)
            const here = keys.find(k => Math.abs(k.frame - program.position) < 0.5)
            if (here)
                timeline.removeTrackAutomationKey(track.index, autoKey, here.frame)
            else
                timeline.writeTrackAutomation(track.index, autoKey, autoKey === "pan" ? (track.pan || 0) : (track.volume || 0), program.position)
            return
        }
        const id = clipHere()
        const index = id ? bandIndex(id) : -1
        if (index < 0) return
        timeline.toggleKey(id, index, timeline.bandOf(id).key, program.position)
    }
    function editName() { nameField.edit() }
    MouseArea {
        anchors.fill: parent; acceptedButtons: Qt.LeftButton | Qt.RightButton
        onPressed: (event) => { if (event.button === Qt.RightButton && header.panel) header.panel.openTrackMenu(header) }
        onDoubleClicked: (event) => {
            if (event.button === Qt.LeftButton)
                timeline.setTrackHeight(header.track.index, header.track.height > 0 ? 0 : Math.round(header.baseHeight * 2.4))
        }
        onWheel: (wheel) => {
            const alt = (wheel.modifiers & Qt.AltModifier) !== 0, shift = (wheel.modifiers & Qt.ShiftModifier) !== 0
            if (!alt && !shift) {
                wheel.accepted = false
                return
            }
            const turn = wheel.angleDelta.y || wheel.angleDelta.x || wheel.pixelDelta.y || wheel.pixelDelta.x
            const step = Math.pow(1.15, Math.max(-2, Math.min(2, turn / 120)))
            const h = Math.round(Math.max(22, Math.min(400, header.height * step)))
            if (shift && !alt)
                timeline.setTrackHeights(header.track.video ? 0 : 1, h)
            else
                timeline.setTrackHeight(header.track.index, h)
        }
    }
    MouseArea {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 5; z: 5; cursorShape: Qt.SizeVerCursor; preventStealing: true; hoverEnabled: true
        property real startY
        property real startHeight
        onPressed: (event) => {
            startY = mapToItem(null, event.x, event.y).y
            startHeight = header.height
            if (header.panel) {
                header.panel.resizingHeight = startHeight
                header.panel.resizingRow = header.row
            }
        }
        onPositionChanged: (event) => {
            if (pressed && header.panel)
                header.panel.resizingHeight = Math.max(22, Math.min(400, Math.round(startHeight + mapToItem(null, event.x, event.y).y - startY)))
        }
        onReleased: {
            if (!header.panel) return
            const height = header.panel.resizingHeight
            header.panel.resizingRow = -1
            timeline.setTrackHeight(header.track.index, Math.abs(height - header.baseHeight) < 3 ? 0 : height)
        }
        onCanceled: if (header.panel) header.panel.resizingRow = -1
        onDoubleClicked: timeline.setTrackHeight(header.track.index, 0)
    }
    Rectangle {
        objectName: "frozenBadge"; visible: header.track.frozen === true; anchors.right: parent.right; anchors.rightMargin: 3; anchors.bottom: parent.bottom
        anchors.bottomMargin: 2; z: 5; width: frozenText.implicitWidth + 8; height: 13; radius: 3; color: Qt.alpha(Style.accent, 0.85)
        Text { id: frozenText; anchors.centerIn: parent; text: qsTr("Frozen"); color: "white"; font.pixelSize: Style.small - 2 }
    }
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
    readonly property color cellBlue: Style.light ? Qt.lighter(Style.accent, 1.05) : "#2f68d8"
    readonly property real cellHeight: Math.min(20, Math.max(16, height - 6))
    readonly property bool lockFirst: { const i = buttons.indexOf("lock"); return i >= 0 && i <= 1 }
    Row {
        id: cells; x: 4; y: Math.max(2, Math.round(Math.min(header.baseHeight, header.height) / 2 - 3 - header.cellHeight / 2)); spacing: 3
        Rectangle {
            id: patchCell; objectName: "patch"; Accessible.role: Accessible.Button; Accessible.name: qsTr("Source Patch"); width: 24; height: header.cellHeight
            radius: 4; color: header.isTarget && header.patched ? header.cellBlue : targetMouse.containsMouse ? Style.hover : "transparent"
            border.width: header.isTarget && !header.patched ? 1 : 0; border.color: header.cellBlue
            Text {
                anchors.centerIn: parent; visible: header.isTarget; text: (header.track.video ? "V" : "A") + (header.track.name || "").slice(1)
                color: header.patched ? "white" : Style.textDim; font.family: Style.font; font.pixelSize: Style.body
            }
            MouseArea {
                id: targetMouse; anchors.fill: parent; hoverEnabled: true; preventStealing: true
                property real pressY
                property int mode: 0
                property bool paint
                property var visited: ({})
                onPressed: (event) => {
                    pressY = mapToItem(header.parent, 0, event.y).y
                    visited = ({})
                    const ctrl = event.modifiers & Qt.ControlModifier
                    mode = ctrl && (event.modifiers & Qt.AltModifier) ? 2 : ctrl ? 1 : 0
                    if (mode === 1) {
                        paint = !(header.isTarget && header.patched)
                        header.paintPatch(header.track, paint, visited)
                    } else if (mode === 2) {
                        paint = header.patched
                        header.paintGap(header.track, paint, visited)
                    }
                }
                onPositionChanged: (event) => {
                    if (!pressed || mode === 0 || !header.panel) return
                    const t = header.panel.tracks[header.panel.rowAt(mapToItem(header.parent, 0, event.y).y)]
                    if (!t) return
                    if (mode === 1) header.paintPatch(t, paint, visited)
                    else header.paintGap(t, paint, visited)
                }
                onReleased: (event) => {
                    if (mode !== 0) return
                    const y = mapToItem(header.parent, 0, event.y).y
                    if (Math.abs(y - pressY) > 6 && header.panel) {
                        const t = header.panel.tracks[header.panel.rowAt(y)]
                        if (t && t.video === header.track.video) {
                            if (event.modifiers & Qt.ShiftModifier)
                                header.shiftPatches(header.kindNumber(t) - header.kindNumber(header.track))
                            else
                                timeline.setTarget(t.index)
                        }
                        return
                    }
                    if (event.modifiers & Qt.AltModifier) {
                        if (header.track.video) timeline.videoPatched = !timeline.videoPatched
                        else timeline.audioPatched = !timeline.audioPatched
                    } else if (header.isTarget) {
                        if (header.track.video) timeline.videoPatched = !timeline.videoPatched
                        else timeline.audioPatched = !timeline.audioPatched
                    } else {
                        timeline.setTarget(header.track.index)
                        if (header.track.video) timeline.videoPatched = true
                        else timeline.audioPatched = true
                    }
                }
            }
            PTip { visible: targetMouse.containsMouse; text: qsTr("Source patching: Insert and Overwrite land here. Click to switch off, Alt-click to leave a gap, drag to another track, Shift-drag to move video and audio together, Ctrl-drag to switch tracks on or off, Ctrl+Alt-drag to toggle the gap") }
        }
        Loader { y: (header.cellHeight - height) / 2; active: header.lockFirst; sourceComponent: lockButton }
        Rectangle {
            id: targetCell; width: 24; height: header.cellHeight; radius: 4; objectName: "target"; Accessible.role: Accessible.Button
            Accessible.name: qsTr("Target Track %1").arg(header.track.name || "")
            color: header.targeted ? header.cellBlue : targetCellMouse.containsMouse ? Style.hover : "transparent"
            Text {
                anchors.centerIn: parent; text: header.track.name || ""; color: header.targeted ? "white" : Style.text; font.family: Style.font
                font.pixelSize: Style.body
            }
            MouseArea {
                id: targetCellMouse; anchors.fill: parent; hoverEnabled: true; preventStealing: true
                property bool paint
                property bool sweeping
                property var visited: ({})
                onPressed: (event) => {
                    sweeping = (event.modifiers & Qt.ControlModifier) !== 0
                    paint = !header.targeted
                    visited = ({})
                    if (sweeping) {
                        visited[header.track.index] = true
                        timeline.setTrackTargeted(header.track.index, paint)
                    }
                }
                onPositionChanged: (event) => {
                    if (!pressed || !sweeping || !header.panel) return
                    const t = header.panel.tracks[header.panel.rowAt(mapToItem(header.parent, 0, event.y).y)]
                    if (t && !visited[t.index]) {
                        visited[t.index] = true
                        timeline.setTrackTargeted(t.index, paint)
                    }
                }
                onClicked: {
                    if (!sweeping) timeline.setTrackTargeted(header.track.index, paint)
                }
            }
            PTip { visible: targetCellMouse.containsMouse; text: qsTr("Track targeting: Paste, Match Frame and Up/Down edits use the lit tracks. Click to toggle, Ctrl-drag to switch several") }
        }
    }
    RowLayout {
        id: topRow
        anchors { left: cells.right; right: parent.right; top: parent.top }
        height: Math.min(parent.height, header.baseHeight); anchors.leftMargin: 3; anchors.rightMargin: 4; spacing: 2
        Repeater {
            model: header.buttons
            delegate: Loader {
                required property string modelData
                Layout.preferredWidth: item ? item.implicitWidth : 0; Layout.fillWidth: modelData === "name"; Layout.preferredHeight: 24; visible: item !== null
                sourceComponent: ({
                    syncLock: syncLockButton, lock: header.lockFirst ? null : lockButton, output: outputButton, mute: muteButton, solo: soloButton,
                    voiceOver: voiceOverButton, keyframes: header.expanded ? keyframesButton : null,
                    prevKey: header.expanded ? prevKeyButton : null, addKey: header.expanded ? addKeyButton : null,
                    nextKey: header.expanded ? nextKeyButton : null, name: nameLabel, volume: header.inline ? volumeKnob : null,
                    pan: header.inline ? panKnob : null, meter: header.inline ? meterBar : null
                })[modelData] || null
            }
        }
        Rectangle {
            objectName: "trackTypeBadge"
            readonly property string kind: header.track.kind || ""
            readonly property string tag: kind === "mono" ? "M" : kind === "5.1" ? "5.1" : kind === "adaptive" ? "AD" : "ST"
            visible: header.track.video === false; Layout.preferredWidth: badgeText.implicitWidth + 8; Layout.preferredHeight: 14; Layout.alignment: Qt.AlignVCenter
            radius: 3; color: "transparent"; border.color: kind === "5.1" ? Style.accent : Style.edge(0.3)
            Text {
                id: badgeText; anchors.centerIn: parent; text: parent.tag; color: parent.kind === "5.1" ? Style.accent : Style.textDim; font.family: Style.font
                font.pixelSize: Style.small - 1; font.weight: Font.DemiBold
            }
            MouseArea { id: badgeMouse; anchors.fill: parent; hoverEnabled: true }
            PTip {
                visible: badgeMouse.containsMouse; text: parent.kind === "mono" ? qsTr("Mono track") : parent.kind === "5.1" ? qsTr("5.1 track")
                      : parent.kind === "adaptive" ? qsTr("Adaptive track") : qsTr("Standard track (stereo and mono clips)")
            }
        }
        Item { Layout.fillWidth: header.buttons.indexOf("name") < 0; Layout.preferredHeight: 1 }
    }
    ColumnLayout {
        visible: header.expanded
        anchors { left: cells.right; right: parent.right; top: topRow.bottom; leftMargin: 6; rightMargin: 6 }
        spacing: 4
        RowLayout {
            Layout.fillWidth: true; visible: header.nameRowFits; spacing: 6
        TextInput {
            id: nameField; Layout.fillWidth: true; text: header.track.label || ""; color: activeFocus ? Style.strong : Style.text; font.family: Style.font
            font.pixelSize: Style.body + 1; selectByMouse: true; readOnly: !activeFocus
            property bool editWanted: false
            function edit() {
                if (!header.nameRowFits) {
                    editWanted = true
                    timeline.setTrackHeight(header.track.index, Math.round(header.baseHeight * 2.4))
                    return
                }
                forceActiveFocus()
                selectAll()
            }
            onVisibleChanged: if (visible && editWanted) { editWanted = false; forceActiveFocus(); selectAll() }
            property bool cancelled: false
            function commit() {
                const name = text.trim()
                if (name !== "" && name !== (header.track.label || ""))
                    timeline.setTrackFlag(header.track.index, "name", name)
                else
                    text = Qt.binding(() => header.track.label || "")
            }
            onAccepted: {
                cancelled = true
                commit()
                if (header.panel) header.panel.forceActiveFocus()
            }
            Keys.onEscapePressed: { cancelled = true; text = Qt.binding(() => header.track.label || ""); if (header.panel) header.panel.forceActiveFocus() }
            onActiveFocusChanged: {
                if (activeFocus) {
                    cancelled = false
                    return
                }
                if (!cancelled) commit()
                text = Qt.binding(() => header.track.label || "")
            }
            MouseArea { anchors.fill: parent; enabled: !nameField.activeFocus; onDoubleClicked: nameField.edit() }
        }
        Text {
            objectName: "descriptionTag"; visible: header.track.description === true; text: qsTr("AD"); color: Style.textDim; font.pixelSize: Style.small
            font.bold: true; renderType: Text.NativeRendering; Accessible.name: qsTr("Audio description track")
        }
        Rectangle {
            id: armButton; objectName: "recordArm"; visible: header.track.video === false
            readonly property bool armed: voiceOver.armedTrack === header.track.index
            Layout.preferredWidth: 26; Layout.preferredHeight: 24; radius: 5
            color: armed ? (armMouse.containsMouse ? Qt.lighter(Style.danger, 1.1) : Style.danger) : armMouse.containsMouse ? Style.hover : Style.raised
            Accessible.role: Accessible.Button; Accessible.name: qsTr("Arm for Voice-over Recording"); Accessible.checkable: true; Accessible.checked: armed
            Text { anchors.centerIn: parent; text: "R"; color: armButton.armed ? "white" : Style.text; font.family: Style.font; font.pixelSize: Style.body }
            MouseArea { id: armMouse; anchors.fill: parent; hoverEnabled: true; onClicked: voiceOver.armedTrack = armButton.armed ? -1 : header.track.index }
            PTip { visible: armMouse.containsMouse; text: qsTr("Enable Track for Recording") }
        }
        }
        RowLayout {
            visible: header.track.video === false && header.knobRowFits; spacing: 8
            Loader { active: parent.visible && header.buttons.indexOf("volume") >= 0; sourceComponent: volumeKnob }
            Loader { active: parent.visible && header.buttons.indexOf("pan") >= 0; sourceComponent: panKnob }
            Loader { Layout.fillWidth: true; active: parent.visible && header.buttons.indexOf("meter") >= 0; sourceComponent: meterBar }
        }
    }
    component TrackToggle: Item {
        id: chip
        property string letter
        property bool on: false
        property color onColor: Style.accent
        property string tip
        property int clickModifiers: 0
        signal clicked()
        implicitWidth: 22; implicitHeight: 24
        Rectangle {
            anchors.centerIn: parent; width: 18; height: 17; radius: 3; color: chip.on ? chip.onColor : chipMouse.containsMouse ? Style.hover : "transparent"
            border.width: 0
            Text {
                anchors.centerIn: parent; text: chip.letter; color: chip.on ? "#151515" : chipMouse.containsMouse ? Style.strong : Style.textDim
                font.family: Style.font; font.pixelSize: Style.small; font.bold: true
            }
        }
        MouseArea {
            id: chipMouse; anchors.fill: parent; hoverEnabled: true
            onClicked: (event) => { chip.clickModifiers = event.modifiers; chip.clicked() }
        }
        PTip { visible: chipMouse.containsMouse && chip.tip !== ""; text: chip.tip }
        activeFocusOnTab: true; Accessible.role: Accessible.Button; Accessible.name: chip.tip !== "" ? chip.tip : chip.letter; Accessible.checkable: true
        Accessible.checked: chip.on
        Accessible.onPressAction: { chip.clickModifiers = 0; chip.clicked() }
        Keys.onSpacePressed: { chip.clickModifiers = 0; chip.clicked() }
        Rectangle { anchors.centerIn: parent; width: 20; height: 19; radius: 4; color: "transparent"; border.color: Style.accent; visible: chip.activeFocus }
    }
    Component {
        id: syncLockButton
        IconButton {
            objectName: "syncLock"; icon: "syncLock"; iconSize: 15; implicitWidth: 24; tint: header.track.syncLock !== false ? Style.text : Style.textFaint
            opacity: header.track.syncLock !== false ? 1 : 0.6
            tip: qsTr("Toggle Sync Lock (Shift-click: every %1 track)").arg(header.track.video ? qsTr("video") : qsTr("audio"))
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setSyncLockAll(header.track.video, header.track.syncLock === false)
                else
                    timeline.setTrackFlag(header.track.index, "syncLock", header.track.syncLock === false)
            }
        }
    }
    Component {
        id: lockButton
        IconButton {
            icon: header.track.locked ? "lock" : "unlock"; iconSize: 15; implicitWidth: 24; tint: header.track.locked ? Style.accent : Style.text
            tip: qsTr("Toggle Track Lock")
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setFlagAll(header.track.video, "locked", !header.track.locked)
                else
                    timeline.setTrackFlag(header.track.index, "locked", !header.track.locked)
            }
        }
    }
    Component {
        id: outputButton
        IconButton {
            icon: header.track.hidden ? "eyeOff" : "eye"; iconSize: 17; implicitWidth: 24; tint: header.track.hidden ? Style.danger : Style.text
            tip: qsTr("Toggle Track Output (Shift-click: every video track)")
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setFlagAll(true, "hidden", !header.track.hidden)
                else
                    timeline.setTrackFlag(header.track.index, "hidden", !header.track.hidden)
            }
        }
    }
    Component {
        id: muteButton
        TrackToggle {
            objectName: "muteButton"; letter: "M"; on: header.track.muted === true
            onColor: Style.mute
            tip: qsTr("Mute Track (Shift-click: every audio track)")
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setFlagAll(false, "muted", !header.track.muted)
                else
                    timeline.setTrackFlag(header.track.index, "muted", !header.track.muted)
            }
        }
    }
    Component {
        id: soloButton
        TrackToggle {
            objectName: "soloButton"; letter: "S"; on: header.track.solo === true
            onColor: Style.solo
            tip: qsTr("Solo Track (Shift-click: every audio track)")
            onClicked: {
                if (clickModifiers & Qt.ShiftModifier)
                    timeline.setFlagAll(false, "solo", !header.track.solo)
                else
                    timeline.setTrackFlag(header.track.index, "solo", !header.track.solo)
            }
        }
    }
    Component {
        id: voiceOverButton
        IconButton {
            id: voiceOverRecord; objectName: "voiceOverButton"
            readonly property var recorder: Ui.voiceOverRecorder
            readonly property int target: voiceOver.armedTrack >= 0 ? voiceOver.armedTrack : header.track.index
            readonly property bool live: voiceOver.recording && voiceOver.track === header.track.index
            readonly property bool counting: !!recorder && recorder.waiting && recorder.pendingTrack === header.track.index
            readonly property bool asking: !!recorder && recorder.asking && recorder.askingTrack === header.track.index
            icon: live || counting ? "stop" : "mic"; iconSize: live || counting ? 13 : 15; implicitWidth: 22
            tint: live || counting ? Style.danger : asking ? "#e0a030" : Style.text; opacity: live ? 0.55 + 0.45 * pulse.value : 1
            tip: live ? qsTr("Stop Voice-over Recording")
                 : counting ? qsTr("Cancel Voice-over Recording")
                 : asking ? qsTr("Waiting for microphone access (click to cancel)")
                 : qsTr("Voice-over Record (right-click for Voice-Over Record Settings)")
            QtObject { id: pulse; property real value: 1 }
            SequentialAnimation {
                running: voiceOverRecord.live; loops: Animation.Infinite
                onStopped: pulse.value = 1
                NumberAnimation { target: pulse; property: "value"; to: 0; duration: 500; easing.type: Easing.InOutSine }
                NumberAnimation { target: pulse; property: "value"; to: 1; duration: 500; easing.type: Easing.InOutSine }
            }
            onClicked: if (recorder) recorder.toggle(target)
            onRightClicked: if (Ui.voiceOverSettings) Ui.voiceOverSettings.open()
        }
    }
    Component {
        id: keyframesButton
        IconButton {
            icon: "keyframe"; iconSize: 15; implicitWidth: 22; checked: header.keyframeMode !== "none"; tip: qsTr("Show Keyframes: clip, track or none")
            onClicked: if (header.panel) header.panel.openTrackKeyframeMenu(header)
        }
    }
    Component {
        id: prevKeyButton
        IconButton { icon: "chevronLeft"; iconSize: 13; implicitWidth: 18; tip: qsTr("Go to Previous Keyframe"); onClicked: header.goToKey(false) }
    }
    Component {
        id: addKeyButton
        IconButton { icon: "keyframeOutline"; iconSize: 12; implicitWidth: 18; tip: qsTr("Add-Remove Keyframe"); onClicked: header.toggleKey() }
    }
    Component {
        id: nextKeyButton
        IconButton { icon: "chevronRight"; iconSize: 13; implicitWidth: 18; tip: qsTr("Go to Next Keyframe"); onClicked: header.goToKey(true) }
    }
    Component {
        id: nameLabel
        Item {
            implicitWidth: 30; implicitHeight: 20
            Text {
                anchors.fill: parent; horizontalAlignment: Text.AlignRight; verticalAlignment: Text.AlignVCenter; text: ""; visible: false; color: Style.textDim
                font.pixelSize: Style.small; elide: Text.ElideRight
            }
            MouseArea { anchors.fill: parent; onDoubleClicked: if (!header.nameRowFits) nameField.edit() }
        }
    }
    Component {
        id: volumeKnob
        HeaderKnob {
            label: qsTr("Volume"); from: -96; to: 15; neutral: 0; value: header.track.volume || 0; text: (value <= -96 ? "-∞" : Number(value).toFixed(1)) + " dB"
            onEdited: (v) => timeline.setTrackFlag(header.track.index, "volume", v)
        }
    }
    Component {
        id: panKnob
        HeaderKnob {
            label: qsTr("Pan"); from: -100; to: 100; neutral: 0; value: header.track.pan || 0
            text: value === 0 ? qsTr("C") : value < 0 ? qsTr("L%1").arg(Math.abs(Math.round(value))) : qsTr("R%1").arg(Math.abs(Math.round(value)))
            onEdited: (v) => timeline.setTrackFlag(header.track.index, "pan", Math.round(v))
        }
    }
    Component {
        id: meterBar
        Item {
            implicitWidth: 34; implicitHeight: 8
            readonly property real level: voiceOver.armedTrack === header.track.index ? voiceOver.level : (program.trackLevels, program.trackLevel(header.track.index))
            readonly property real fraction: level <= 0 ? 0 : Math.max(0, Math.min(1, 1 + 20 * Math.log10(level) / prefs.audioMeterRange))
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 6; color: Style.gray(0.078); border.color: Style.edge(0.165) }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter; x: 1; width: Math.max(0, (parent.width - 2) * parent.fraction); height: 4
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "#2fae4f" }
                    GradientStop { position: 0.8; color: "#d8c23a" }
                    GradientStop { position: 1; color: "#d23c2c" }
                }
            }
        }
    }
}
