import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Color Management (Window > Color Management, Premiere 25.2+): every color
// setting in one place, from the display down to the clip. Preferences
// (Display Color), the Project's, the Source Clip's (Input LUT, its color
// space, Preserve RGB), the Sequence's (Color Setup, Output Color Space,
// tone mapping) and the Sequence Clip's conversions. The same settings as
// Preferences, Project Settings, Source Settings and Sequence Settings.
Item {
    id: panel
    // Collapsed sections, by name.
    property var collapsed: ({ advanced: true, aware: true }) // these two start closed
    function toggle(name) { const next = Object.assign({}, collapsed); next[name] = !next[name]; collapsed = next }

    // The source clip: the one picked in the Project panel when it has the
    // keyboard, else the selected timeline clip's media, else the Source Monitor's.
    // Followed only while shown: a timeline click shouldn't re-probe the file
    // behind a hidden panel, and reading the whole clip on every slider tick
    // in the Color workspace cost each drag a frame.
    readonly property int clipId: visible && timeline.selection.length > 0 ? timeline.selection[0] : 0
    // Handed on only when what the panel shows (file, kind, name, colour
    // settings) changed, so its own bindings don't all re-run per undo step.
    // The binding only reads; the handler keeps what was handed on (a
    // binding that wrote its own memo looped).
    readonly property var clipInfo: { timeline.historyIndex; return clipId > 0 ? timeline.clipColorInfo(clipId) : noClip }
    readonly property string clipKey: clipId > 0 ? JSON.stringify([clipInfo.path, clipInfo.kind, clipInfo.name, clipInfo.colorClip || null]) : ""
    property string shownKey: ""
    property var clipData: noClip
    onClipKeyChanged: if (clipKey !== shownKey) { shownKey = clipKey; clipData = clipKey !== "" ? clipInfo : noClip }
    readonly property var noClip: ({})
    readonly property string sourcePath: {
        const picked = (Ui.projectSelection || []).filter(p => p && !p.startsWith("bin:") && !p.startsWith("sequence://") && !p.startsWith("search:"))
        if (Ui.activePanel === "project" && picked.length > 0)
            return picked[0].startsWith("subclip://") ? (mediaPool.get(picked[0]).path || "") : picked[0]
        if (clipData.kind === "media" && clipData.path)
            return clipData.path
        return session.sourcePath || ""
    }
    property int revision: 0
    Connections { target: mediaPool; function onSourceSettingsChanged() { panel.revision++ } function onOrganizationChanged() { panel.revision++ } }
    readonly property var source: { revision; return sourcePath !== "" ? mediaPool.get(sourcePath) : ({}) }
    readonly property int override: { revision; return sourcePath !== "" ? mediaPool.colorOverride(sourcePath) : -1 }
    readonly property int detected: sourcePath !== "" ? (mediaPool.logRevision, mediaPool.detectedLog(sourcePath)) : 0
    // HDR as the file says (probed once per file shown).
    // The pool's cached info when it carries it; else a probe, once per file
    // (each Project click re-probed the file behind the panel).
    property var hdrSeen: ({})
    readonly property string hdr: {
        if (sourcePath === "" || sourcePath.startsWith("sequence://"))
            return ""
        if (source.hdr !== undefined)
            return source.hdr || ""
        if (hdrSeen[sourcePath] === undefined)
            hdrSeen[sourcePath] = mediaPool.probe(sourcePath).hdr || ""
        return hdrSeen[sourcePath]
    }
    readonly property string mediaSpace: hdr === "PQ" ? "Rec. 2100 PQ" : hdr === "HLG" ? "Rec. 2100 HLG"
                                       : detected > 0 ? mediaPool.logName(detected) : "Rec. 709"
    readonly property var overrideChoices: mediaPool.colorSpaceChoices()
    readonly property var seq: timeline.sequenceSettings || ({})
    readonly property string working: seq.workingColorSpace || "rec709"
    function setSeq(key, value) {
        const info = timeline.sequenceInfo(timeline.activeSequence)
        const next = Object.assign({}, timeline.sequenceSettings)
        next[key] = value
        if (key === "workingColorSpace" && value === "rec709") next.toneMappedOutput = false
        timeline.applySequenceSettings(info.width, info.height, info.fpsNum, info.fpsDen, next, false)
    }
    // Sequence Clip settings: this clip's, and with Apply to all clip
    // instances every use of its media in the sequence.
    readonly property var clipColor: clipData.colorClip || ({})
    property bool allInstances: false
    function setClipColor(key, value) {
        const v = {}
        v[key] = value
        timeline.setClipColor([clipId], v, allInstances)
    }
    function setProject(key, value) { const v = {}; v[key] = value; project.setSettings(v) }
    // Color setup presets live in Preferences, shared by every project.
    readonly property var colorKeys: ["workingColorSpace", "toneMappedOutput", "inverseGraphics", "outputToneMapMethod", "autoToneMap", "outputGamutCompression", "toneMapMethod", "graphicsWhite", "awareEffects"]
    readonly property var colorPresets: prefs.colorSetupPresets || []
    function saveColorPreset(name) {
        const values = {}
        for (const k of colorKeys)
            values[k] = seq[k]
        const list = colorPresets.filter(p => p.name !== name.trim()).concat([{ name: name.trim(), values: values }])
        prefs.set("colorSetupPresets", list)
    }
    function applyColorPreset(p) {
        const info = timeline.sequenceInfo(timeline.activeSequence)
        const next = Object.assign({}, timeline.sequenceSettings)
        // Presets saved before separate output controls used direct output.
        next.toneMappedOutput = false
        next.inverseGraphics = false
        next.outputToneMapMethod = "inherit"
        next.outputGamutCompression = false
        for (const k of colorKeys)
            if (p.values[k] !== undefined)
                next[k] = p.values[k]
        timeline.applySequenceSettings(info.width, info.height, info.fpsNum, info.fpsDen, next, false)
    }
    readonly property bool sourceIsHdr: hdr !== "" && override !== 99
    readonly property string workingName: working === "acescct" ? "ACEScct" : working === "rec2100pq" ? "Rec. 2100 PQ" : working === "rec2100hlg" ? "Rec. 2100 HLG" : "Rec. 709"

    component Heading: Rectangle {
        id: head
        property string name
        property string title
        property string detail: ""
        Layout.fillWidth: true
        Layout.topMargin: 6
        height: 26
        color: "transparent"
        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Icon { anchors.verticalCenter: parent.verticalCenter; name: panel.collapsed[head.name] ? "chevronRight" : "chevronDown"; size: 11; color: Style.text }
            Text { text: head.title; color: Style.strong; font.pixelSize: Style.body; font.weight: Font.DemiBold }
            Text { text: head.detail; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideMiddle; width: Math.max(0, head.width - 160) }
        }
        MouseArea { anchors.fill: parent; onClicked: panel.toggle(head.name) }
        // A fold button to screen readers and the keyboard.
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: head.title
        Accessible.checkable: true
        Accessible.checked: !panel.collapsed[head.name]
        Accessible.onPressAction: panel.toggle(head.name)
        Keys.onSpacePressed: panel.toggle(head.name)
        Keys.onReturnPressed: panel.toggle(head.name)
        border.width: activeFocus ? 1 : 0
        border.color: Style.accent
    }
    // A narrow dock puts each label over its control, so neither is cut.
    readonly property bool narrow: width < 300
    component Row2: GridLayout {
        property string label
        default property alias content: holder.data
        Layout.fillWidth: true
        Layout.leftMargin: 14
        columns: panel.narrow ? 1 : 2
        columnSpacing: 8
        rowSpacing: 3
        Text {
            Layout.preferredWidth: panel.narrow ? -1 : Math.min(220, panel.width * 0.42)
            Layout.fillWidth: panel.narrow
            text: parent.label; color: parent.enabled ? Style.text : Style.textFaint; font.pixelSize: Style.body; elide: Text.ElideRight
        }
        Item { id: holder; Layout.fillWidth: true; implicitHeight: childrenRect.height; height: implicitHeight }
    }

    Flickable {
        WheelScroller {}
        anchors.fill: parent
        anchors.margins: 8
        contentHeight: column.height + 16
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: PScrollBar {}
        ColumnLayout {
            id: column
            width: parent.width - 12
            spacing: 6

            // ---- Preferences ----
            Heading { name: "prefs"; title: qsTr("Preferences") }
            ColumnLayout {
                visible: !panel.collapsed.prefs
                Layout.fillWidth: true
                PCheckBox {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    objectName: "cmDisplayColor"
                    text: qsTr("Display Color Management")
                    checked: prefs.colorDisplayManagement === true
                    onToggled: prefs.set("colorDisplayManagement", checked)
                }
                PCheckBox { Layout.leftMargin: 14; Layout.fillWidth: true; text: qsTr("Extended Dynamic Range Monitoring"); enabled: false; checked: false }
            }

            // ---- Project ----
            Heading { name: "project"; title: qsTr("Project:"); detail: project.title }
            ColumnLayout {
                visible: !panel.collapsed.project
                Layout.fillWidth: true
                Row2 {
                    label: qsTr("HDR Graphics White (Nits):")
                    PComboBox {
                        objectName: "cmGraphicsWhite"
                        width: parent.width
                        readonly property var values: [100, 203, 300]
                        model: [qsTr("100 (51% HLG, 51% PQ)"), qsTr("203 (75% HLG, 58% PQ)"), qsTr("300 (83% HLG, 62% PQ)")]
                        currentIndex: Math.max(0, values.indexOf(Number(project.settings.hdrGraphicsWhite)))
                        onActivated: (i) => panel.setProject("hdrGraphicsWhite", values[i])
                    }
                }
                Row2 {
                    label: qsTr("3D LUT Interpolation:")
                    PComboBox {
                        width: parent.width
                        readonly property var values: ["tetrahedral", "trilinear"]
                        model: [qsTr("Tetrahedral (requires GPU acceleration)"), qsTr("Trilinear")]
                        currentIndex: Math.max(0, values.indexOf(project.settings.lutInterpolation))
                        onActivated: (i) => panel.setProject("lutInterpolation", values[i])
                    }
                }
                Row2 {
                    label: qsTr("Viewer Gamma:")
                    PComboBox {
                        width: parent.width
                        readonly property var values: [2.4, 2.2, 1.96]
                        model: [qsTr("2.4 (Broadcast)"), qsTr("2.2 (Web)"), qsTr("1.96 (QuickTime)")]
                        currentIndex: Math.max(0, values.findIndex(v => Math.abs(v - Number(project.settings.viewerGamma)) < 0.01))
                        onActivated: (i) => panel.setProject("viewerGamma", values[i])
                    }
                }
                PCheckBox {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    objectName: "cmAutoLog"
                    text: qsTr("Color Manage Auto Detected Log and Raw Media")
                    checked: project.settings.colorManageLogRaw === true
                    onToggled: panel.setProject("colorManageLogRaw", checked)
                }
                PCheckBox {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    text: qsTr("Enable Color Space Aware Effects")
                    enabled: project.settings.colorManagementOff !== true
                    checked: project.settings.colorSpaceAwareEffects === true
                    onToggled: panel.setProject("colorSpaceAwareEffects", checked)
                }
                // Color management off entirely: every file's values pass
                // through untouched (Preserve RGB on all of them).
                PCheckBox {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    objectName: "cmOff"
                    text: qsTr("Color Management Off (pass original values through)")
                    checked: project.settings.colorManagementOff === true
                    onToggled: panel.setProject("colorManagementOff", checked)
                }
            }

            // ---- Source Clip ----
            Heading { name: "source"; title: qsTr("Source Clip:"); detail: panel.sourcePath !== "" ? (panel.source.name || panel.sourcePath.split("/").pop()) : qsTr("(none)") }
            ColumnLayout {
                visible: !panel.collapsed.source
                enabled: panel.sourcePath !== "" && panel.source.hasVideo !== false
                Layout.fillWidth: true
                Row2 {
                    label: qsTr("Input LUT:")
                    InputLutBox {
                        objectName: "cmInputLut"
                        width: parent.width
                        value: { panel.revision; return panel.sourcePath !== "" ? mediaPool.inputLut(panel.sourcePath) : "" }
                        onPicked: (path) => mediaPool.setInputLut([panel.sourcePath], path)
                    }
                }
                RowLayout {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    PRadio {
                        objectName: "cmUseMedia"
                        Layout.preferredWidth: Math.min(220, panel.width * 0.42)
                        text: qsTr("Use Media Color Space:")
                        checked: panel.override < 0
                        enabled: panel.override !== 99
                        onClicked: mediaPool.setColorOverride([panel.sourcePath], -1)
                    }
                    Text { Layout.fillWidth: true; text: panel.mediaSpace; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                }
                RowLayout {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    PRadio {
                        objectName: "cmOverride"
                        Layout.preferredWidth: Math.min(220, panel.width * 0.42)
                        text: qsTr("Override Media Color Space:")
                        checked: panel.override >= 0 && panel.override !== 99
                        enabled: panel.override !== 99
                        onClicked: mediaPool.setColorOverride([panel.sourcePath], overrideBox.choice())
                    }
                    PComboBox {
                        id: overrideBox
                        objectName: "cmOverrideSpace"
                        Layout.fillWidth: true
                        enabled: panel.override >= 0 && panel.override !== 99
                        function choice() { return panel.overrideChoices[Math.max(0, currentIndex)] }
                        model: panel.overrideChoices.map(t => mediaPool.logName(t))
                        currentIndex: Math.max(0, panel.overrideChoices.indexOf(panel.override))
                        onActivated: (i) => mediaPool.setColorOverride([panel.sourcePath], panel.overrideChoices[i])
                    }
                }
                PCheckBox {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    objectName: "cmPreserveRgb"
                    text: qsTr("Preserve RGB (disable input color management for this item)")
                    checked: panel.override === 99
                    onToggled: mediaPool.setColorOverride([panel.sourcePath], checked ? 99 : -1)
                }
                PButton {
                    Layout.alignment: Qt.AlignRight
                    text: qsTr("Source Settings…")
                    onClicked: sourceSettingsDialog.openFor([panel.sourcePath])
                }
            }

            // ---- Sequence ----
            Heading { name: "sequence"; title: qsTr("Sequence:"); detail: timeline.activeName }
            ColumnLayout {
                visible: !panel.collapsed.sequence
                Layout.fillWidth: true
                // The first clip's HDR chose the setup: say so, until it's
                // confirmed or changed.
                Rectangle {
                    objectName: "cmColorFromClip"
                    visible: (panel.seq.colorFromClip || "") !== ""
                    Layout.fillWidth: true
                    implicitHeight: fromClipColumn.implicitHeight + 12
                    radius: 4
                    color: Qt.alpha(Style.warning, 0.16)
                    border.color: Qt.alpha(Style.warning, 0.6)
                    ColumnLayout {
                        id: fromClipColumn
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 6 }
                        spacing: 6
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: Style.text
                            font.pixelSize: Style.small
                            text: qsTr("The color setup was set from the first clip, “%1”, which is HDR. If this sequence is meant for SDR delivery, switch it to Rec. 709.").arg(panel.seq.colorFromClip || "")
                        }
                        Row {
                            spacing: 6
                            PButton { objectName: "cmUseRec709"; text: qsTr("Use Rec. 709"); onClicked: panel.setSeq("workingColorSpace", "rec709") }
                            PButton { objectName: "cmKeepHdr"; text: qsTr("Keep HDR"); onClicked: panel.setSeq("colorFromClip", "") }
                        }
                    }
                }
                Row2 {
                    label: qsTr("Color Setup:")
                    PComboBox {
                        objectName: "cmColorSetup"
                        width: parent.width
                        model: Ui.colorSetups
                        currentIndex: panel.seq.toneMappedOutput ? 3 : Ui.directSpaces.indexOf(panel.working)
                        onActivated: (i) => {
                            const info = timeline.sequenceInfo(timeline.activeSequence)
                            timeline.applySequenceSettings(info.width, info.height, info.fpsNum, info.fpsDen,
                                                           Ui.colorSetup(panel.seq, i), false)
                        }
                    }
                }
                Row2 {
                    label: qsTr("Working Color Space:")
                    PComboBox {
                        objectName: "cmWorkingColorSpace"
                        width: parent.width
                        readonly property var values: Ui.directSpaces.concat(["acescct"])
                        model: ["Rec. 709", "Rec. 2100 PQ", "Rec. 2100 HLG", "ACEScct"]
                        currentIndex: values.indexOf(panel.working)
                        onActivated: (i) => panel.setSeq("workingColorSpace", values[i])
                    }
                }
                Row2 {
                    label: qsTr("Output Color Space:")
                    // The output follows the Color Setup here: shown, not a
                    // second control that silently changed the working space.
                    enabled: false
                    PComboBox {
                        width: parent.width
                        readonly property var values: ["rec709", "rec2100pq", "rec2100hlg"]
                        model: ["Rec. 709", "Rec. 2100 PQ", "Rec. 2100 HLG"]
                        currentIndex: panel.seq.toneMappedOutput ? 0 : values.indexOf(panel.working)
                        PTip { visible: parent.hovered; text: qsTr("Follows the Color Setup above") }
                    }
                }
                Row2 {
                    label: qsTr("Output Tone Mapping:")
                    PComboBox {
                        objectName: "cmOutputToneMap"
                        width: parent.width
                        enabled: panel.working !== "rec709"
                        model: Ui.outputCurveNames
                        currentIndex: Math.max(0, Ui.outputCurves.indexOf(panel.seq.outputToneMapMethod))
                        onActivated: (i) => panel.setSeq("outputToneMapMethod", Ui.outputCurves[i])
                    }
                }
                Row2 {
                    label: qsTr("Output Peak Luminance:")
                    enabled: false
                    PComboBox { width: parent.width; model: [panel.seq.toneMappedOutput ? qsTr("SDR (100 nits)") : qsTr("Working and Output Color Spaces Match")] }
                }
                Text {
                    objectName: "cmHdrNote"
                    Layout.fillWidth: true
                    visible: panel.working !== "rec709"
                    wrapMode: Text.WordWrap
                    text: panel.seq.toneMappedOutput
                          ? qsTr("Layers composite in %1. Monitors and default exports are tone mapped to Rec. 709.").arg(panel.workingName)
                          : qsTr("Layers composite in HDR on the GPU and HDR exports keep the highlights; the monitors show it tone-mapped for an SDR display.")
                    color: Style.textFaint
                    font.family: Style.font
                    font.pixelSize: Style.small
                }
                // Graphics White Override: what SDR white stands for in HDR output.
                Row2 {
                    label: qsTr("Graphics White:")
                    PComboBox {
                        objectName: "cmSeqGraphicsWhite"
                        width: parent.width
                        readonly property var values: [0, 100, 203, 300]
                        model: [qsTr("Same as Project (%1 nits)").arg(project.settings.hdrGraphicsWhite || 203), qsTr("100 nits"), qsTr("203 nits (75% HLG, 58% PQ)"), qsTr("300 nits")]
                        currentIndex: Math.max(0, values.indexOf(panel.seq.graphicsWhite || 0))
                        onActivated: (i) => panel.setSeq("graphicsWhite", values[i])
                    }
                }
                Row2 {
                    label: qsTr("Color Space Aware Effects:")
                    PComboBox {
                        objectName: "cmAwareEffects"
                        width: parent.width
                        readonly property var values: ["project", "on", "off"]
                        model: [qsTr("Same as Project (%1)").arg(project.settings.colorSpaceAwareEffects ? qsTr("On") : qsTr("Off")), qsTr("On"), qsTr("Off")]
                        currentIndex: Math.max(0, values.indexOf(panel.seq.awareEffects || "project"))
                        onActivated: (i) => panel.setSeq("awareEffects", values[i])
                    }
                }
                // Color setup presets: this sequence's color settings, saved
                // under a name and applied to others.
                Row2 {
                    label: qsTr("Color Setup Preset:")
                    RowLayout {
                        width: parent.width
                        spacing: 4
                        PComboBox {
                            objectName: "cmPreset"
                            Layout.fillWidth: true
                            readonly property var presets: panel.colorPresets
                            model: [qsTr("Apply a preset…")].concat(presets.map(p => p.name))
                            currentIndex: 0
                            onActivated: (i) => { if (i > 0) panel.applyColorPreset(presets[i - 1]); currentIndex = 0 }
                        }
                        IconButton {
                            objectName: "cmSavePreset"
                            icon: "plus"; iconSize: 12
                            tip: qsTr("Save this sequence's color setup as a preset")
                            onClicked: prompt.ask(qsTr("Save Color Setup"), qsTr("Color Setup %1").arg(panel.colorPresets.length + 1), (name) => panel.saveColorPreset(name))
                        }
                    }
                }
                Heading { name: "advanced"; title: qsTr("Advanced"); Layout.leftMargin: 14 }
                ColumnLayout {
                    visible: !panel.collapsed.advanced
                    Layout.fillWidth: true
                    PCheckBox {
                        Layout.leftMargin: 28
                        Layout.fillWidth: true
                        objectName: "cmAutoToneMap"
                        text: qsTr("Auto Tone Map Media")
                        checked: panel.seq.autoToneMap !== false
                        onToggled: panel.setSeq("autoToneMap", checked)
                    }
                    PCheckBox {
                        Layout.leftMargin: 28
                        objectName: "cmOutputGamutCompression"
                        text: qsTr("Output Gamut Compression")
                        enabled: panel.working !== "rec709"
                        checked: panel.seq.outputGamutCompression === true
                        onToggled: panel.setSeq("outputGamutCompression", checked)
                    }
                    PCheckBox {
                        Layout.leftMargin: 28
                        objectName: "cmInverseGraphics"
                        text: qsTr("Apply Inverse Tone Mapping and Gamut Compression")
                        enabled: panel.seq.toneMappedOutput === true
                        checked: panel.seq.inverseGraphics === true
                        onToggled: panel.setSeq("inverseGraphics", checked)
                    }
                }
                // Which effects follow Color Space Aware Effects, and how far.
                // Built only while open (closed by default).
                Heading {
                    name: "aware"; title: qsTr("Color Space Aware Effects"); Layout.leftMargin: 14
                    detail: ""
                }
                Loader {
                    objectName: "cmAwareList"
                    active: !panel.collapsed.aware
                    visible: active
                    Layout.fillWidth: true
                    Layout.leftMargin: 28
                    sourceComponent: ColumnLayout {
                        spacing: 2
                        // Read once when opened; reopening re-reads it.
                        readonly property var rows: timeline.colorAwareEffects()
                        readonly property int unaware: rows.filter(r => r.level === "none").length
                        Repeater {
                            model: parent.rows.filter(r => r.level !== "none" || r.used > 0)
                            RowLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 6
                                Text {
                                    Layout.preferredWidth: Math.min(150, panel.width * 0.4)
                                    text: modelData.name + (modelData.used > 0 ? "  ·" + modelData.used : "")
                                    color: Style.text; font.pixelSize: Style.small; elide: Text.ElideRight
                                }
                                Text {
                                    text: modelData.level === "partial" ? qsTr("Partially aware") : qsTr("Not aware")
                                    color: modelData.level === "partial" ? Style.strong : Style.textDim
                                    font.pixelSize: Style.small
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.note
                                    color: Style.textDim; font.pixelSize: Style.small; elide: Text.ElideRight
                                }
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: qsTr("%1 other video effects aren't color space aware: they work on display values.").arg(parent.unaware)
                            color: Style.textDim; font.pixelSize: Style.small; wrapMode: Text.WordWrap
                        }
                    }
                }
            }

            // ---- Sequence Clip ----
            Heading { name: "clip"; title: qsTr("Sequence Clip:"); detail: panel.clipId > 0 ? (panel.clipData.name || "") : qsTr("(none selected)") }
            ColumnLayout {
                visible: !panel.collapsed.clip
                enabled: panel.clipId > 0 && panel.clipData.kind === "media"
                Layout.fillWidth: true
                Row2 {
                    label: qsTr("Color Space Input Conversion:")
                    Text {
                        width: parent.width
                        text: panel.sourceIsHdr || (panel.override > 0 && panel.override !== 99) || (panel.override < 0 && panel.detected > 0 && project.settings.colorManageLogRaw === true)
                              ? qsTr("%1 to %2").arg(panel.override > 0 && panel.override !== 99 ? mediaPool.logName(panel.override) : panel.mediaSpace).arg(panel.workingName)
                              : qsTr("Input and Working Color Spaces Match")
                        color: Style.text
                        font.pixelSize: Style.body
                        wrapMode: Text.WordWrap
                    }
                }
                Row2 {
                    label: qsTr("Color Space Output Conversion:")
                    Text { width: parent.width; text: qsTr("Working and Output Color Spaces Match"); color: Style.text; font.pixelSize: Style.body }
                }
                Row2 {
                    label: qsTr("Input Tone Mapping:")
                    enabled: panel.sourceIsHdr
                    PComboBox {
                        objectName: "cmToneMap"
                        width: parent.width
                        readonly property var values: ["clip", "neutral", "filmic", "hue", "channel"]
                        model: panel.sourceIsHdr ? [qsTr("Clip"), qsTr("Max RGB"), qsTr("Filmic"), qsTr("Hue Preservation"), qsTr("By Channel")] : [qsTr("Input and Working Color Spaces Match")]
                        currentIndex: panel.sourceIsHdr ? Math.max(0, values.indexOf(panel.seq.toneMapMethod || "neutral")) : 0
                        onActivated: (i) => { if (panel.sourceIsHdr) panel.setSeq("toneMapMethod", values[i]) }
                    }
                }
                // This clip's own conversion (Premiere 26): gamut compression
                // and the tone mapping's exposure, highlight color and knee.
                Row2 {
                    label: qsTr("Input Gamut Compression:")
                    enabled: panel.sourceIsHdr
                    PCheckBox {
                        objectName: "cmGamutCompress"
                        width: parent.width
                        text: qsTr("Compress out-of-gamut colors")
                        checked: panel.clipColor.gamutCompress === true
                        onToggled: panel.setClipColor("gamutCompress", checked)
                    }
                }
                Row2 {
                    label: qsTr("Exposure:")
                    enabled: panel.sourceIsHdr
                    HotNumber {
                        objectName: "cmToneExposure"
                        width: parent.width
                        value: panel.clipColor.exposure !== undefined ? panel.clipColor.exposure : 0
                        from: -4; to: 4; step: 0.05; decimals: 2; suffix: qsTr(" stops")
                        onEdited: (v) => panel.setClipColor("exposure", v)
                    }
                }
                Row2 {
                    label: qsTr("Highlight Saturation:")
                    enabled: panel.sourceIsHdr
                    HotNumber {
                        objectName: "cmHighlightSat"
                        width: parent.width
                        value: (panel.clipColor.highlightSat !== undefined ? panel.clipColor.highlightSat : 1) * 100
                        from: 0; to: 100; step: 1; decimals: 0; suffix: " %"
                        onEdited: (v) => panel.setClipColor("highlightSat", v / 100)
                    }
                }
                Row2 {
                    label: qsTr("Knee:")
                    enabled: panel.sourceIsHdr
                    HotNumber {
                        objectName: "cmKnee"
                        width: parent.width
                        value: (panel.clipColor.knee !== undefined ? panel.clipColor.knee : 0.8) * 100
                        from: 30; to: 98; step: 1; decimals: 0; suffix: " %"
                        onEdited: (v) => panel.setClipColor("knee", v / 100)
                    }
                }
                RowLayout {
                    Layout.leftMargin: 14
                    Layout.fillWidth: true
                    PCheckBox {
                        objectName: "cmAllInstances"
                        Layout.fillWidth: true
                        text: qsTr("Apply to all clip instances")
                        checked: panel.allInstances
                        onToggled: panel.allInstances = checked
                    }
                    PButton {
                        text: qsTr("Reset")
                        enabled: Object.keys(panel.clipColor).length > 0
                        onClicked: timeline.setClipColor([panel.clipId], { gamutCompress: null, exposure: null, highlightSat: null, knee: null }, panel.allInstances)
                    }
                }
            }
            Item { height: 8 }
        }
    }
}
