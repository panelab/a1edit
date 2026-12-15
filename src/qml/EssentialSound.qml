import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
Item {
    id: panel
    readonly property var ids: { const s = timeline.selection; return s.filter(id => !timeline.clipIsVideo(id)) }
    property var first: ({})
    readonly property string type: first.soundType || ""
    property real measured: -70
    property bool stale: false
    function refresh() {
        if (!visible) {
            stale = true
            return
        }
        stale = false
        first = ids.length ? timeline.clip(ids[0], program.position) : ({})
    }
    onIdsChanged: { refresh(); measureTimer.restart() }
    Connections { target: timeline; function onLoudnessMatched(count) { measureTimer.restart() } }
    onVisibleChanged: if (visible) { if (stale) refresh(); measureTimer.restart() }
    Connections {
        target: timeline
        function onChanged() { panel.refresh() }
        function onLoudnessMeasured(id, lufs) { if (panel.ids.length && id === panel.ids[0]) panel.measured = lufs }
    }
    Timer {
        id: measureTimer; interval: 350
        onTriggered: {
            if (!panel.ids.length)
                panel.measured = -70
            else if (panel.visible) timeline.measureLoudnessLater(panel.ids[0])
        }
    }
    function fxIndex(clip, type) { return clip && clip.effects ? clip.effects.findIndex(e => e.type === type) : -1 }
    function fxOf(type) { const i = fxIndex(first, type); return i >= 0 ? first.effects[i] : null }
    function has(type) { return fxOf(type) !== null }
    function value(type, key, fallback) {
        const fx = fxOf(type)
        const p = fx ? fx.params.find(p => p.key === key) : null
        return p ? p.value : fallback
    }
    function ensure(type) {
        for (const id of ids)
            if (fxIndex(timeline.clip(id), type) < 0) timeline.addEffect([id], type)
    }
    function remove(type) {
        for (const id of ids) {
            const i = fxIndex(timeline.clip(id), type)
            if (i >= 0) timeline.removeEffect(id, i)
        }
    }
    function set(type, values) {
        ensure(type)
        for (const id of ids) {
            const clip = timeline.clip(id)
            const i = fxIndex(clip, type)
            if (i < 0) continue
            const at = Math.max(clip.start, Math.min(clip.start + clip.length - 1, program.position))
            for (const key in values) timeline.setParam(id, i, key, values[key], at)
        }
    }
    function toggle(type, on, values) { if (on) set(type, values); else remove(type) }
    function setType(kind) { timeline.setClipValue(ids, "soundType", kind) }
    readonly property var targets: ({ dialogue: -23, music: -25, sfx: -23, ambience: -28 })
    property var duckAgainst: ["dialogue"]
    readonly property var managed: ["denoise", "highpass", "dehummer", "deesser", "dereverb", "compressor", "eq", "reverb", "stereo"]
    readonly property var builtInPresets: [
        { name: qsTr("Balanced Male Voice"), type: "dialogue", fx: { highpass: { cutoff: 80 }, compressor: { threshold: -22, ratio: 3, makeup: 4 },
              eq: { low: 1, lowFrequency: 150, mid: 3.5, midFrequency: 2600, midQ: 1.2, high: 1, highFrequency: 8000 } } },
        { name: qsTr("Balanced Female Voice"), type: "dialogue", fx: { highpass: { cutoff: 120 }, compressor: { threshold: -22, ratio: 3, makeup: 4 },
              eq: { low: -1, lowFrequency: 180, mid: 3.5, midFrequency: 3200, midQ: 1.2, high: 1.5, highFrequency: 9000 } } },
        { name: qsTr("Clean Up Noisy Dialogue"), type: "dialogue", fx: { denoise: { amount: 60 }, highpass: { cutoff: 100 }, dehummer: { frequency: 1 } } },
        { name: qsTr("From Telephone"), type: "dialogue", fx: { eq: { low: -24, lowFrequency: 400, mid: 6, midFrequency: 1500, midQ: 0.7, high: -24, highFrequency: 3400 } } },
        { name: qsTr("From Inside"), type: "dialogue", fx: { reverb: { mix: 20, roomSize: 25, damping: 60 } } },
        { name: qsTr("Podcast Voice"), type: "dialogue", fx: { highpass: { cutoff: 90 }, deesser: { threshold: -30, reduction: 5 },
              compressor: { threshold: -24, ratio: 3.5, makeup: 5 },
              eq: { low: -4, lowFrequency: 150, mid: 3, midFrequency: 2500, midQ: 0.8, high: 2, highFrequency: 9000 } } },
        { name: qsTr("From Radio"), type: "dialogue", fx: { highpass: { cutoff: 250 }, compressor: { threshold: -20, ratio: 4, makeup: 4 },
              eq: { low: -10, lowFrequency: 250, mid: 4, midFrequency: 2000, midQ: 0.9, high: -6, highFrequency: 6000 } } },
        { name: qsTr("Underwater"), type: "dialogue", fx: { eq: { low: 4, lowFrequency: 200, mid: 2, midFrequency: 350, midQ: 0.7, high: -24, highFrequency: 700 },
              reverb: { mix: 35, roomSize: 55, damping: 95 } } },
        { name: qsTr("Background Music"), type: "music", fx: { eq: { low: 0, lowFrequency: 150, mid: -3, midFrequency: 2500, midQ: 0.8, high: 0, highFrequency: 8000 } } },
        { name: qsTr("Wide Ambience"), type: "ambience", fx: { stereo: { width: 160 } } },
        { name: qsTr("Large Room"), type: "ambience", fx: { reverb: { mix: 30, roomSize: 90, damping: 30 }, stereo: { width: 140 } } },
        { name: qsTr("Outdoor Effect"), type: "sfx", fx: { reverb: { mix: 15, roomSize: 40, damping: 85 } } },
        { name: qsTr("Underwater"), type: "sfx", fx: { eq: { low: 4, lowFrequency: 200, mid: 2, midFrequency: 350, midQ: 0.7, high: -24, highFrequency: 700 },
              reverb: { mix: 40, roomSize: 60, damping: 95 } } },
        { name: qsTr("Underwater"), type: "ambience", fx: { eq: { low: 3, lowFrequency: 200, mid: 0, midFrequency: 350, midQ: 0.7, high: -24, highFrequency: 700 },
              reverb: { mix: 45, roomSize: 70, damping: 95 }, stereo: { width: 120 } } },
        { name: qsTr("Large Room"), type: "dialogue", fx: { reverb: { mix: 25, roomSize: 90, damping: 30 } } }
    ]
    readonly property var userPresets: { try { return JSON.parse(prefs.soundPresets) } catch (e) { return [] } }
    readonly property var presets: builtInPresets.concat(userPresets).filter(p => p.type === type)
    function applyPreset(preset) {
        for (const fxType of managed)
            if (!(fxType in preset.fx)) remove(fxType)
        for (const fxType in preset.fx) set(fxType, preset.fx[fxType])
    }
    function capturePreset(name) {
        const fx = {}
        for (const fxType of managed) {
            const effect = fxOf(fxType)
            if (!effect) continue
            const values = {}
            for (const p of effect.params) values[p.key] = p.value
            fx[fxType] = values
        }
        const list = userPresets.filter(p => !(p.name === name && p.type === type))
        list.push({ name: name, type: type, fx: fx })
        prefs.set("soundPresets", JSON.stringify(list))
    }
    property int eqPreset: 0
    property real eqAmount: 5
    function eqValues(index, amount) {
        const v = Object.assign({}, eqPresets[index].v)
        for (const key of ["low", "mid", "high"]) v[key] = Math.round(v[key] * amount / 5 * 10) / 10
        return v
    }
    property real enhanceMix: 7
    property real enhanceReverb: 5.4
    property real enhanceVolume: 0
    readonly property bool enhanced: has("denoise") && has("dereverb") && has("highpass") && has("compressor") && has("eq")
    readonly property real shownMix: enhanced ? Math.max(0, Math.min(10, Math.round((value("denoise", "amount", 62) - 20) / 6 * 10) / 10)) : enhanceMix
    readonly property real shownReverb: enhanced ? Math.round(value("dereverb", "amount", 54) / 10 * 10) / 10 : enhanceReverb
    readonly property real shownVolume: enhanced ? Math.round((value("compressor", "makeup", 0) - Math.round(2 + 4 * shownMix / 10)) * 10) / 10 : enhanceVolume
    function enhance(mix, reverb, volume) {
        const m = Math.max(0, Math.min(10, mix)) / 10
        const r = reverb === undefined ? 1.5 + 5.5 * m : Math.max(0, Math.min(10, reverb))
        const v = volume === undefined ? 0 : Math.max(-12, Math.min(12, volume))
        enhanceMix = mix
        enhanceReverb = r
        enhanceVolume = v
        timeline.beginGesture()
        set("denoise", { amount: Math.round(20 + 60 * m) })
        set("dereverb", { amount: Math.round(r * 10) })
        set("highpass", { cutoff: Math.round(60 + 40 * m) })
        set("compressor", { threshold: Math.round(-14 - 12 * m), ratio: Math.round((2 + 2 * m) * 10) / 10, makeup: Math.round(2 + 4 * m) + v })
        set("eq", { low: -Math.round(2 * m * 10) / 10, lowFrequency: 150, mid: Math.round(3 * m * 10) / 10, midFrequency: 3000, midQ: 1,
                    high: Math.round(1.5 * m * 10) / 10, highFrequency: 8000 })
        timeline.endGesture()
    }
    component EnhanceRow: RowLayout {
        id: enhanceRow
        property string label
        property real from: 0
        property real to: 10
        property real shown: 0
        property string text
        signal movedTo(real value)
        x: 12; width: parent ? parent.width - 24 : 0; height: 26; spacing: 8
        Text { Layout.preferredWidth: 96; text: enhanceRow.label; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
        PSlider { Layout.fillWidth: true; from: enhanceRow.from; to: enhanceRow.to; value: enhanceRow.shown; onMoved: enhanceRow.movedTo(Math.round(value * 10) / 10) }
        Text { Layout.preferredWidth: 48; text: enhanceRow.text; color: Style.accent; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
    }
    function unenhance() {
        for (const type of ["denoise", "dereverb", "highpass", "compressor", "eq"]) remove(type)
    }
    property int remixSegments: 1
    property int remixVariation: 0
    property int remixVariations: 0
    property bool remixing: false
    Connections {
        target: timeline
        function onRemixFinished(ok, variations) {
            panel.remixing = false
            panel.remixVariations = variations
        }
    }
    function applyDuration(method, frames) {
        const clip = first
        if (!clip.clipId || frames <= 0 || frames === clip.length) return false
        if (method === 0) {
            remixing = true
            timeline.remixAsync(clip.clipId, frames, remixSegments, remixVariation)
            return true
        }
        timeline.setClipValue([clip.clipId], "maintainPitch", true)
        return timeline.setSpeed([clip.clipId], clip.length * (clip.speed || 1) / frames, !!clip.reverse, false)
    }
    function deletePreset(name) { prefs.set("soundPresets", JSON.stringify(userPresets.filter(p => !(p.name === name && p.type === type)))) }
    readonly property var eqPresets: [
        { name: qsTr("Subtle Voice Enhance"), v: { low: -2, lowFrequency: 120, mid: 2, midFrequency: 3000, midQ: 1, high: 1, highFrequency: 8000 } },
        { name: qsTr("Podcast Voice"), v: { low: -4, lowFrequency: 150, mid: 3, midFrequency: 2500, midQ: 0.8, high: 2, highFrequency: 9000 } },
        { name: qsTr("Warm Voice"), v: { low: 2, lowFrequency: 220, mid: -1, midFrequency: 1500, midQ: 1, high: -2, highFrequency: 7000 } },
        { name: qsTr("Telephone"), v: { low: -24, lowFrequency: 400, mid: 6, midFrequency: 1500, midQ: 0.7, high: -24, highFrequency: 3400 } },
        { name: qsTr("Radio"), v: { low: -10, lowFrequency: 250, mid: 4, midFrequency: 2000, midQ: 0.9, high: -6, highFrequency: 6000 } }
    ]
    readonly property var reverbPresets: [
        { name: qsTr("Small Room"), v: { roomSize: 25, damping: 60 } },
        { name: qsTr("Large Hall"), v: { roomSize: 90, damping: 30 } },
        { name: qsTr("Plate"), v: { roomSize: 60, damping: 10 } },
        { name: qsTr("Outside"), v: { roomSize: 40, damping: 85 } }
    ]
    component Section: Column {
        id: section
        property string title
        property bool open: true
        default property alias content: body.data
        width: parent ? parent.width : 0
        Rectangle {
            width: parent.width; height: 26; color: sectionMouse.containsMouse ? Style.hover : Style.panelAlt
            Icon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: section.open ? "chevronDown" : "chevronRight"; size: 9; color: Style.textDim }
            Text { x: 24; anchors.verticalCenter: parent.verticalCenter; text: section.title; color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
            MouseArea { id: sectionMouse; anchors.fill: parent; hoverEnabled: true; onClicked: section.open = !section.open }
        }
        Column { id: body; visible: section.open; width: parent.width; topPadding: 4; bottomPadding: 8; spacing: 2 }
    }
    component Amount: RowLayout {
        id: amount
        property string label
        property bool on: false
        property real value: 5
        signal toggled(bool on)
        signal moved(real value)
        x: 12; width: parent ? parent.width - 24 : 0; height: 26; spacing: 8
        PCheckBox { text: amount.label; source: () => amount.on; Layout.preferredWidth: 130; onToggled: amount.toggled(checked) }
        PSlider { Layout.fillWidth: true; enabled: amount.on; from: 0; to: 10; value: amount.value; onMoved: amount.moved(Math.round(value * 10) / 10) }
        Text {
            Layout.preferredWidth: 28; text: amount.value.toFixed(1); color: amount.on ? Style.accent : Style.textFaint; font.pixelSize: Style.small
            horizontalAlignment: Text.AlignRight
        }
    }
    Text {
        anchors.centerIn: parent; visible: panel.ids.length === 0; width: parent.width - 40; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
        text: qsTr("Select audio clips in the timeline to tag them as Dialogue, Music, SFX or Ambience."); color: Style.textFaint; font.pixelSize: Style.body
    }
    Flickable {
        WheelScroller {}
        anchors.fill: parent; visible: panel.ids.length > 0; clip: true; contentHeight: column.implicitHeight + 20; boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: PScrollBar {}
        Column {
            id: column; width: parent.width; spacing: 0
            Item {
                width: parent.width; height: panel.type === "" ? 210 : 64
                Column {
                    anchors.fill: parent; anchors.margins: 10; spacing: 6
                    Text {
                        text: panel.type === "" ? qsTr("Audio Type") : qsTr("%n clip(s) · %1", "", panel.ids.length).arg(
                                  { dialogue: qsTr("Dialogue"), music: qsTr("Music"), sfx: qsTr("SFX"), ambience: qsTr("Ambience") }[panel.type])
                        color: Style.textDim; font.pixelSize: Style.small
                    }
                    Repeater {
                        model: panel.type === "" ? [{ id: "dialogue", name: qsTr("Dialogue") }, { id: "music", name: qsTr("Music") },
                                                    { id: "sfx", name: qsTr("SFX") }, { id: "ambience", name: qsTr("Ambience") }] : []
                        PButton {
                            required property var modelData
                            width: parent.width; text: modelData.name
                            onClicked: panel.setType(modelData.id)
                        }
                    }
                    RowLayout {
                        visible: panel.type !== ""; width: parent.width; spacing: 6
                        PButton { text: qsTr("Clear Audio Type"); compact: true; onClicked: panel.setType("") }
                        PComboBox {
                            id: presetBox; objectName: "soundPreset"; Layout.fillWidth: true; Layout.preferredWidth: 80; Layout.minimumWidth: 60; boxed: true
                            displayText: qsTr("Preset")
                            model: panel.presets.map(p => p.name)
                            onActivated: (index) => panel.applyPreset(panel.presets[index])
                        }
                        IconButton {
                            objectName: "soundPresetSave"; icon: "save"; iconSize: 13; tip: qsTr("Save Preset")
                            onClicked: savePopup.open()
                            Popup {
                                id: savePopup; y: parent.height + 2; x: parent.width - width; width: 220; padding: 8
                                background: Rectangle { color: Style.panel; border.color: Style.border; radius: 4 }
                                onOpened: { presetName.text = ""; presetName.forceActiveFocus() }
                                PTextField {
                                    id: presetName; objectName: "soundPresetName"; width: parent.width; placeholderText: qsTr("Preset name")
                                    onAccepted: { if (text.trim() !== "") panel.capturePreset(text.trim()); savePopup.close() }
                                }
                            }
                        }
                    }
                }
            }
            Section {
                visible: panel.type !== ""; title: qsTr("Loudness")
                RowLayout {
                    x: 12; width: parent.width - 24; spacing: 8
                    PButton { text: qsTr("Auto-Match"); onClicked: timeline.matchLoudnessLater(panel.ids, panel.targets[panel.type]) }
                    Text {
                        Layout.fillWidth: true; text: qsTr("Target %1 LUFS · now %2 LUFS").arg(panel.targets[panel.type] || -23)
                              .arg(panel.measured <= -69 ? "-∞" : (panel.measured + panel.value("volume", "level", 0)).toFixed(1))
                        color: Style.textDim; font.pixelSize: Style.small; elide: Text.ElideRight
                    }
                }
            }
            Section {
                visible: panel.type === "dialogue"; title: qsTr("Enhance Speech")
                RowLayout {
                    x: 12; width: parent.width - 24; height: 28; spacing: 8
                    PButton {
                        objectName: "enhanceSpeech"; text: panel.enhanced ? qsTr("Enhanced") : qsTr("Enhance"); primary: panel.enhanced; compact: true
                        onClicked: panel.enhanced ? panel.unenhance() : panel.enhance(panel.enhanceMix, panel.enhanceReverb, panel.enhanceVolume)
                    }
                    Item { Layout.fillWidth: true }
                }
                EnhanceRow {
                    objectName: "enhanceMix"; label: qsTr("Enhancement"); from: 0; to: 10; shown: panel.shownMix; text: shown.toFixed(1)
                    onMovedTo: (v) => { panel.enhanceMix = v; if (panel.enhanced) panel.enhance(v, panel.shownReverb, panel.shownVolume) }
                }
                EnhanceRow {
                    objectName: "enhanceReverb"; label: qsTr("Reduce Reverb"); from: 0; to: 10; shown: panel.shownReverb; text: shown.toFixed(1)
                    onMovedTo: (v) => { panel.enhanceReverb = v; if (panel.enhanced) panel.enhance(panel.shownMix, v, panel.shownVolume) }
                }
                EnhanceRow {
                    objectName: "enhanceVolume"; label: qsTr("Dialogue Volume"); from: -12; to: 12; shown: panel.shownVolume
                    text: (shown > 0 ? "+" : "") + shown.toFixed(1) + " dB"
                    onMovedTo: (v) => { panel.enhanceVolume = v; if (panel.enhanced) panel.enhance(panel.shownMix, panel.shownReverb, v) }
                }
            }
            Section {
                visible: panel.type === "dialogue"; title: qsTr("Repair")
                Amount { label: qsTr("Reduce Noise"); on: panel.has("denoise"); value: panel.value("denoise", "amount", 40) / 10
                         onToggled: (on) => panel.toggle("denoise", on, { amount: 40 }); onMoved: (v) => panel.set("denoise", { amount: v * 10 }) }
                Amount { label: qsTr("Reduce Rumble"); on: panel.has("highpass"); value: (panel.value("highpass", "cutoff", 100) - 40) / 12
                         onToggled: (on) => panel.toggle("highpass", on, { cutoff: 100 }); onMoved: (v) => panel.set("highpass", { cutoff: 40 + v * 12 }) }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    PCheckBox {
                        text: qsTr("DeHum"); Layout.preferredWidth: 130
                        source: () => panel.has("dehummer")
                        onToggled: panel.toggle("dehummer", checked, { frequency: 1 })
                    }
                    PComboBox {
                        enabled: panel.has("dehummer"); Layout.fillWidth: true; boxed: true; model: [qsTr("50 Hz"), qsTr("60 Hz")]
                        currentIndex: panel.value("dehummer", "frequency", 1)
                        onActivated: (index) => panel.set("dehummer", { frequency: index })
                    }
                }
                Amount { label: qsTr("DeEss"); on: panel.has("deesser"); value: (-panel.value("deesser", "threshold", -30) - 20) / 3
                         onToggled: (on) => panel.toggle("deesser", on, { threshold: -35 }); onMoved: (v) => panel.set("deesser", { threshold: -20 - v * 3 }) }
                Amount { label: qsTr("Reduce Reverb"); on: panel.has("dereverb"); value: panel.value("dereverb", "amount", 40) / 10
                         onToggled: (on) => panel.toggle("dereverb", on, { amount: 40 }); onMoved: (v) => panel.set("dereverb", { amount: v * 10 }) }
            }
            Section {
                visible: panel.type === "dialogue"; title: qsTr("Clarity")
                Amount { label: qsTr("Dynamics"); on: panel.has("compressor"); value: (-panel.value("compressor", "threshold", -20) - 10) / 2.5
                         onToggled: (on) => panel.toggle("compressor", on, { threshold: -22, ratio: 3, makeup: 4 })
                         onMoved: (v) => panel.set("compressor", { threshold: -10 - v * 2.5, ratio: 2 + v * 0.4, makeup: v * 0.8 }) }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    PCheckBox { text: qsTr("EQ"); Layout.preferredWidth: 130; source: () => panel.has("eq"); onToggled: panel.toggle("eq", checked, panel.eqValues(panel.eqPreset, panel.eqAmount)) }
                    PComboBox {
                        enabled: panel.has("eq"); Layout.fillWidth: true; boxed: true
                        model: panel.eqPresets.map(p => p.name)
                        currentIndex: panel.eqPreset
                        onActivated: (index) => { panel.eqPreset = index; panel.set("eq", panel.eqValues(index, panel.eqAmount)) }
                    }
                }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    Text { Layout.preferredWidth: 130; leftPadding: 24; text: qsTr("Amount"); color: panel.has("eq") ? Style.text : Style.textFaint; font.pixelSize: Style.body }
                    PSlider {
                        objectName: "eqAmount"; Layout.fillWidth: true; enabled: panel.has("eq"); from: 0; to: 10; value: panel.eqAmount
                        onMoved: { panel.eqAmount = Math.round(value * 10) / 10; panel.set("eq", panel.eqValues(panel.eqPreset, panel.eqAmount)) }
                    }
                    Text { Layout.preferredWidth: 28; text: panel.eqAmount.toFixed(1); color: panel.has("eq") ? Style.accent : Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
                }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    PCheckBox {
                        id: enhance; text: qsTr("Enhance Speech"); Layout.preferredWidth: 130
                        source: () => panel.has("eq") && panel.value("eq", "mid", 0) >= 2.5 && panel.value("eq", "midFrequency", 0) >= 2400
                        onToggled: panel.set("eq", checked ? { mid: 3.5, midFrequency: voice.currentIndex === 0 ? 3200 : 2600, midQ: 1.2 } : { mid: 0 })
                    }
                    PComboBox {
                        id: voice; enabled: enhance.checked; Layout.fillWidth: true; boxed: true; model: [qsTr("Higher Voice"), qsTr("Lower Voice")]
                        onActivated: (index) => panel.set("eq", { mid: 3.5, midFrequency: index === 0 ? 3200 : 2600, midQ: 1.2 })
                    }
                }
            }
            Section {
                visible: panel.type === "music"; title: qsTr("Duration")
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Method"); color: Style.text; font.pixelSize: Style.body }
                    PComboBox { id: durationMethod; objectName: "durationMethod"; Layout.fillWidth: true; boxed: true; model: [qsTr("Remix"), qsTr("Stretch")] }
                }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Target"); color: Style.text; font.pixelSize: Style.body }
                    PTextField {
                        id: targetDuration; objectName: "durationTarget"; Layout.fillWidth: true
                        text: panel.first.length ? timeline.timecode(panel.first.length) : ""
                        Connections { target: panel; function onFirstChanged() { targetDuration.text = Qt.binding(() => panel.first.length ? timeline.timecode(panel.first.length) : "") } }
                    }
                    PButton {
                        objectName: "durationApply"; text: panel.remixing ? qsTr("Remixing…") : qsTr("Apply"); compact: true
                        enabled: panel.ids.length === 1 && !panel.remixing
                        onClicked: panel.applyDuration(durationMethod.currentIndex, timeline.parseTimecode(targetDuration.text, -1))
                    }
                }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26; visible: durationMethod.currentIndex === 0
                    Text { Layout.preferredWidth: 90; text: qsTr("Segments"); color: Style.text; font.pixelSize: Style.body }
                    Text { text: qsTr("Longer"); color: Style.textFaint; font.pixelSize: Style.small }
                    PSlider {
                        objectName: "remixSegments"; Layout.fillWidth: true; from: 1; to: 4; stepSize: 1; value: panel.remixSegments
                        onMoved: panel.remixSegments = Math.round(value)
                    }
                    Text { text: qsTr("Shorter"); color: Style.textFaint; font.pixelSize: Style.small }
                }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26; visible: durationMethod.currentIndex === 0
                    Text { Layout.preferredWidth: 90; text: qsTr("Variation"); color: Style.text; font.pixelSize: Style.body }
                    PComboBox {
                        objectName: "remixVariation"; Layout.fillWidth: true; boxed: true
                        model: Array.from({ length: Math.max(1, panel.remixVariations, panel.remixVariation + 1) }, (_, i) => qsTr("Variation %1").arg(i + 1))
                        currentIndex: panel.remixVariation
                        onActivated: (index) => panel.remixVariation = index
                    }
                    PButton {
                        objectName: "remixNext"; text: qsTr("Try Next"); compact: true
                        enabled: panel.ids.length === 1 && !panel.remixing && panel.remixVariations > 1
                        onClicked: {
                            if (timeline.undoText === "Remix" || timeline.undoText === qsTr("Remix")) timeline.undo()
                            panel.remixVariation = (panel.remixVariation + 1) % panel.remixVariations
                            panel.applyDuration(0, timeline.parseTimecode(targetDuration.text, -1))
                        }
                    }
                }
            }
            Section {
                visible: panel.type === "music" || panel.type === "ambience"; title: qsTr("Ducking")
                Text { x: 12; width: parent.width - 24; wrapMode: Text.WordWrap; color: Style.textFaint; font.pixelSize: Style.small
                       text: qsTr("Dips these clips wherever the types below play, with volume keyframes you can edit.") }
                Flow {
                    x: 12; width: parent.width - 24; spacing: 4
                    Text { width: 90; height: 24; verticalAlignment: Text.AlignVCenter; text: qsTr("Duck Against"); color: Style.text; font.pixelSize: Style.body }
                    Repeater {
                        model: [{ id: "dialogue", name: qsTr("Dialogue") }, { id: "music", name: qsTr("Music") }, { id: "sfx", name: qsTr("SFX") },
                                { id: "ambience", name: qsTr("Ambience") }, { id: "", name: qsTr("Unknown") }]
                        PButton {
                            required property var modelData
                            objectName: "duckAgainst_" + (modelData.id || "unknown"); text: modelData.name; compact: true
                            implicitWidth: Math.max(56, contentItem.implicitWidth + 16)
                            readonly property bool isOn: panel.duckAgainst.includes(modelData.id)
                            primary: isOn
                            onClicked: {
                                const list = panel.duckAgainst.filter(t => t !== modelData.id)
                                panel.duckAgainst = isOn ? list : list.concat([modelData.id])
                            }
                        }
                    }
                }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Sensitivity"); color: Style.text; font.pixelSize: Style.body }
                    PSlider { id: sensitivity; objectName: "duckSensitivity"; Layout.fillWidth: true; from: 0; to: 10; value: 6 }
                    Text { text: sensitivity.value.toFixed(1); color: Style.accent; font.pixelSize: Style.small }
                }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Reduce By"); color: Style.text; font.pixelSize: Style.body }
                    PSlider { id: reduceBy; Layout.fillWidth: true; from: 3; to: 30; value: 18 }
                    Text { text: "-" + Math.round(reduceBy.value) + " dB"; color: Style.accent; font.pixelSize: Style.small }
                }
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Fades"); color: Style.text; font.pixelSize: Style.body }
                    PSlider { id: fades; Layout.fillWidth: true; from: 0; to: 2000; value: 500 }
                    Text { text: Math.round(fades.value) + " ms"; color: Style.accent; font.pixelSize: Style.small }
                }
                PCheckBox {
                    id: duckAuto; objectName: "duckAutoUpdate"; x: 12; text: qsTr("Auto-update keyframes")
                    source: () => panel.first.clipId ? (timeline.historyIndex, timeline.autoDucked(panel.first.clipId)) : true
                    onToggled: if (!checked && panel.ids.some(id => timeline.autoDucked(id))) timeline.clearAutoDuck(panel.ids)
                }
                PButton {
                    x: 12; objectName: "duckGenerate"; text: qsTr("Generate Keyframes")
                    onClicked: {
                        const n = timeline.duck(panel.ids, Math.round(reduceBy.value), Math.round(fades.value / 1000 * timeline.fps),
                                                panel.duckAgainst, Math.round(sensitivity.value * 10) / 10, duckAuto.checked)
                        if (n > 0)
                            Ui.toast(qsTr("Ducked %n clip(s).", "", n))
                    }
                }
            }
            Section {
                visible: panel.type === "ambience"; title: qsTr("Stereo Width")
                Amount { label: qsTr("Width"); on: panel.has("stereo"); value: (panel.value("stereo", "width", 100) - 100) / 20
                         onToggled: (on) => panel.toggle("stereo", on, { width: 160 }); onMoved: (v) => panel.set("stereo", { width: 100 + v * 20 }) }
            }
            Section {
                visible: panel.type === "sfx"; title: qsTr("Pan")
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Position"); color: Style.text; font.pixelSize: Style.body }
                    PSlider {
                        Layout.fillWidth: true; from: -100; to: 100; value: panel.value("panner", "pan", 0)
                        onMoved: panel.set("panner", { pan: Math.round(value) })
                    }
                    Text { text: Math.round(panel.value("panner", "pan", 0)); color: Style.accent; font.pixelSize: Style.small }
                }
            }
            Section {
                visible: panel.type !== ""; title: qsTr("Creative")
                Amount { label: qsTr("Reverb"); on: panel.has("reverb"); value: panel.value("reverb", "mix", 25) / 5
                         onToggled: (on) => panel.toggle("reverb", on, Object.assign({ mix: 20 }, panel.reverbPresets[0].v))
                         onMoved: (v) => panel.set("reverb", { mix: v * 5 }) }
                PComboBox {
                    x: 12; width: parent.width - 24; enabled: panel.has("reverb"); boxed: true
                    model: panel.reverbPresets.map(p => p.name)
                    onActivated: (index) => panel.set("reverb", panel.reverbPresets[index].v)
                }
            }
            Section {
                visible: panel.type !== ""; title: qsTr("Clip Volume")
                RowLayout {
                    x: 12; width: parent.width - 24; height: 26
                    Text { Layout.preferredWidth: 90; text: qsTr("Level"); color: Style.text; font.pixelSize: Style.body }
                    PSlider {
                        Layout.fillWidth: true; from: -30; to: 15; value: panel.value("volume", "level", 0)
                        onMoved: panel.set("volume", { level: Math.round(value * 10) / 10 })
                    }
                    Text { text: panel.value("volume", "level", 0).toFixed(1) + " dB"; color: Style.accent; font.pixelSize: Style.small }
                }
                PCheckBox {
                    x: 12; text: qsTr("Mute")
                    source: () => panel.first.enabled === false
                    onToggled: timeline.setClipValue(panel.ids, "enabled", !checked)
                }
            }
        }
    }
}
