import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import A1Edit

// Premiere 25's Properties panel: the everyday properties of whatever is
// selected in the timeline, editable in place. Clip shows the timeline
// clip across the Video, Audio, Effects, Captions, Templates and Info tabs;
// Source shows the master clip behind it (what every use of it shares).
// With several clips selected it edits what they share at once, one undo
// step per change, and shows a dash where their values differ.
Item {
    id: panel
    readonly property var ids: timeline.selection
    property var groups: []
    // The tab's sections (Video or Audio) in Clip mode.
    readonly property var shownGroups: mode === "clip" && (shownTab === "video" || shownTab === "audio")
                                       ? groups.filter(g => shownTab === "video" ? g.video : !g.video) : []
    property var clipData: ({})
    property var audioData: ({})
    // One clip's masks, a card each (timeline.maskCards).
    property var masks: []
    property int maskClip: 0
    property string groupsKey: ""
    // Collapsed sections, by effect type.
    property var collapsed: ({})
    // "clip" or "source"; and the tab Clip mode shows.
    property string mode: "clip"
    // A title, graphic or sequence clip has no master clip to edit: back to
    // the clip's own settings (the panel said changes went to the master).
    onSourcePathChanged: if (sourcePath === "" && mode === "source") mode = "clip"
    function stepTab(from, by) {
        const order = ["video", "audio", "effects", "captions", "templates", "info"]
        for (let i = order.indexOf(from) + by; i >= 0 && i < order.length; i += by)
            if (tabEnabled(order[i])) { tab = order[i]; return }
    }
    property string tab: "video"
    property int poolRevision: 0

    readonly property bool hasVideo: timeline.firstSelectedVideo > 0
    readonly property bool hasAudio: timeline.firstSelectedAudio > 0
    // A tab with nothing for the selection reads dim and can't be picked.
    function tabEnabled(t) {
        if (t === "video")
            return hasVideo
        if (t === "audio")
            return hasAudio
        return true
    }
    readonly property string shownTab: tabEnabled(tab) ? tab : (hasVideo ? "video" : hasAudio ? "audio" : "effects")
    // The master clip Source mode shows: the first selected media clip's file.
    readonly property string sourcePath: clipData.kind === "media" ? (clipData.path || "") : ""

    property bool stale: false
    // The key is worked out in C++ (timeline.propertiesKey): an edit the
    // panel doesn't show, a Lumetri drag, then allocates a few bytes here
    // rather than the clip twice and its JSON (640 KB a step).
    function refresh() {
        stale = false
        const key = ids.length ? timeline.propertiesKey(ids, program.position) : ""
        if (key === groupsKey)
            return
        groupsKey = key
        const nextGroups = ids.length ? shareGroups(groups, timeline.sharedProperties(ids, program.position)) : []
        if (nextGroups !== groups)
            groups = nextGroups
        // As Effect Controls reads them (Ui.shareClip): what an edit didn't
        // change keeps its object, so only the changed effect's card
        // rebinds (timeline.clip() turned every effect into new objects).
        clipData = ids.length ? Ui.shareClip(ids[0], program.position, clipData) : ({})
        // The Effects tab's audio cards: the first audio clip selected
        // (a linked clip's sound), unless that's the clip above.
        const audioId = ids.find(id => id !== ids[0] && !timeline.clipIsVideo(id))
        audioData = clipData.isVideo === false ? clipData
                  : audioId !== undefined ? Ui.shareClip(audioId, program.position, audioData.clipId === audioId ? audioData : null) : ({})
        const video = videoIds()
        maskClip = video.length === 1 ? video[0] : 0
        const nextMasks = maskClip ? shareList(masks, timeline.maskCards(maskClip, program.position)) : []
        if (nextMasks !== masks)
            masks = nextMasks
        speedInfo = speedOf(ids)
    }
    // What a refresh didn't change keeps its object, as Ui.shareClip does
    // for Effect Controls: a slider step on one value rebinds that value's
    // row, where every section and row used to take fresh objects (and
    // re-ran all their bindings) on each step.
    function sameValue(a, b) {
        if (a === b)
            return true
        if (!a || !b || typeof a !== "object" || typeof b !== "object" || Array.isArray(a) !== Array.isArray(b))
            return false
        const keys = Object.keys(a)
        if (keys.length !== Object.keys(b).length)
            return false
        for (const k of keys)
            if (!sameValue(a[k], b[k]))
                return false
        return true
    }
    // The old list itself when nothing in it changed.
    function shareList(old, fresh) {
        let same = old.length === fresh.length
        const out = fresh.map((item, i) => {
            const kept = i < old.length && sameValue(old[i], item) ? old[i] : item
            if (kept !== old[i])
                same = false
            return kept
        })
        return same ? old : out
    }
    // Compared as text, each old object's text kept on it: walking the
    // values key by key cost more than reading them from C++.
    function textOf(o) {
        if (o.__text === undefined)
            Object.defineProperty(o, "__text", { value: JSON.stringify(o), enumerable: false })
        return o.__text
    }
    function shareGroups(old, fresh) {
        const byType = {}
        for (const g of old)
            byType[g.type + (g.video ? ":v" : ":a")] = g
        let same = old.length === fresh.length
        const out = fresh.map((g, i) => {
            const o = byType[g.type + (g.video ? ":v" : ":a")]
            if (!o) {
                same = false
                return g
            }
            if (textOf(g) === textOf(o)) {
                if (o !== old[i])
                    same = false
                return o
            }
            same = false
            const before = o.params || []
            const params = (g.params || []).map((q, j) => j < before.length && JSON.stringify(q) === JSON.stringify(before[j]) ? before[j] : q)
            const next = Object.assign({}, g, { params: params })
            return next
        })
        return same ? old : out
    }
    // Stand-ins for a parked section, row or mask card: one object each,
    // so parking twice changes nothing.
    readonly property var noGroup: ({ type: "", params: [] })
    readonly property var noParam: ({ key: "", label: "", value: 0, min: 0, max: 1, step: 1 })
    readonly property var noMask: ({ effect: -1, slot: 1, name: "", effectName: "" })
    // Hidden, a new selection waits for the panel to show: its rows are
    // thousands of items, rebuilt on every click in the timeline otherwise.
    onIdsChanged: if (visible) refresh(); else stale = true
    // Hidden, it catches up when shown (onVisibleChanged) rather than on every edit.
    Connections { target: timeline; function onChanged() { if (panel.visible || !panel.ids.length) panel.refresh(); else panel.stale = true } }
    // Values follow the playhead no faster than needed (working out the key
    // serialises the whole selection): 40 ms parked, 120 ms playing.
    Connections { target: program; function onPositionChanged() { if (panel.visible && !positionTimer.running) positionTimer.start() } }
    Timer { id: positionTimer; interval: program.playing ? 120 : 40; onTriggered: if (panel.visible) panel.refresh() }
    Connections { target: mediaPool; function onOrganizationChanged() { panel.poolRevision++ } function onRevisionChanged() { panel.poolRevision++ } }
    Connections {
        target: ScopeSource
        function onPicked(purpose, color) { if (purpose === "wb:properties") timeline.whiteBalanceColorMode(panel.ids, color, program.position) }
    }
    onVisibleChanged: if (visible) refresh()
    Component.onCompleted: refresh()

    // The speed every selected clip shares (`same` false when they differ),
    // and whether they're all reversed; set by refresh().
    property var speedInfo: ({ speed: 1, reverse: false, same: true, any: false })
    // Suggested: up to three commands that suit the selected clip, for
    // people new to the app (Premiere's smart tool suggestions). Read from
    // the clip once per refresh, not per frame; the ⋯ menu or × turns
    // them off.
    readonly property var suggestions: {
        if (typeof prefs === "undefined" || prefs.propertiesSuggestions === false || ids.length !== 1 || mode !== "clip")
            return []
        const c = clipData
        if (c.clipId === undefined)
            return []
        const out = []
        const fx = (c.effects || []).map(e => e.type)
        if (c.kind === "title") {
            out.push("graphics.newRectangle", "graphics.alignHCenter", "graphics.exportTemplate")
        } else if (c.isVideo && c.kind === "media") {
            const media = mediaPool.get(c.path) || {}
            const fps = timeline.fps || 30
            // A picture that isn't the sequence's size: fit it first.
            if (media.mediaWidth > 0 && (media.mediaWidth !== timeline.frameWidth || media.mediaHeight !== timeline.frameHeight) && !c.fit)
                out.push("clip.scaleToFrame")
            // A long take: find its cuts.
            if (c.length > fps * 60)
                out.push("clip.sceneDetect")
            if (Math.abs((c.speed || 1) - 1) < 1e-6)
                out.push("clip.speed")
            out.push("clip.addFrameHold", "clip.makeSubclip")
        } else if (!c.isVideo && c.kind === "media") {
            if (!fx.some(t => t === "loudness" || t === "loudnessNormalize"))
                out.push("clip.loudnessNormalize")
            if (c.soundType === "dialogue" || c.soundType === undefined || c.soundType === "")
                out.push("clip.autoEqSpeech")
            out.push("clip.truncateSilence", "clip.audioGain")
        }
        return out.filter(id => Ui.commandLabel(id) !== "").slice(0, 3)
    }
    function speedOf(list) {
        let speed = -2, reverse = false, same = true
        for (const id of list) {
            // The clip's own values alone (no effect listed): timeline.clip()
            // turned every effect of each selected clip into JS for these two.
            const head = timeline.clipJson(id, -1, ["\u0001"])
            const c = head.length ? JSON.parse(head[0]) : {}
            if (!c.clipId)
                continue
            if (speed === -2) { speed = c.speed; reverse = !!c.reverse }
            else if (Math.abs(c.speed - speed) > 1e-6 || !!c.reverse !== reverse) same = false
        }
        return { speed: speed, reverse: reverse, same: same, any: speed !== -2 }
    }

    function set(type, key, value) { timeline.setSharedProperty(ids, type, key, value, program.position) }
    function setSpeed(percent) {
        if (percent > 0)
            timeline.setSpeed(ids, percent / 100, speedInfo.reverse, false)
    }
    function toggle(type, open) {
        const next = Object.assign({}, collapsed)
        next[type] = open
        collapsed = next
    }
    function videoIds() { return ids.filter(id => timeline.clipIsVideo(id)) }
    function adjustSpeed() {
        if (mode === "source" && sourcePath !== "")
            speedDialog.openForMedia([sourcePath])
        else
            Ui.run("clip.speed")
    }
    // Every section as one undo step.
    function resetAll() {
        timeline.beginGesture()
        for (const g of groups)
            if (shownTab === "video" ? g.video : shownTab === "audio" ? !g.video : true)
                timeline.resetSharedProperties(ids, g.type)
        timeline.endGesture()
    }

    Text {
        objectName: "propertiesEmpty"
        anchors.centerIn: parent
        width: parent.width - 32
        visible: panel.ids.length === 0
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: qsTr("Select a clip in the timeline to see and edit its properties.")
        color: Style.textFaint
        font.pixelSize: Style.small
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        visible: panel.ids.length > 0
        spacing: 6

        // Name, Clip | Source, and the ⋯ menu.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Icon { name: panel.hasVideo ? "film" : "wave"; size: 16; color: Style.accentInk }
            Text {
                objectName: "propertiesTitle"
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: panel.ids.length > 1 ? qsTr("%n clips selected", "", panel.ids.length) : (panel.clipData.name || "")
                color: Style.text
                font.pixelSize: Style.body
                font.weight: Font.DemiBold
            }
            IconButton {
                objectName: "propertiesClipMode"
                icon: "clipBars"; text: qsTr("Clip"); chip: true
                tip: qsTr("The selected timeline clip")
                checked: panel.mode === "clip"
                onClicked: panel.mode = "clip"
            }
            IconButton {
                objectName: "propertiesSourceMode"
                icon: "sourceClip"; text: qsTr("Source"); chip: true
                tip: qsTr("The master clip in the project, shared by every use of it")
                enabled: panel.sourcePath !== ""
                checked: panel.mode === "source"
                onClicked: panel.mode = "source"
            }
            IconButton {
                objectName: "propertiesMore"
                icon: "more"; tip: qsTr("More")
                onClicked: moreMenu.popup(this, 0, height)
            }
        }
        PMenu {
            id: moreMenu
            PMenuItem { text: qsTr("Reset All Properties"); enabled: panel.mode === "clip"; onTriggered: panel.resetAll() }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Open in Effect Controls"); onTriggered: Ui.showPanel("effectControls") }
            PMenuItem { text: qsTr("Color Studio"); enabled: panel.hasVideo; onTriggered: Ui.showPanel("lumetri") }
            PMenuItem { text: qsTr("Essential Sound"); enabled: panel.hasAudio; onTriggered: Ui.showPanel("sound") }
            PMenuItem { command: "clip.revealInProject" }
            PMenuSeparator {}
            PMenuItem {
                objectName: "propertiesShowSuggestions"
                text: qsTr("Show Suggestions")
                checkable: true
                checked: typeof prefs !== "undefined" && prefs.propertiesSuggestions !== false
                onTriggered: prefs.set("propertiesSuggestions", checked)
            }
        }

        // The tabs (Clip mode).
        Row {
            Layout.fillWidth: true
            visible: panel.mode === "clip"
            Repeater {
                model: [
                    { id: "video", label: qsTr("Video"), icon: "film" },
                    { id: "audio", label: qsTr("Audio"), icon: "wave" },
                    { id: "effects", label: qsTr("Effects"), icon: "fx" },
                    { id: "captions", label: qsTr("Captions"), icon: "ccBox" },
                    { id: "templates", label: qsTr("Templates"), icon: "template" },
                    { id: "info", label: qsTr("Info"), icon: "info" }
                ]
                delegate: Item {
                    id: tabItem
                    required property var modelData
                    readonly property bool on: panel.tabEnabled(modelData.id)
                    readonly property bool current: panel.shownTab === modelData.id
                    objectName: "propertiesTab_" + modelData.id
                    width: parent.parent.width / 6
                    height: 42
                    Icon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 3
                        name: tabItem.modelData.icon
                        size: 16
                        color: !tabItem.on ? Style.textFaint : tabItem.current ? Style.text : Style.textDim
                    }
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 21
                        text: tabItem.modelData.label
                        color: !tabItem.on ? Style.textFaint : tabItem.current ? Style.text : Style.textDim
                        font.pixelSize: Style.small
                        width: Math.min(implicitWidth, tabItem.width - 2)
                        elide: Text.ElideRight
                    }
                    Rectangle {
                        anchors.bottom: parent.bottom
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: parent.width * 0.6
                        height: 2
                        visible: tabItem.current
                        color: Style.text
                    }
                    MouseArea { anchors.fill: parent; enabled: tabItem.on; onClicked: panel.tab = tabItem.modelData.id }
                    // A page tab to screen readers and the keyboard: Tab to it,
                    // Left/Right to the next enabled one, Space to show it.
                    activeFocusOnTab: tabItem.on
                    Accessible.role: Accessible.PageTab
                    Accessible.name: tabItem.modelData.label || tabItem.modelData.id
                    Accessible.selected: tabItem.current
                    Accessible.onPressAction: if (tabItem.on) panel.tab = tabItem.modelData.id
                    Keys.onSpacePressed: if (tabItem.on) panel.tab = tabItem.modelData.id
                    Keys.onReturnPressed: if (tabItem.on) panel.tab = tabItem.modelData.id
                    Keys.onLeftPressed: panel.stepTab(tabItem.modelData.id, -1)
                    Keys.onRightPressed: panel.stepTab(tabItem.modelData.id, 1)
                    Rectangle { anchors.fill: parent; anchors.margins: 1; color: "transparent"; border.color: Style.accent; visible: tabItem.activeFocus; radius: 3 }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Style.border; visible: panel.mode === "clip" }

        // Suggested next steps for this clip.
        Flow {
            objectName: "propertiesSuggestions"
            Layout.fillWidth: true
            visible: panel.suggestions.length > 0
            spacing: 4
            Text {
                text: qsTr("Suggested")
                color: Style.textDim
                font.pixelSize: Style.small
                height: 22
                verticalAlignment: Text.AlignVCenter
                rightPadding: 2
            }
            Repeater {
                model: panel.suggestions
                PButton {
                    required property string modelData
                    objectName: "suggestion_" + modelData
                    text: Ui.commandLabel(modelData).replace(/…$/, "").replace(/\.\.\.$/, "")
                    enabled: Ui.commandEnabled(modelData)
                    onClicked: Ui.run(modelData)
                }
            }
            IconButton {
                objectName: "propertiesHideSuggestions"
                icon: "close"
                tip: qsTr("Hide suggestions (⋯ > Show Suggestions brings them back)")
                onClicked: prefs.set("propertiesSuggestions", false)
            }
        }

        Flickable {
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            // WheelScroller + PScrollBar handle scrolling so drags select text in fields (#77).
            interactive: false
            contentHeight: column.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            Column {
                id: column
                width: parent.width
                spacing: 2
                Text {
                    width: parent.width
                    visible: panel.ids.length > 1 && panel.mode === "clip"
                    wrapMode: Text.Wrap
                    text: qsTr("Changes apply to every selected clip; a dash marks values that differ.")
                    color: Style.textFaint
                    font.pixelSize: Style.small
                }

                // ---- A graphic's layer: Text, Align and Transform, Appearance,
                // as Premiere 25's Properties panel shows for a title ----
                Column {
                    id: graphicProps
                    objectName: "propertiesGraphic"
                    width: column.width
                    spacing: 4
                    readonly property int clipId: panel.ids.length === 1 ? panel.ids[0] : 0
                    visible: panel.mode === "clip" && panel.shownTab === "video" && clipId !== 0 && panel.clipData.kind === "title" && target !== null
                    // The text target (else the first target) of the title.
                    readonly property var target: {
                        const list = (panel.clipData.effects || []).filter(e => e.type === "text" || e.type === "shape")
                        return list.find(e => e.type === "text") || list[0] || null
                    }
                    readonly property bool isText: target !== null && target.type === "text"
                    function num(k, fallback) { const q = target ? target.params.find(q => q.key === k) : null; return q ? q.value : fallback }
                    function str(k, fallback) { const q = target && target.strings ? target.strings.find(q => q.key === k) : null; return q ? q.value : fallback }
                    function setNum(k, v) { timeline.setParam(clipId, target.index, k, v, program.position) }
                    function setStr(k, v) { timeline.setString(clipId, target.index, k, v) }
                    component Heading: Text {
                        topPadding: 6
                        color: Style.text
                        font.pixelSize: Style.small
                        font.weight: Font.DemiBold
                    }
                    // Rename Layer (Premiere 25.2): the name Graphics Studio lists.
                    RowLayout {
                        width: parent.width
                        spacing: 6
                        Text { text: qsTr("Layer"); color: Style.textDim; font.pixelSize: Style.small }
                        PTextField {
                            id: layerNameField
                            objectName: "propertiesLayerName"
                            Layout.fillWidth: true
                            text: graphicProps.str("layerName", "")
                            placeholderText: graphicProps.isText ? (graphicProps.str("text", "") || qsTr("Text")).split("\n")[0] : qsTr("Shape")
                            onEditingFinished: if (text.trim() !== graphicProps.str("layerName", "")) graphicProps.setStr("layerName", text.trim())
                        }
                    }
                    Heading { text: qsTr("Text"); visible: graphicProps.isText }
                    RowLayout {
                        visible: graphicProps.isText
                        width: parent.width
                        spacing: 4
                        PComboBox {
                            objectName: "propertiesFont"
                            Layout.fillWidth: true
                            boxed: true
                            readonly property var families: Ui.fontFamilies()
                            readonly property string fontName: graphicProps.str("font", "Noto Sans")
                            model: families
                            currentIndex: families.indexOf(fontName)
                            displayText: currentIndex >= 0 ? currentText : qsTr("%1 (not installed)").arg(fontName)
                            // Typing to search assigns currentIndex: bind it again.
                            onActivated: (index) => { graphicProps.setStr("font", families[index]); currentIndex = Qt.binding(() => families.indexOf(fontName)) }
                        }
                        PTextField {
                            objectName: "propertiesFontSize"
                            Layout.preferredWidth: 52
                            text: Math.round(graphicProps.num("size", 96))
                            validator: IntValidator { bottom: 4; top: 1000 }
                            onEditingFinished: graphicProps.setNum("size", parseInt(text))
                        }
                    }
                    Row {
                        visible: graphicProps.isText
                        spacing: 2
                        Repeater {
                            model: [{ label: "B", key: "weight", on: () => graphicProps.str("weight", "Bold") === "Bold" || graphicProps.str("weight", "Bold") === "Black",
                                      flip: () => graphicProps.setStr("weight", graphicProps.str("weight", "Bold") === "Regular" ? "Bold" : "Regular"), tip: qsTr("Bold") },
                                    { label: "I", key: "style", on: () => graphicProps.str("style", "Normal") === "Italic",
                                      flip: () => graphicProps.setStr("style", graphicProps.str("style", "Normal") === "Italic" ? "Normal" : "Italic"), tip: qsTr("Italic") },
                                    { label: "U", key: "underline", on: () => graphicProps.num("underline", 0) >= 0.5,
                                      flip: () => graphicProps.setNum("underline", graphicProps.num("underline", 0) >= 0.5 ? 0 : 1), tip: qsTr("Underline") }]
                            IconButton {
                                required property var modelData
                                width: 26; height: 22
                                text: modelData.label
                                checked: { timeline.historyIndex; return modelData.on() }
                                tip: modelData.tip
                                onClicked: modelData.flip()
                            }
                        }
                        Item { width: 10; height: 1 }
                        Repeater {
                            model: [{ value: "Left", tip: qsTr("Left align text") }, { value: "Center", tip: qsTr("Center align text") },
                                    { value: "Right", tip: qsTr("Right align text") }, { value: "Justify Left", tip: qsTr("Justify") }]
                            IconButton {
                                required property var modelData
                                objectName: "propertiesAlign" + modelData.value.replace(" ", "")
                                width: 26; height: 22
                                icon: modelData.value === "Left" ? "textLeft" : modelData.value === "Center" ? "textCenter" : modelData.value === "Right" ? "textRight" : "textJustify"
                                checked: graphicProps.str("align", "Center") === modelData.value
                                tip: modelData.tip
                                onClicked: graphicProps.setStr("align", modelData.value)
                            }
                        }
                    }
                    Heading { text: qsTr("Align and Transform") }
                    Row {
                        spacing: 2
                        Repeater {
                            model: [{ how: "left", tip: qsTr("Align Left") }, { how: "hcenter", tip: qsTr("Align Center Horizontally") },
                                    { how: "right", tip: qsTr("Align Right") }, { how: "top", tip: qsTr("Align Top") },
                                    { how: "vcenter", tip: qsTr("Align Center Vertically") }, { how: "bottom", tip: qsTr("Align Bottom") }]
                            AlignButton {
                                required property var modelData
                                objectName: "propertiesAlignLayer_" + modelData.how
                                how: modelData.how
                                tip: modelData.tip
                                onClicked: timeline.alignLayers(graphicProps.clipId, [graphicProps.target.index], modelData.how, program.position)
                            }
                        }
                    }
                    Heading { text: qsTr("Appearance") }
                    Repeater {
                        model: [{ on: "fillOn", color: "color", label: qsTr("Fill") }, { on: "strokeOn", color: "outlineColor", label: qsTr("Stroke") },
                                { on: "shadowOn", color: "shadowColor", label: qsTr("Shadow") }]
                        RowLayout {
                            required property var modelData
                            width: graphicProps.width
                            spacing: 6
                            readonly property bool active: graphicProps.num(modelData.on, modelData.on === "fillOn" ? 1 : 0) >= 0.5
                            PCheckBox {
                                objectName: "propertiesAppearance_" + modelData.on
                                text: modelData.label
                                checked: parent.active
                                onToggled: graphicProps.setNum(modelData.on, checked ? 1 : 0)
                            }
                            Item { Layout.fillWidth: true }
                            ColorSwatch {
                                allowNone: true
                                isNone: !parent.active
                                value: graphicProps.str(modelData.color, "#ffffff")
                                dropperPurpose: "swatch:properties:" + modelData.color
                                onEdited: (v) => { graphicProps.setStr(modelData.color, v); if (!parent.active) graphicProps.setNum(modelData.on, 1) }
                                onCleared: graphicProps.setNum(modelData.on, 0)
                            }
                        }
                    }
                    // #86: Text Background (solid box or per-line highlight with color, opacity, padding, corner radius).
                    Column {
                        visible: graphicProps.isText
                        width: graphicProps.width
                        spacing: 4
                        readonly property bool bgActive: graphicProps.num("bgOpacity", 0) > 0
                        RowLayout {
                            width: parent.width
                            spacing: 6
                            PCheckBox {
                                objectName: "propertiesAppearance_bgOn"
                                text: qsTr("Background")
                                checked: parent.parent.bgActive
                                onToggled: graphicProps.setNum("bgOpacity", checked ? 75 : 0)
                            }
                            Item { Layout.fillWidth: true }
                            ColorSwatch {
                                allowNone: true
                                isNone: !parent.parent.bgActive
                                value: graphicProps.str("bgColor", "#000000")
                                dropperPurpose: "swatch:properties:bgColor"
                                onEdited: (v) => { graphicProps.setStr("bgColor", v); if (!parent.parent.bgActive) graphicProps.setNum("bgOpacity", 75) }
                                onCleared: graphicProps.setNum("bgOpacity", 0)
                            }
                        }
                        RowLayout {
                            visible: parent.bgActive
                            width: parent.width
                            spacing: 6
                            Text { text: qsTr("Opacity"); color: Style.textDim; font.pixelSize: Style.small; Layout.preferredWidth: 56 }
                            PSlider {
                                Layout.fillWidth: true; from: 0; to: 100
                                value: graphicProps.num("bgOpacity", 75)
                                onMoved: graphicProps.setNum("bgOpacity", Math.round(value))
                            }
                            Text { text: Math.round(graphicProps.num("bgOpacity", 75)) + "%"; color: Style.text; font.pixelSize: Style.small; Layout.preferredWidth: 32; horizontalAlignment: Text.AlignRight }
                        }
                        RowLayout {
                            visible: parent.bgActive
                            width: parent.width
                            spacing: 6
                            Text { text: qsTr("Padding"); color: Style.textDim; font.pixelSize: Style.small; Layout.preferredWidth: 56 }
                            PSlider {
                                Layout.fillWidth: true; from: 0; to: 200
                                value: graphicProps.num("bgPadding", 30)
                                onMoved: graphicProps.setNum("bgPadding", Math.round(value))
                            }
                            Text { text: Math.round(graphicProps.num("bgPadding", 30)) + "%"; color: Style.text; font.pixelSize: Style.small; Layout.preferredWidth: 32; horizontalAlignment: Text.AlignRight }
                        }
                        RowLayout {
                            visible: parent.bgActive
                            width: parent.width
                            spacing: 6
                            Text { text: qsTr("Radius"); color: Style.textDim; font.pixelSize: Style.small; Layout.preferredWidth: 56 }
                            PSlider {
                                Layout.fillWidth: true; from: 0; to: 120
                                value: graphicProps.num("bgRadius", 0)
                                onMoved: graphicProps.setNum("bgRadius", Math.round(value))
                            }
                            Text { text: Math.round(graphicProps.num("bgRadius", 0)); color: Style.text; font.pixelSize: Style.small; Layout.preferredWidth: 32; horizontalAlignment: Text.AlignRight }
                        }
                        PCheckBox {
                            objectName: "propertiesAppearance_bgPerLine"
                            visible: parent.bgActive
                            text: qsTr("Per-Line Highlight")
                            checked: graphicProps.num("bgPerLine", 0) >= 0.5
                            onToggled: graphicProps.setNum("bgPerLine", checked ? 1 : 0)
                        }
                    }
                }

                // ---- Video and Audio: the shared properties ----
                // Keyed by count, sections reading their entry: a fresh
                // array on every value change (each step of a drag) rebuilt
                // every section and dropped the control being dragged.
                // Sections past the shown count are parked hidden rather than
                // destroyed (up to 32): going between a plain clip and one
                // with 14 effects made and destroyed 13 sections each time.
                Repeater {
                    id: groupRepeater
                    property int spare: 0
                    readonly property int needed: panel.shownGroups.length
                    onNeededChanged: if (needed > spare) spare = Math.min(32, needed)
                    model: Math.max(needed, spare)
                    delegate: Column {
                        id: group
                        required property int index
                        visible: index < groupRepeater.needed
                        // Taken only when it's another object (shareGroups
                        // keeps unchanged ones).
                        readonly property var source: panel.shownGroups[index] || panel.noGroup
                        property var modelData: panel.noGroup
                        onSourceChanged: if (source !== modelData) modelData = source
                        Component.onCompleted: modelData = source
                        width: column.width
                        spacing: 2
                        // Applied effects' cards start folded: a clip with several
                        // would otherwise bury Transform under their controls.
                        readonly property bool open: panel.collapsed[modelData.type] === undefined ? !modelData.applied : !panel.collapsed[modelData.type]
                        Rectangle {
                            width: parent.width
                            height: 24
                            color: Style.panelAlt
                            radius: 3
                            Text {
                                x: 6
                                anchors.verticalCenter: parent.verticalCenter
                                text: (group.open ? "▾ " : "▸ ") + (group.modelData.type === "motion" ? qsTr("Transform") : group.modelData.name)
                                color: Style.text
                                font.pixelSize: Style.small
                                font.weight: Font.DemiBold
                            }
                            MouseArea { objectName: "propertiesCard_" + group.modelData.type; anchors.fill: parent; onClicked: panel.toggle(group.modelData.type, group.open) }
                            // An effect shown here (Color Mode, an applied effect) turns on and off as a whole.
                            PCheckBox {
                                objectName: "propertiesOn_" + group.modelData.type
                                visible: group.modelData.type === "colorMode" || !!group.modelData.applied
                                anchors.right: groupReset.left
                                anchors.verticalCenter: parent.verticalCenter
                                checked: group.modelData.enabled !== false
                                onToggled: timeline.setSharedEffectEnabled(panel.ids, group.modelData.type, checked)
                            }
                            IconButton {
                                id: groupReset
                                objectName: "propertiesReset_" + group.modelData.type
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                icon: "resetArrow"; iconSize: 14
                                tip: qsTr("Reset %1").arg(group.modelData.type === "motion" ? qsTr("Transform") : group.modelData.name)
                                onClicked: timeline.resetSharedProperties(panel.ids, group.modelData.type)
                            }
                        }
                        // Transform's Fill and Fit, made for Transform alone.
                        Loader {
                            active: group.modelData.type === "motion"
                            visible: active && group.open
                            sourceComponent: Row {
                                spacing: 6
                                leftPadding: 4
                                IconButton {
                                    objectName: "propertiesFill"
                                    icon: "fillFrame"; text: qsTr("Fill"); chip: true
                                    tip: qsTr("Scale to fill the frame, edges cropped")
                                    onClicked: timeline.fitToFrame(panel.videoIds(), true)
                                }
                                IconButton {
                                    objectName: "propertiesFit"
                                    icon: "fitFrame"; text: qsTr("Fit"); chip: true
                                    tip: qsTr("Scale so the whole picture shows")
                                    onClicked: timeline.fitToFrame(panel.videoIds(), false)
                                }
                                }
                        }
                        Repeater {
                            model: group.open ? (group.modelData.params || []).length : 0
                            delegate: RowLayout {
                                id: prop
                                required property int index
                                readonly property var source: (group.modelData.params || [])[index] || panel.noParam
                                property var modelData: panel.noParam
                                onSourceChanged: if (source !== modelData) modelData = source
                                Component.onCompleted: modelData = source
                                width: group.width
                                height: 24
                                spacing: 8
                                readonly property bool isChoice: (modelData.choices || []).length > 0
                                readonly property bool isSwitch: !isChoice && modelData.min === 0 && modelData.max === 1 && modelData.step === 1
                                // Color Mode's Luminance, Chroma and Detail: a sub-heading
                                // with its own switch and reset.
                                readonly property bool isSection: group.modelData.type === "colorMode" && /On$/.test(modelData.key)
                                function resetSection() {
                                    // Copied first: each change rebuilds the groups, and this row with them.
                                    const owner = panel, type = group.modelData.type, params = group.modelData.params, todo = []
                                    for (let i = params.findIndex(p => p.key === prop.modelData.key) + 1; i < params.length && !/On$/.test(params[i].key); ++i)
                                        todo.push([params[i].key, params[i].defaultValue])
                                    timeline.beginGesture() // one undo step for the section
                                    for (const [key, value] of todo)
                                        owner.set(type, key, value)
                                    timeline.endGesture()
                                }
                                // Premiere 25.2's keyframe button beside each value:
                                // the stopwatch, on for every selected clip at once.
                                IconButton {
                                    objectName: "propertyKey_" + group.modelData.type + "_" + prop.modelData.key
                                    visible: !prop.isChoice && !prop.isSwitch && !prop.isSection
                                    Layout.preferredWidth: 18
                                    icon: prop.modelData.animated ? "stopwatchOn" : "stopwatch"; iconSize: 12
                                    tip: prop.modelData.animated ? qsTr("Turn off animation") : qsTr("Toggle animation")
                                    onClicked: timeline.setSharedAnimated(panel.ids, group.modelData.type, prop.modelData.key, !prop.modelData.animated, program.position)
                                }
                                Text {
                                    Layout.preferredWidth: Math.min(130, group.width * 0.45)
                                    Layout.fillWidth: prop.isSection
                                    text: prop.modelData.label + (prop.modelData.animated ? " ◆" : "")
                                    color: prop.isSection ? Style.text : Style.textDim
                                    font.pixelSize: Style.small
                                    font.weight: prop.isSection ? Font.DemiBold : Font.Normal
                                    elide: Text.ElideRight
                                }
                                IconButton {
                                    objectName: "propertiesSectionReset_" + prop.modelData.key
                                    visible: prop.isSection
                                    icon: "resetArrow"; iconSize: 13
                                    tip: qsTr("Reset %1").arg(prop.modelData.label)
                                    onClicked: prop.resetSection()
                                }
                                HotNumber {
                                    objectName: "property_" + group.modelData.type + "_" + prop.modelData.key
                                    visible: !prop.isChoice && !prop.isSwitch
                                    Layout.fillWidth: true
                                    value: prop.modelData.value
                                    mixed: prop.modelData.mixed
                                    from: prop.modelData.min
                                    to: prop.modelData.max
                                    step: prop.modelData.step
                                    decimals: prop.modelData.decimals
                                    suffix: prop.modelData.suffix
                                    onEdited: (v) => panel.set(group.modelData.type, prop.modelData.key, v)
                                }
                                PComboBox {
                                    visible: prop.isChoice
                                    Layout.fillWidth: true
                                    model: prop.isChoice ? (prop.modelData.mixed ? ["—"].concat(prop.modelData.choices) : prop.modelData.choices) : []
                                    currentIndex: prop.modelData.mixed ? 0 : Math.round(prop.modelData.value)
                                    onActivated: (index) => {
                                        const value = prop.modelData.mixed ? index - 1 : index
                                        if (value >= 0)
                                            panel.set(group.modelData.type, prop.modelData.key, value)
                                    }
                                }
                                // Premiere 25.2's White Balance Selector beside Temperature:
                                // a gray picked in the Program Monitor comes out neutral.
                                IconButton {
                                    objectName: "propertiesWhiteBalance"
                                    visible: group.modelData.type === "colorMode" && prop.modelData.key === "temperature"
                                    icon: "eyedropper"; iconSize: 13
                                    checked: ScopeSource.picking && ScopeSource.pickPurpose === "wb:properties"
                                    tip: qsTr("White Balance Selector: click something gray in the Program Monitor")
                                    onClicked: {
                                        if (ScopeSource.picking && ScopeSource.pickPurpose === "wb:properties")
                                            ScopeSource.cancelPick()
                                        else
                                            ScopeSource.startPick("wb:properties")
                                    }
                                }
                                PCheckBox {
                                    objectName: "property_" + group.modelData.type + "_" + prop.modelData.key
                                    visible: prop.isSwitch
                                    Layout.fillWidth: !prop.isSection
                                    text: prop.modelData.mixed ? "—" : ""
                                    checked: !prop.modelData.mixed && prop.modelData.value >= 0.5
                                    onToggled: panel.set(group.modelData.type, prop.modelData.key, checked ? 1 : 0)
                                }
                            }
                        }
                        Loader {
                            active: group.modelData.type === "colorMode"
                            visible: active && group.open
                            sourceComponent: PButton {
                                text: qsTr("Color Controls")
                                iconName: "colorControls"
                                onClicked: Ui.showPanel("lumetri")
                            }
                        }
                    }
                }

                // ---- Masks: a card per mask (Premiere 26), on any effect or
                // unassigned. Keyed by count: a drag on Feather updates the
                // card in place rather than rebuilding it under the pointer.
                // Parked past the shown count as the sections are (up to 8).
                Repeater {
                    id: maskRepeater
                    property int spare: 0
                    readonly property int needed: panel.mode === "clip" && panel.shownTab === "video" ? panel.masks.length : 0
                    onNeededChanged: if (needed > spare) spare = Math.min(8, needed)
                    model: Math.max(needed, spare)
                    delegate: Column {
                        id: maskCard
                        required property int index
                        visible: index < maskRepeater.needed
                        readonly property var source: index < maskRepeater.needed ? panel.masks[index] || panel.noMask : panel.noMask
                        property var m: panel.noMask
                        onSourceChanged: if (source !== m) m = source
                        Component.onCompleted: m = source
                        readonly property string key: "mask:" + m.effect + ":" + m.slot
                        readonly property bool open: panel.collapsed[key] !== true
                        readonly property int clipId: panel.maskClip
                        function set(suffix, v) { timeline.setParam(clipId, m.effect, Ui.maskKey(m.slot, suffix), v, program.position) }
                        width: column.width
                        spacing: 2
                        Rectangle {
                            width: parent.width
                            height: 24
                            color: Style.panelAlt
                            radius: 3
                            Text {
                                x: 6
                                width: parent.width - 60
                                anchors.verticalCenter: parent.verticalCenter
                                text: (maskCard.open ? "▾ " : "▸ ") + maskCard.m.name + "  ·  " + maskCard.m.effectName
                                color: Style.text
                                font.pixelSize: Style.small
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            MouseArea {
                                objectName: "propertiesMask_" + maskCard.index
                                anchors.fill: parent
                                onClicked: { const next = Object.assign({}, panel.collapsed); next[maskCard.key] = maskCard.open; panel.collapsed = next }
                                onDoubleClicked: Ui.pickMask(maskCard.clipId, maskCard.m.effect, maskCard.m.slot)
                            }
                            IconButton {
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                icon: "trash"; iconSize: 13
                                tip: qsTr("Delete the mask")
                                onClicked: timeline.deleteMask(maskCard.clipId, maskCard.m.effect, maskCard.m.slot)
                            }
                        }
                        // Tracker: back, both ways, forward, by the mask's own method.
                        RowLayout {
                            visible: maskCard.open
                            width: parent.width
                            spacing: 4
                            Text { Layout.preferredWidth: Math.min(130, maskCard.width * 0.45); text: qsTr("Tracker"); color: Style.textDim; font.pixelSize: Style.small }
                            Repeater {
                                model: [{ icon: "playBack", dir: -1, tip: qsTr("Track backward") }, { icon: "playAround", dir: 0, tip: qsTr("Track bi-directionally") },
                                        { icon: "play", dir: 1, tip: qsTr("Track forward") }]
                                IconButton {
                                    required property var modelData
                                    objectName: "propertiesMaskTrack_" + modelData.dir
                                    icon: modelData.icon; iconSize: 12; tip: modelData.tip
                                    enabled: !timeline.maskTracking
                                    onClicked: {
                                        const own = timeline.maskTrackMethod(maskCard.clipId, maskCard.m.effect, maskCard.m.slot)
                                        timeline.trackMask(maskCard.clipId, program.position, modelData.dir, true, own >= 0 ? own : (prefs.maskTrackMethod || 0),
                                                           maskCard.m.effect, maskCard.m.slot)
                                    }
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: timeline.maskTracking ? qsTr("%1%").arg(Math.round(timeline.maskTrackProgress * 100)) : maskCard.m.tracked ? qsTr("Tracked") : ""
                                color: Style.textFaint; font.pixelSize: Style.small
                            }
                        }
                        Repeater {
                            model: maskCard.open ? [{ k: "Feather", label: qsTr("Feather"), from: 0, to: 1000, suffix: "" },
                                                    { k: "Opacity", label: qsTr("Opacity"), from: 0, to: 100, suffix: " %" },
                                                    { k: "Expansion", label: qsTr("Expansion"), from: -1000, to: 1000, suffix: "" }] : []
                            RowLayout {
                                required property var modelData
                                width: maskCard.width
                                height: 24
                                spacing: 8
                                Text { Layout.preferredWidth: Math.min(130, maskCard.width * 0.45); text: modelData.label; color: Style.textDim; font.pixelSize: Style.small }
                                HotNumber {
                                    objectName: "propertiesMask" + modelData.k
                                    Layout.fillWidth: true
                                    value: maskCard.m[modelData.k.toLowerCase()] || 0
                                    from: modelData.from; to: modelData.to; decimals: 1; suffix: modelData.suffix
                                    onEdited: (v) => maskCard.set(modelData.k, v)
                                }
                            }
                        }
                        RowLayout {
                            visible: maskCard.open
                            width: parent.width
                            height: 24
                            spacing: 8
                            Text { Layout.preferredWidth: Math.min(130, maskCard.width * 0.45); text: qsTr("Blend Mode"); color: Style.textDim; font.pixelSize: Style.small }
                            PComboBox {
                                objectName: "propertiesMaskBlend"
                                Layout.fillWidth: true
                                model: [qsTr("Add"), qsTr("Subtract"), qsTr("Intersect"), qsTr("Difference")]
                                currentIndex: maskCard.m.blend || 0
                                onActivated: (i) => maskCard.set("Blend", i)
                            }
                        }
                        PCheckBox {
                            objectName: "propertiesMaskInvert"
                            visible: maskCard.open
                            text: qsTr("Inverted")
                            checked: !!maskCard.m.invert
                            onToggled: maskCard.set("Invert", checked ? 1 : 0)
                        }
                    }
                }

                // Speed: the clips' own, not an effect's.
                Rectangle {
                    width: parent.width
                    height: 24
                    visible: panel.mode === "clip" && panel.speedInfo.any && (panel.shownTab === "video" || (panel.shownTab === "audio" && !panel.hasVideo))
                    color: Style.panelAlt
                    radius: 3
                    Text { x: 6; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Speed"); color: Style.text; font.pixelSize: Style.small; font.weight: Font.DemiBold }
                }
                RowLayout {
                    width: parent.width
                    height: 24
                    visible: panel.mode === "clip" && panel.speedInfo.any && (panel.shownTab === "video" || (panel.shownTab === "audio" && !panel.hasVideo))
                    spacing: 8
                    Text { Layout.preferredWidth: Math.min(130, parent.width * 0.45); text: qsTr("Speed"); color: Style.textDim; font.pixelSize: Style.small }
                    HotNumber {
                        objectName: "propertySpeed"
                        Layout.fillWidth: true
                        value: Math.abs(panel.speedInfo.speed) * 100
                        mixed: !panel.speedInfo.same
                        from: 1
                        to: 10000
                        decimals: 0
                        suffix: " %"
                        // Applied once, on release: each step re-lays out the
                        // clips (and at the media's end only repeats a warning).
                        live: false
                        onEdited: (v) => panel.setSpeed(v)
                    }
                }

                // ---- Effects: Premiere 27's effect cards ----
                // The clip's video effects, its sound's audio effects and the
                // masks on Opacity, each a card: switch, reset and remove in
                // the header, the values inside, drag the header to change
                // the order they process in.
                Column {
                    id: cards
                    width: parent.width
                    spacing: 4
                    visible: panel.mode === "clip" && panel.shownTab === "effects"
                    // Made while the Effects tab shows: every card rebound on
                    // each edit behind the other tabs.
                    readonly property var videoFx: visible && panel.clipData.isVideo ? (panel.clipData.effects || []).filter(e => !e.intrinsic && e.type !== "masks") : []
                    readonly property var audioFx: visible ? (panel.audioData.effects || []).filter(e => !e.intrinsic) : []
                    readonly property var opacityFx: panel.clipData.isVideo ? (panel.clipData.effects || []).find(e => e.type === "opacity") : undefined
                    readonly property var opacityMasks: visible && opacityFx ? timeline.masksOf(panel.clipData.clipId, -1) : []
                    Text {
                        width: parent.width
                        visible: cards.videoFx.length === 0 && cards.audioFx.length === 0 && cards.opacityMasks.length === 0
                        wrapMode: Text.Wrap
                        text: qsTr("No effects applied. Drag one from the Effects panel onto the clip, or add one here.")
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    CardSection { title: qsTr("Video Effects"); clipId: panel.clipData.clipId || 0; list: cards.videoFx }
                    CardSection { title: qsTr("Audio Effects"); clipId: panel.audioData.clipId || 0; list: cards.audioFx }
                    Column {
                        width: parent.width
                        spacing: 4
                        visible: cards.opacityMasks.length > 0
                        SectionTitle { text: qsTr("Masks") }
                        // Keyed by count, as an effect card's masks.
                        Repeater {
                            model: cards.opacityMasks.length
                            MaskCard { required property int index; clipId: panel.clipData.clipId; fx: cards.opacityFx; effectIndex: -1; slot: cards.opacityMasks[index] || 1 }
                        }
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        topPadding: 4
                        PButton { text: qsTr("Add Effect…"); iconName: "plus"; onClicked: Ui.showPanel("effects") }
                        PButton { text: qsTr("Effect Controls"); onClicked: Ui.showPanel("effectControls") }
                    }
                }

                // ---- Captions: those over the clip on the active caption track ----
                Column {
                    width: parent.width
                    spacing: 4
                    visible: panel.mode === "clip" && panel.shownTab === "captions"
                    // Only while the Captions tab shows (it filtered on every
                    // refresh, each playback step included).
                    readonly property var over: panel.clipData.start === undefined || panel.shownTab !== "captions" ? []
                        : timeline.captions.filter(c => c.start < panel.clipData.start + panel.clipData.length && c.start + c.duration > panel.clipData.start)
                    Text {
                        width: parent.width
                        visible: parent.over.length === 0
                        wrapMode: Text.Wrap
                        text: qsTr("No captions over this clip on the active caption track.")
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    Repeater {
                        model: parent.over
                        delegate: ColumnLayout {
                            id: cap
                            required property var modelData
                            width: column.width
                            spacing: 2
                            Text { text: cap.modelData.timecode + " – " + cap.modelData.endTimecode; color: Style.textDim; font.pixelSize: Style.small }
                            PTextField {
                                Layout.fillWidth: true
                                text: cap.modelData.text
                                onEditingFinished: if (text !== cap.modelData.text) timeline.setCaption(cap.modelData.id, cap.modelData.start, cap.modelData.duration, text)
                            }
                        }
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        PButton {
                            objectName: "propertiesAddCaption"
                            text: qsTr("Add Caption"); iconName: "plus"
                            onClicked: timeline.addCaption(Math.max(panel.clipData.start, program.position < panel.clipData.start + panel.clipData.length ? program.position : panel.clipData.start),
                                                           Math.min(panel.clipData.length, Math.round(3 * timeline.fps)), "")
                        }
                        PButton { text: qsTr("Text Panel"); onClicked: Ui.showPanel("text") }
                    }
                }

                // ---- Templates ----
                Column {
                    width: parent.width
                    spacing: 6
                    visible: panel.mode === "clip" && panel.shownTab === "templates"
                    Text {
                        width: parent.width
                        wrapMode: Text.Wrap
                        text: panel.clipData.kind === "graphic" || (panel.clipData.effects || []).some(e => e.type === "text")
                              ? qsTr("This clip is a graphic: edit it in Graphics Studio, or save it as a Motion Graphics template.")
                              : qsTr("Browse Motion Graphics templates and drag one above this clip.")
                        color: Style.textDim
                        font.pixelSize: Style.small
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        PButton { text: qsTr("Browse Templates"); iconName: "template"; onClicked: Ui.showPanel("templates") }
                        PButton { text: qsTr("Graphics Studio"); onClicked: Ui.showPanel("graphics") }
                    }
                }

                // ---- Info: the clip and its media ----
                GridLayout {
                    objectName: "propertiesInfo"
                    width: parent.width
                    columns: 2
                    columnSpacing: 10
                    rowSpacing: 3
                    visible: panel.mode === "clip" && panel.shownTab === "info"
                    readonly property var media: (panel.poolRevision, panel.sourcePath !== "" ? mediaPool.get(panel.sourcePath) : ({}))
                    readonly property var rows: [
                        [qsTr("Name"), panel.clipData.name || ""],
                        [qsTr("Track"), panel.clipData.trackName || ""],
                        [qsTr("Start"), panel.clipData.startTimecode || ""],
                        [qsTr("End"), panel.clipData.endTimecode || ""],
                        [qsTr("Duration"), panel.clipData.durationTimecode || ""],
                        [qsTr("Speed"), panel.speedInfo.any ? Math.round(Math.abs(panel.speedInfo.speed) * 10000) / 100 + " %" + (panel.speedInfo.reverse ? " " + qsTr("(reversed)") : "") : ""],
                        [qsTr("Video"), media.videoInfo || ""],
                        [qsTr("Audio"), media.audioInfo || ""],
                        [qsTr("Frame Rate"), media.fps > 0 && media.hasVideo && !media.isStill ? Math.round(media.fps * 1000) / 1000 + " fps" : ""],
                        [qsTr("Codec"), media.codec || ""],
                        [qsTr("Media Duration"), media.durationText || ""],
                        [qsTr("File"), panel.sourcePath]
                    ].filter(r => r[1] !== "")
                    Repeater {
                        model: parent.rows.length * 2
                        delegate: Text {
                            required property int index
                            readonly property var row: parent.rows[Math.floor(index / 2)]
                            Layout.fillWidth: index % 2 === 1
                            Layout.preferredWidth: index % 2 === 0 ? 96 : -1
                            text: row ? row[index % 2] : ""
                            color: index % 2 === 0 ? Style.textDim : Style.text
                            font.pixelSize: Style.small
                            wrapMode: index % 2 === 1 ? Text.WrapAnywhere : Text.NoWrap
                        }
                    }
                }

                // ---- Source: the master clip ----
                ColumnLayout {
                    objectName: "propertiesSource"
                    width: parent.width
                    spacing: 6
                    visible: panel.mode === "source"
                    readonly property var masters: (timeline.historyIndex, panel.sourcePath !== "" ? timeline.masterEffects(panel.sourcePath) : [])
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Changes here apply to the master clip, so every use of %1 in every sequence.").arg(panel.sourcePath.split("/").pop())
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: panel.hasVideo
                        Text { Layout.preferredWidth: 96; text: qsTr("Input LUT"); color: Style.textDim; font.pixelSize: Style.small }
                        InputLutBox {
                            objectName: "propertiesSourceLut"
                            Layout.fillWidth: true
                            value: (panel.poolRevision, panel.sourcePath !== "" ? mediaPool.inputLut(panel.sourcePath) : "")
                            onPicked: (path) => { mediaPool.setInputLut([panel.sourcePath], path); panel.poolRevision++ }
                        }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 6
                        PButton { text: qsTr("Speed/Duration…"); onClicked: speedDialog.openForMedia([panel.sourcePath]) }
                        PButton { text: qsTr("Audio Gain…"); visible: panel.hasAudio; onClicked: audioGainDialog.openForMedia([panel.sourcePath]) }
                        PButton { text: qsTr("Interpret Footage…"); onClicked: interpretDialog.openFor([panel.sourcePath]) }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        height: 24
                        color: Style.panelAlt
                        radius: 3
                        Text { x: 6; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Master Clip Effects"); color: Style.text; font.pixelSize: Style.small; font.weight: Font.DemiBold }
                        PCheckBox {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("On")
                            checked: (timeline.historyIndex, panel.sourcePath !== "" && timeline.masterEffectsEnabled(panel.sourcePath))
                            onToggled: timeline.setMasterEffectsEnabled([panel.sourcePath], checked)
                        }
                    }
                    Text {
                        visible: parent.masters.length === 0
                        text: qsTr("None. Drop an effect on the clip in the Project panel to add one.")
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    Repeater {
                        model: parent.masters
                        delegate: RowLayout {
                            id: master
                            required property var modelData
                            Layout.fillWidth: true
                            Text { Layout.fillWidth: true; text: master.modelData.name; color: master.modelData.enabled ? Style.text : Style.textFaint; font.pixelSize: Style.small; elide: Text.ElideRight }
                            IconButton {
                                icon: master.modelData.enabled ? "power" : "eyeOff"; iconSize: 13
                                checked: master.modelData.enabled
                                tip: master.modelData.enabled ? qsTr("Turn off") : qsTr("Turn on")
                                onClicked: timeline.setMasterEffectEnabled(panel.sourcePath, master.modelData.index, !master.modelData.enabled)
                            }
                            IconButton { icon: "trash"; iconSize: 13; tip: qsTr("Remove"); onClicked: timeline.removeMasterEffect(panel.sourcePath, master.modelData.index) }
                        }
                    }
                }
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Style.border }
        RowLayout {
            Layout.fillWidth: true
            PButton {
                objectName: "propertiesAdjustSpeed"
                text: qsTr("Adjust speed…")
                iconName: "speedGauge"
                enabled: panel.speedInfo.any
                onClicked: panel.adjustSpeed()
            }
            Item { Layout.fillWidth: true }
        }
    }

    // ---- The Effects tab's cards ----
    component SectionTitle: Text {
        topPadding: 4
        color: Style.textDim
        font.pixelSize: Style.small
        font.weight: Font.DemiBold
    }
    // A list of effect cards for one clip, in processing order.
    component CardSection: Column {
        id: section
        property string title
        property int clipId
        property var list: []
        // While a card is dragged: its index in `list` and where it'd land.
        property int dragFrom: -1
        property int dropAt: -1
        width: parent ? parent.width : 0
        spacing: 4
        visible: list.length > 0
        SectionTitle { text: section.title }
        Repeater {
            id: cardRepeater
            // Keyed by count, as the shared-property groups: a scrub on a card
            // replaces the list every step, which rebuilt every card (and
            // dropped the HotNumber being dragged after one step). Cards
            // past the count are parked hidden with their rows (up to 32),
            // not destroyed: going between a plain clip and one with 17
            // effects made every card and row again (165 ms).
            property int spare: 0
            readonly property int needed: section.list.length
            onNeededChanged: if (needed > spare) spare = Math.min(32, needed)
            model: Math.max(needed, spare)
            EffectCard {
                required property int index
                parked: index >= cardRepeater.needed
                clipId: section.clipId
                // Taken only when it's another object (Ui.shareClip keeps
                // an unchanged effect's); a parked card keeps its last.
                readonly property var source: section.list[index]
                onSourceChanged: if (source && source !== fx) fx = source
                Component.onCompleted: if (source) fx = source
                position: index
                owner: section
            }
        }
        // The slot a card dragged to `y` (in this column) lands in.
        function slotAt(y) {
            let slot = 0
            for (let i = 0; i < cardRepeater.needed; ++i) {
                const card = cardRepeater.itemAt(i)
                if (card && y > card.y + card.height / 2)
                    slot = i + 1
            }
            return slot
        }
        function drop(from, slot) {
            const to = slot > from ? slot - 1 : slot
            if (to !== from && to >= 0 && to < list.length)
                timeline.moveEffect(clipId, list[from].index, list[to].index)
        }
    }
    component EffectCard: Rectangle {
        id: card
        property int clipId
        property var fx: ({})
        property int position
        property var owner
        // Parked past its section's count: hidden, nameless (so a search
        // by name finds only shown cards) and reading nothing.
        property bool parked: false
        visible: !parked
        objectName: parked ? "" : "propertiesCard_" + fx.type
        readonly property string key: clipId + ":" + fx.index + ":card"
        readonly property bool open: panel.collapsed[key] !== true
        readonly property bool missing: fx.missing === true
        // Mask rows go on their own cards; an effect's own mask-like
        // settings (Radial Blur's Mask Shape...) stay with it.
        readonly property var maskSlots: open && !missing && !parked ? timeline.masksOf(clipId, fx.index) : []
        readonly property var rows: open ? (fx.params || []).filter(p => !/^mask\d*(Shape|X|Y|Width|Height|Rotation|Feather|Opacity|Expansion|Invert)$/.test(p.key)) : []
        width: parent ? parent.width : 0
        height: body.height
        radius: 4
        color: Style.panelAlt
        border.color: owner && owner.dropAt >= 0 && owner.dragFrom !== position && (owner.dropAt === position || owner.dropAt === position + 1) ? Style.accent : Style.border
        opacity: owner && owner.dragFrom === position ? 0.6 : 1
        Column {
            id: body
            width: parent.width
            // Header: grip, twirl, name, then on/off, reset and remove.
            Item {
                width: parent.width
                height: 28
                Icon {
                    id: grip
                    x: 4
                    anchors.verticalCenter: parent.verticalCenter
                    name: "list"; size: 12; color: Style.textFaint
                }
                Text {
                    id: twirl
                    anchors.left: grip.right
                    anchors.leftMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    text: card.open ? "▾" : "▸"
                    color: Style.textDim
                    font.pixelSize: Style.small
                }
                Icon {
                    id: fxIcon
                    anchors.left: twirl.right
                    anchors.leftMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    name: card.missing ? "warning" : "fx"; size: 13
                    color: card.missing ? Style.warning : card.fx.enabled ? Style.text : Style.textFaint
                }
                Text {
                    anchors.left: fxIcon.right
                    anchors.leftMargin: 6
                    anchors.right: buttons.left
                    anchors.rightMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    text: card.fx.name || ""
                    elide: Text.ElideRight
                    color: card.missing ? Style.warning : card.fx.enabled ? Style.text : Style.textFaint
                    font.pixelSize: Style.small
                    font.weight: Font.DemiBold
                }
                // Click to fold; drag to move it in the order.
                MouseArea {
                    id: headerMouse
                    anchors.left: parent.left
                    anchors.right: buttons.left
                    height: parent.height
                    cursorShape: dragging ? Qt.ClosedHandCursor : Qt.PointingHandCursor
                    property real pressY: 0
                    property bool dragging: false
                    onPressed: (mouse) => { pressY = mouse.y; dragging = false }
                    onPositionChanged: (mouse) => {
                        if (!pressed || !card.owner)
                            return
                        if (!dragging && Math.abs(mouse.y - pressY) > 6) {
                            dragging = true
                            card.owner.dragFrom = card.position
                        }
                        if (dragging)
                            card.owner.dropAt = card.owner.slotAt(card.y + mouse.y)
                    }
                    onReleased: {
                        if (dragging && card.owner) {
                            const from = card.owner.dragFrom, slot = card.owner.dropAt
                            card.owner.dragFrom = -1
                            card.owner.dropAt = -1
                            card.owner.drop(from, slot)
                        } else {
                            panel.toggle(card.key, card.open)
                        }
                        dragging = false
                    }
                    onCanceled: if (card.owner) { card.owner.dragFrom = -1; card.owner.dropAt = -1 }
                }
                Row {
                    id: buttons
                    anchors.right: parent.right
                    anchors.rightMargin: 2
                    anchors.verticalCenter: parent.verticalCenter
                    IconButton {
                        objectName: card.parked ? "" : "propertiesEffectOn_" + card.fx.type
                        visible: !card.missing
                        icon: card.fx.enabled ? "power" : "eyeOff"; iconSize: 13
                        tip: card.fx.enabled ? qsTr("Turn off") : qsTr("Turn on")
                        checked: card.fx.enabled === true
                        onClicked: timeline.setEffectEnabled(card.clipId, card.fx.index, !card.fx.enabled)
                    }
                    IconButton {
                        objectName: card.parked ? "" : "propertiesEffectReset_" + card.fx.type
                        visible: !card.missing
                        icon: "resetArrow"; iconSize: 13; tip: qsTr("Reset")
                        onClicked: timeline.resetEffect(card.clipId, card.fx.index)
                    }
                    IconButton {
                        objectName: card.parked ? "" : "propertiesEffectRemove_" + card.fx.type
                        icon: "trash"; iconSize: 13; tip: qsTr("Remove")
                        onClicked: {
                            const isBgRemove = card.fx.type === "bgRemove"
                            timeline.removeEffect(card.clipId, card.fx.index)
                            if (isBgRemove && (Ui.tool === "matteInclude" || Ui.tool === "matteExclude"))
                                Ui.tool = "select"
                        }
                    }
                }
            }
            Text {
                visible: card.open && card.missing
                x: 10
                width: card.width - 20
                bottomPadding: 6
                wrapMode: Text.Wrap
                text: qsTr("Not available in this version, so it doesn't render. Its settings stay in the project.")
                color: Style.warning
                font.pixelSize: Style.small
            }
            Repeater {
                model: card.rows.length
                CardValue { required property int index; parked: card.parked; clipId: card.clipId; effectIndex: card.fx.index; source: card.rows[index] || panel.noParam; width: card.width }
            }
            // Keyed by count: the list is new on every change of the effect
            // (each step of a drag), which made its mask cards again.
            Repeater {
                model: card.maskSlots.length
                MaskCard { required property int index; parked: card.parked; clipId: card.clipId; fx: card.fx; effectIndex: card.fx.index; slot: card.maskSlots[index] || 1; x: 8; width: card.width - 16 }
            }
            Text {
                visible: card.open && !card.missing && ((card.fx.strings || []).some(s => s.kind !== "hidden") || card.rows.length === 0)
                x: 10
                bottomPadding: 6
                text: qsTr("More in Effect Controls")
                color: Style.accent
                font.pixelSize: Style.small
                font.underline: moreMouse.containsMouse
                MouseArea { id: moreMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: Ui.showPanel("effectControls") }
            }
            Item { width: 1; height: card.open ? 4 : 0 }
        }
    }
    // One value on a card: a number, a menu or a switch, at the playhead.
    component CardValue: RowLayout {
        id: row
        property int clipId
        property int effectIndex
        property bool parked: false
        // What the card hands it; taken as `param` only when it's another
        // object, so a step on one value rebinds that row alone.
        property var source: panel.noParam
        property var param: panel.noParam
        onSourceChanged: if (source !== param) param = source
        Component.onCompleted: param = source
        height: 24
        spacing: 8
        readonly property bool isChoice: (param.choices || []).length > 0
        readonly property bool isSwitch: !isChoice && param.min === 0 && param.max === 1 && param.step === 1
        function commit(v) { timeline.setParam(clipId, effectIndex, param.key, v, program.position) }
        Text {
            Layout.leftMargin: 10
            Layout.preferredWidth: Math.min(130, row.width * 0.45)
            text: (row.param.label || "") + (row.param.animated ? " ◆" : "")
            color: Style.textDim
            font.pixelSize: Style.small
            elide: Text.ElideRight
        }
        // Only the control the value needs: a number, a menu or a switch
        // (each row made all three, two of them hidden).
        Loader {
            Layout.fillWidth: true
            Layout.rightMargin: row.isSwitch ? 0 : 8
            sourceComponent: row.isChoice ? choiceControl : row.isSwitch ? switchControl : numberControl
        }
        Component {
            id: numberControl
            HotNumber {
                objectName: row.parked ? "" : "cardValue_" + row.param.key
                value: row.param.value || 0
                from: row.param.min
                to: row.param.max
                step: row.param.step
                decimals: row.param.decimals
                suffix: row.param.suffix || ""
                onEdited: (v) => row.commit(v)
            }
        }
        Component {
            id: choiceControl
            PComboBox {
                model: row.isChoice ? row.param.choices : []
                currentIndex: Math.round(row.param.value || 0)
                onActivated: (index) => row.commit(index)
            }
        }
        Component {
            id: switchControl
            PCheckBox {
                checked: (row.param.value || 0) >= 0.5
                onToggled: row.commit(checked ? 1 : 0)
            }
        }
    }
    // A mask as a card: its name, then Feather, Opacity, Expansion and
    // Inverted; the shape itself is drawn in the Program Monitor.
    component MaskCard: Rectangle {
        id: maskCard
        property int clipId
        property var fx: ({})
        property int effectIndex: -1
        property int slot: 1
        property bool parked: false
        readonly property string prefix: slot <= 1 ? "mask" : "mask" + slot
        readonly property var rows: (fx && fx.params ? fx.params : []).filter(p => [prefix + "Feather", prefix + "Opacity", prefix + "Expansion", prefix + "Invert"].includes(p.key))
        objectName: parked ? "" : "propertiesMask_" + slot
        width: parent ? parent.width : 0
        height: maskBody.height
        radius: 4
        color: Style.panel
        border.color: Style.border
        Column {
            id: maskBody
            width: parent.width
            Item {
                width: parent.width
                height: 26
                Icon { id: maskIcon; x: 8; anchors.verticalCenter: parent.verticalCenter; name: "objectMask"; size: 13; color: Style.text }
                Text {
                    anchors.left: maskIcon.right
                    anchors.leftMargin: 6
                    anchors.right: maskRemove.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: (timeline.historyIndex, timeline.maskName(maskCard.clipId, maskCard.effectIndex, maskCard.slot))
                    elide: Text.ElideRight
                    color: Style.text
                    font.pixelSize: Style.small
                }
                IconButton {
                    id: maskRemove
                    objectName: maskCard.parked ? "" : "propertiesMaskRemove_" + maskCard.slot
                    anchors.right: parent.right
                    anchors.rightMargin: 2
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "trash"; iconSize: 13; tip: qsTr("Delete Mask")
                    onClicked: timeline.deleteMask(maskCard.clipId, maskCard.effectIndex, maskCard.slot)
                }
            }
            Repeater {
                model: maskCard.rows
                CardValue {
                    required property var modelData
                    parked: maskCard.parked
                    clipId: maskCard.clipId
                    effectIndex: maskCard.effectIndex < 0 && maskCard.fx ? maskCard.fx.index : maskCard.effectIndex
                    source: Object.assign({}, modelData, { label: modelData.label.replace(/^Mask /, "") })
                    width: maskCard.width
                }
            }
            Item { width: 1; height: 4 }
        }
    }
}
