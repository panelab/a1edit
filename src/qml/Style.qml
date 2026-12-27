pragma Singleton
import QtQuick

// A1 Ocean highlights active controls and panel focus. Appearance preferences
// can substitute the desktop accent or a color of one's own, adjust the two
// intensity levels and replace the theme's colors (ThemePicker.qml). Whatever
// is picked, text stays readable: ink on a filled accent is accentText, the
// accent as text on a panel is accentInk, a row tinted with it is wash().
QtObject {
    // Appearance > Color Theme: Darkest, Dark or Light. Light turns the gray
    // ramp over: panels go pale and text dark.
    readonly property string themeName: typeof prefs !== "undefined" ? prefs.appearanceTheme || "dark" : "dark"
    // Colors chosen over the theme's own, by name ("#rrggbb"): panel, window,
    // text, focus, timeline, playhead, selected, video, audio, title.
    readonly property var custom: typeof prefs !== "undefined" && prefs.appearanceColors ? prefs.appearanceColors : ({})
    function chosen(key) { const c = custom[key]; return typeof c === "string" && /^#[0-9a-fA-F]{6}$/.test(c) ? c : "" }
    // Relative luminance and contrast, as WCAG measures them.
    function luminance(c) {
        const f = (v) => v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4)
        return 0.2126 * f(c.r) + 0.7152 * f(c.g) + 0.0722 * f(c.b)
    }
    function contrastOf(a, b) {
        const x = luminance(a), y = luminance(b)
        return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05)
    }
    function mix(a, b, t) { return Qt.rgba(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1) }
    // Black or white, whichever reads on a fill.
    function inkOn(c) { return luminance(c) > 0.179 ? "black" : "white" }
    // The color itself where it has the contrast, else the nearest shade of
    // it (toward white on a dark background, black on a light one) that does.
    function readable(color, background, ratio) {
        const c = Qt.color(color), back = Qt.color(background)
        if (contrastOf(c, back) >= ratio)
            return c
        const end = Qt.color(inkOn(back))
        let low = 0, high = 1
        for (let i = 0; i < 8; ++i) {
            const t = (low + high) / 2
            if (contrastOf(mix(c, end, t), back) >= ratio) high = t; else low = t
        }
        return mix(c, end, high)
    }
    readonly property bool tinted: chosen("panel") !== ""
    readonly property color surface: tinted ? chosen("panel") : "#232323"
    readonly property bool light: tinted ? luminance(surface) > 0.179 : themeName === "light"
    // The system draws dialog windows' title bars (and macOS its menus) in
    // the theme's own brightness, not the desktop's.
    onLightChanged: Qt.styleHints.colorScheme = light ? Qt.Light : Qt.Dark
    Component.onCompleted: { Qt.styleHints.colorScheme = light ? Qt.Light : Qt.Dark; started = true }
    readonly property real lift: themeName === "darkest" && !tinted ? -0.045 : (typeof prefs !== "undefined" ? prefs.appearanceBrightness : 0) * 0.035
    // The neutral ramp: 0.137 is the panels, below it wells and lines, above
    // it raised and hovered things. A chosen panel color bends the whole ramp
    // to its own hue, with the same steps.
    // Well over a thousand bindings ask at once when the theme changes, for a
    // few dozen steps: each step is worked out once per theme.
    readonly property var ramp: { lift; surface; tinted; light; return new Map() }
    function gray(v) {
        const known = ramp
        let c = known.get(v)
        if (c === undefined)
            known.set(v, c = shade(v))
        return c
    }
    function shade(v) {
        if (tinted) {
            const t = v + lift - 0.137
            if (light)
                return t < 0 ? mix(surface, Qt.color("white"), Math.min(1, -t * 5.394)) : mix(surface, Qt.color("black"), Math.min(1, t * 0.7005))
            return t < 0 ? mix(surface, Qt.color("black"), Math.min(1, -t / 0.137)) : mix(surface, Qt.color("white"), Math.min(1, t / 0.863))
        }
        const x = light ? 0.97 - v * 0.62 : Math.max(0, Math.min(1, v + lift))
        return Qt.rgba(x, x, x, 1)
    }
    // Appearance > Contrast: lines, field borders and dim text pushed away
    // from the panels (high) or toward them (low).
    // Appearance > Follow the desktop's accessibility settings: its high
    // contrast raises Contrast, its text scale multiplies the font size, its
    // reduced motion stops interface animations (desktopAccess, from the
    // portal; nothing polls).
    readonly property bool followDesktop: typeof prefs === "undefined" || prefs.appearanceFollowDesktop !== false
    readonly property bool hasDesktop: typeof desktopAccess !== "undefined" && desktopAccess !== null
    readonly property bool desktopHighContrast: followDesktop && hasDesktop && desktopAccess.highContrast
    readonly property real textScale: followDesktop && hasDesktop ? desktopAccess.textScale : 1
    readonly property bool reduceMotion: (typeof prefs !== "undefined" && prefs.appearanceReduceMotion === true)
                                         || (followDesktop && hasDesktop && desktopAccess.reduceMotion)
    // An animation's duration, 0 with Reduce Motion.
    function motion(ms) { return reduceMotion ? 0 : ms }
    readonly property real contrast: typeof prefs === "undefined" ? (desktopHighContrast ? 1 : 0)
                                     : prefs.appearanceContrast === "high" || desktopHighContrast ? 1 : prefs.appearanceContrast === "low" ? -1 : 0
    function edge(v) { return gray(v + contrast * 0.09) }
    function ink(v) {
        const pushed = v + contrast * (v > 0.8 ? 0.06 : 0.14)
        const x = Math.max(0, Math.min(1, light ? 1.02 - pushed : pushed))
        const own = chosen("text")
        if (own === "" && !tinted)
            return Qt.rgba(x, x, x, 1)
        // On colors of one's own: the chosen text (its dimmer shades toward
        // the panel), kept readable there.
        const c = own === "" ? Qt.rgba(x, x, x, 1) : mix(Qt.color(own), panel, Math.max(0, Math.min(0.7, (0.925 - pushed) / 0.788)))
        return readable(c, panel, (v > 0.6 ? 4.5 : 3) * (contrast > 0 ? 1.5 : 1))
    }
    // The brightest text, for headings and values ("white" in the dark themes).
    readonly property color strong: chosen("text") !== "" ? mix(text, Qt.color(light ? "black" : "white"), 0.5) : light ? "#111111" : "white"
    // Tooltips and floating badges.
    readonly property color tipBack: light ? "#fafafa" : "#2a2a2a"
    readonly property color tipBorder: light ? "#b4b4b4" : "#4a4a4a"

    readonly property color window: chosen("window") || gray(0.071)
    readonly property color panel: gray(0.137)
    readonly property color panelAlt: gray(0.114)
    readonly property color header: gray(0.118)
    readonly property color raised: gray(0.196)
    readonly property color field: gray(0.090)
    readonly property color fieldBorder: edge(0.267)
    readonly property color border: contrast > 0 ? gray(0.0) : gray(0.035)
    readonly property color line: edge(0.220)
    readonly property color hover: gray(0.235)
    readonly property color pressed: gray(0.290)
    readonly property color menu: gray(0.165)
    // The shared controls and Effect Controls' rows, hundreds of each at a
    // time: properties, as a binding reads those without a function call.
    readonly property color buttonEdge: gray(0.37)
    readonly property color boxEdge: gray(0.38)
    readonly property color boxFill: gray(0.115)
    readonly property color checkEdge: gray(0.62)
    readonly property color checkFill: gray(0.84)
    readonly property color keyInk: gray(0.62)
    readonly property color keyInkOff: gray(0.3)
    readonly property color rowHeader: gray(0.2)
    readonly property color keyDot: gray(0.9)
    readonly property color scrollThumb: gray(0.38)
    // macOS's own menus, opaque: a hairline rim inside a dark outline, rows a
    // little larger than the panels' text, shortcuts and arrows in the
    // secondary label colour.
    readonly property color menuRim: light ? "#c8c8c8" : Qt.rgba(1, 1, 1, 0.14)
    readonly property color menuOutline: light ? "#33000000" : "#cc000000"
    readonly property color menuSecondary: light ? Qt.rgba(0, 0, 0, 0.5) : Qt.rgba(1, 1, 1, 0.5)
    readonly property color menuDisabled: light ? Qt.rgba(0, 0, 0, 0.26) : Qt.rgba(1, 1, 1, 0.26)
    readonly property color menuSeparator: light ? Qt.rgba(0, 0, 0, 0.1) : Qt.rgba(1, 1, 1, 0.1)
    readonly property int menuFont: body + 2
    // Native macOS menu geometry (measured off a system menu at 2x): 24 pt
    // rows, the highlight 5 pt in from the sheet with 7 pt corners, the
    // sheet's 12 pt corners concentric with it, 5 pt above and below.
    readonly property int menuRow: 24
    readonly property int menuRadius: 12
    readonly property int menuRowRadius: 7
    readonly property int menuInsetX: 5
    readonly property int menuInsetY: 5
    // Labels 12 pt in from the highlight's left; a submenu arrow (or a
    // shortcut) 16 pt in from its right.
    readonly property int menuLabelInset: 12
    readonly property int menuTrailInset: 16
    readonly property color text: ink(0.925)
    readonly property color textDim: ink(0.663)
    readonly property color textFaint: ink(0.431)
    // Preferences > Appearance > Highlight Color: the highlight as chosen,
    // then darkened for the interactive controls (accent) and for the focus
    // indicators (focus: the active panel's outline, a focused field's
    // border), each by its own slider.
    readonly property string highlightKind: typeof prefs !== "undefined" ? prefs.appearanceHighlight || "blue" : "blue"
    readonly property color highlightPick: highlightKind === "accent" ? theme.accent
                                         : highlightKind === "custom" && /^#[0-9a-fA-F]{6}$/.test(prefs.appearanceAccent) ? prefs.appearanceAccent : "#087f90"
    // One that all but matches the panels moves off them, so buttons and
    // focus outlines never vanish.
    readonly property color highlight: readable(highlightPick, panel, 2)
    function toned(c, level) {
        const l = level === undefined ? 100 : Math.max(0, Math.min(100, level))
        return Qt.darker(c, 1 + (100 - l) / 100 * 0.9)
    }
    readonly property color accent: toned(highlight, typeof prefs !== "undefined" ? prefs.appearanceInteractiveLevel : 100)
    readonly property color focus: toned(chosen("focus") !== "" ? readable(chosen("focus"), panel, 2) : highlight, typeof prefs !== "undefined" ? prefs.appearanceFocusLevel : 100)
    readonly property color accentText: inkOn(accent)
    // The accent as text or a glyph: on the panels, and on dark video chrome.
    readonly property color accentInk: readable(accent, panel, 4.5)
    readonly property color accentOnDark: readable(accent, "#0b0b0b", 4.5)
    // A background tinted with the accent, no stronger than the text on it
    // bears: a pale accent at full strength washed the text out.
    function washRoom(color) {
        for (let a = 0.6; a > 0.12; a -= 0.04) {
            const back = mix(panel, color, a)
            if (contrastOf(text, back) >= 4.5 && contrastOf(textDim, back) >= 3)
                return a
        }
        return 0.12
    }
    // On mid-grey panels no strength may do: the tint then moves away from
    // the text instead.
    readonly property color washInk: washRoom(accent) > 0.12 ? accent : readable(accent, text, contrastOf(text, panel) * 1.05)
    readonly property real washLimit: washRoom(washInk)
    function wash(alpha) { return Qt.alpha(washInk, Math.min(alpha, washLimit)) }
    readonly property color selection: wash(0.32)
    // Source patch and target track cells.
    readonly property color patch: highlightKind !== "blue" ? accent : light ? Qt.lighter(accent, 1.05) : "#2f68d8"
    // The timeline's own: lanes, the playhead, a selected clip's outline.
    readonly property color lane: chosen("timeline") || gray(0.129)
    readonly property color laneAlt: chosen("timeline") !== "" ? Qt.darker(lane, 1.06) : gray(0.122)
    readonly property color laneLine: chosen("timeline") !== "" ? Qt.darker(lane, 1.35) : gray(0.094)
    readonly property color playhead: chosen("playhead") || accent
    readonly property color clipOutline: chosen("selected") || "white"
    readonly property color videoClip: chosen("video") || "#6f9bd6"
    // Premiere's audio clips: a green name strip over a light lane with the
    // waveform drawn in green.
    readonly property color audioClip: chosen("audio") || "#1f7a4f"
    readonly property color audioClipSelected: "#2c9a66"
    readonly property color audioLane: "#c9cbc9"
    readonly property color audioLaneSelected: "#e8eae8"
    readonly property color waveform: "#1d7a4c"
    readonly property color waveformSelected: "#13623b"
    readonly property color titleClip: chosen("title") || "#e08ac1"
    readonly property color sequenceClip: "#e6b35a"
    readonly property color marker: "#57c46a"
    // Premiere's eight marker colors, in its order.
    readonly property var markerColors: ["#4fb54e", "#e0453b", "#b25cd6", "#f08a2c", "#e9d23a", "#f2f2f2", "#3e8ee0", "#3cc7d3"]
    readonly property var markerColorNames: [qsTr("Green"), qsTr("Red"), qsTr("Purple"), qsTr("Orange"), qsTr("Yellow"), qsTr("White"), qsTr("Blue"), qsTr("Cyan")]
    function markerColor(index) { return markerColors[Math.max(0, Math.min(7, index || 0))] }
    readonly property color transition: "#d9b7e3"
    readonly property color danger: "#ef5a52"
    readonly property color warning: "#e8b13c"
    // Timeline tokens that follow the theme (they were literals, some
    // unreadable on the light theme).
    readonly property color tipText: light ? "#111111" : "#ececec"
    readonly property color workArea: light ? "#8792a2" : "#6f7b8b"
    readonly property color workAreaHover: light ? "#5f6b7b" : "#9aa7b8"
    readonly property color captionBlock: light ? "#a9bad3" : "#8fa0b8"
    readonly property color captionBlockPicked: light ? "#d2deee" : "#b8c8de"
    readonly property color captionEdge: light ? "#55647a" : "#5d6b7e"
    readonly property color captionText: "#14181e"
    readonly property color muteOn: "#c9a227"
    readonly property color gapPicked: Qt.alpha(accent, light ? 0.16 : 0.22)
    readonly property color gapPickedBorder: Qt.alpha(accent, light ? 0.80 : 0.90)
    readonly property color ghostEdge: light ? "#1a1a1a" : "white"
    readonly property color ghostFill: light ? Qt.rgba(0, 0, 0, 0.10) : Qt.rgba(1, 1, 1, 0.12)
    readonly property color splitHover: light ? "#b8b8b8" : "#3a3a3a"
    readonly property color fieldBorderHover: light ? "#8a8a8a" : "#4a4a4a"
    // Timeline clip details.
    readonly property color offlineClip: "#b3322a"
    readonly property color offlineClipSelected: "#d2463c"
    readonly property color syncBadge: "#c8322a"
    readonly property var fxBadge: ["#e3c249", "#a687d8", "#5fc46a"]
    readonly property color masterLine: "#e0473d"
    readonly property color clipNameDark: "#101410"
    readonly property color clipNameLight: "#f2f4f7"
    // A clip's name on its color: dark once the color is a pale one.
    function clipNameOn(c) { return luminance(c) > 0.4 ? clipNameDark : clipNameLight }
    readonly property color rubberBandVideo: "#e6fff5c8"
    readonly property color rubberBandAudio: "#e6143c28"
    readonly property color rubberBandAudioLine: "#e6ffffff"
    // Monitor chrome.
    readonly property color ok: "#4cc26b"
    readonly property color live: "#e0362d"
    readonly property color picked: "#e8c341"
    readonly property color editDelta: "#ffd75e"
    readonly property color monitorBack: "#0b0b0b"
    readonly property color monitorText: "#a9a9a9" // on it, in every theme
    readonly property color waveBack: light ? "#e6ece8" : "#101410"
    readonly property color waveTrace: light ? "#1d7a4c" : "#3fbf73"
    readonly property color waveText: light ? "#20402c" : "#cfe8d8"
    // Guides and rulers.
    readonly property color reviewNote: "#f5a524"
    // Meters (one set for the meters, mixer and headers).
    readonly property color meterWell: light ? "#2a2a2a" : "#121212"
    readonly property color meterHot: "#e5534b"
    readonly property color meterWarm: "#e0c341"
    readonly property color meterOk: "#58c26b"
    readonly property color meterLow: "#2f8a45"
    readonly property color meterClipOff: "#3a2222"
    readonly property color meterValley: "#7fb2ff"
    readonly property color automation: Qt.rgba(240 / 255, 210 / 255, 90 / 255, 0.95)
    // Mute and Solo, the same in the track headers and the mixer.
    readonly property color mute: "#3fbf6f"
    readonly property color solo: "#e9c63b"
    // Project panel.
    readonly property color binColor: "#b9a46a"
    readonly property color thumbBack: light ? "#d8d8d8" : "#0d0d0d"
    readonly property color thumbEdge: light ? "#b0b0b0" : "#2c2c2c"
    readonly property color badgeBack: "#b0000000"
    readonly property color proxyReady: "#cc1f6f3a"
    readonly property color proxyPending: "#cc7a5a10"
    readonly property color onStrong: light ? "white" : "#1b1b1b" // ink on a Style.strong chip
    readonly property color markerRim: "#111111"
    readonly property color hintBack: "#e6111111"
    readonly property color hintBorder: "#444444"
    readonly property color keyEdge: light ? "#5a5a5a" : "#161616"
    readonly property color keyHover: "#ffffff"
    readonly property color folder: light ? "#b08a3a" : "#c9a85a"
    // Curves and graphs.
    readonly property color curveRed: "#e5534b"
    readonly property color curveGreen: "#57c46a"
    readonly property color curveBlue: "#4a8ff0"
    readonly property color graphValue: light ? "#303030" : "#e8e8e8"
    readonly property color graphSpeed: "#e0a040"
    readonly property color graphKey: "#3d7fd6"
    readonly property color graphKeyHandle: "#7aa7e0"
    readonly property color guide: "#36c5f0"
    readonly property color guideAlign: "#4fd6f5"
    readonly property color rulerBack: light ? "#e0f0f0f0" : "#e01a1a1a"
    readonly property color rulerTick: light ? "#6a6a6a" : "#8a8a8a"
    readonly property color rulerText: light ? "#333333" : "#b8b8b8"
    readonly property color labelBack: "#dd000000"
    // Smart Zoom: zoom and spotlight blocks.
    readonly property color zoomBlock: "#a98bf5"
    readonly property color zoomBlockDark: "#7d62d0"
    readonly property color spotBlock: "#f0c74f"
    readonly property color spotBlockDark: "#c99a2a"
    // Render bar states.
    readonly property color rendered: "#3fbf5f"
    readonly property color renderHeavy: "#d9443b"
    readonly property color renderRealtime: "#e6d24a"
    // Untouched source in the preview codec: copied, not encoded.
    readonly property color renderSmart: "#4aa3e6"
    // Duplicate-frame stripes, one shared palette.
    readonly property var duplicateColors: ["#e04f4f", "#4fb0e0", "#e0c34f", "#7ed05a", "#c45ae0", "#e08a4f", "#4fe0c0", "#e04fa6", "#8f8fe0", "#c0e04f"]
    // The interface's font (interfacefont.h): the system's on macOS, Inter
    // on Windows and Linux, or the one chosen in Preferences > Appearance.
    readonly property string font: typeof interfaceFont !== "undefined" ? interfaceFont.family : Qt.application.font.family
    readonly property int small: body - 1
    readonly property int body: Math.round((typeof prefs !== "undefined" ? prefs.appearanceFontSize : 11) * textScale)
    readonly property int title: body + 1
    // Corners as the system draws them: macOS rounds its controls and (a
    // lot more) its windows, Windows 11 a little; elsewhere the window
    // manager's own rounding (Hyprland's) decides.
    readonly property int radius: Qt.platform.os === "osx" || Qt.platform.os === "windows" ? 4 : Math.min(3, theme.radius)
    // The frames panels sit in. On macOS they follow the window's own
    // curve from 4 px inside it, so a frame in the window's corner isn't
    // cut by it.
    // How round is the user's choice (Preferences > Appearance > Panel
    // corner radius, 0 for square).
    readonly property int panelRadiusPref: typeof prefs !== "undefined" && prefs.appearancePanelRadius !== undefined ? Math.max(0, Math.min(16, prefs.appearancePanelRadius)) : 3
    readonly property int frameRadius: Qt.platform.os === "osx" || Qt.platform.os === "windows" || panelRadiusPref !== 3 ? panelRadiusPref : radius

    // Premiere Pro 25's label colors, in its order.
    readonly property var builtInLabels: [
        { name: qsTr("Violet"), color: "#3a10a8" }, { name: qsTr("Iris"), color: "#1e4a65" },
        { name: qsTr("Caribbean"), color: "#355517" }, { name: qsTr("Lavender"), color: "#6b1c83" },
        { name: qsTr("Cerulean"), color: "#24545a" }, { name: qsTr("Forest"), color: "#404a12" },
        { name: qsTr("Rose"), color: "#801935" }, { name: qsTr("Mango"), color: "#7f4018" },
        { name: qsTr("Purple"), color: "#580eb0" }, { name: qsTr("Blue"), color: "#1a2c95" },
        { name: qsTr("Teal"), color: "#1f4d44" }, { name: qsTr("Magenta"), color: "#791d57" },
        { name: qsTr("Tan"), color: "#6c5c48" }, { name: qsTr("Green"), color: "#2a5c2e" },
        { name: qsTr("Brown"), color: "#583d13" }, { name: qsTr("Yellow"), color: "#6d6729" }
    ]
    // The sixteen as Preferences > Labels renames and recolors them.
    readonly property var labels: {
        const names = typeof prefs !== "undefined" ? prefs.labelNames || [] : []
        const colors = typeof prefs !== "undefined" ? prefs.labelColors || [] : []
        return builtInLabels.map((l, i) => ({ name: names[i] || l.name, color: colors[i] || l.color }))
    }
    // Clip colors chosen for the theme stand after the sixteen labels, as
    // the default "label" of their kinds; a clip's own label still wins.
    readonly property var themeClips: [{ name: qsTr("Video"), color: chosen("video"), kinds: ["video", "movie", "still"] },
                                       { name: qsTr("Audio"), color: chosen("audio"), kinds: ["audio"] },
                                       { name: qsTr("Title"), color: chosen("title"), kinds: ["title"] }]
    readonly property var themeLabels: {
        const out = {}
        themeClips.forEach((c, i) => { if (c.color !== "") for (const k of c.kinds) out[k] = 16 + i })
        return out
    }
    readonly property var clipLabels: labels.concat(themeClips)
    function labelColor(index, fallback) { return index >= 0 && index < clipLabels.length ? clipLabels[index].color : fallback }
    // Label Defaults: the label an item of a kind shows until it gets its
    // own ("bin", "sequence", "video", "audio", "movie", "still", "title",
    // "adjustment"); -1 keeps the kind's color.
    function defaultLabel(kind) {
        if (typeof prefs === "undefined")
            return -1
        if (themeLabels[kind] !== undefined)
            return themeLabels[kind]
        const key = "label" + kind.charAt(0).toUpperCase() + kind.slice(1)
        return prefs[key] === undefined ? -1 : prefs[key]
    }
    function itemColor(label, kind, fallback) { return labelColor(label >= 0 ? label : defaultLabel(kind), fallback) }

    // Canvases draw these colors themselves, so a theme change draws them
    // again, once the change has settled.
    readonly property string signature: [accent, focus, panel, window, text, playhead, font].join()
    property bool started: false
    onSignatureChanged: if (started) repaint.restart()
    readonly property Timer repaint: Timer { interval: 120; onTriggered: if (typeof interfaceFont !== "undefined") interfaceFont.repaintCanvases() }

    // Each glyph's part of its image id (Icon.glyphPart), by name, encoded
    // once for the whole app: every Icon made encoded its paths again,
    // a thousand times for one clip in Effect Controls. Filled as asked.
    readonly property var glyphParts: ({})
    // 24-unit icons: f is filled, s is stroked (w wide).
    readonly property var icons: ({
        play: { f: "M7.5 4.5 L20 12 L7.5 19.5 Z" },
        pause: { f: "M7 5 H9 A1 1 0 0 1 10 6 V18 A1 1 0 0 1 9 19 H7 A1 1 0 0 1 6 18 V6 A1 1 0 0 1 7 5 Z M15 5 H17 A1 1 0 0 1 18 6 V18 A1 1 0 0 1 17 19 H15 A1 1 0 0 1 14 18 V6 A1 1 0 0 1 15 5 Z" },
        playBack: { f: "M16.5 4.5 L4 12 L16.5 19.5 Z" },
        stepBack: { f: "M5 6 H6.5 A0.5 0.5 0 0 1 7 6.5 V17.5 A0.5 0.5 0 0 1 6.5 18 H5 A0.5 0.5 0 0 1 4.5 17.5 V6.5 A0.5 0.5 0 0 1 5 6 Z M19.5 6 L9.5 12 L19.5 18 Z" },
        stepForward: { f: "M17.5 6 H19 A0.5 0.5 0 0 1 19.5 6.5 V17.5 A0.5 0.5 0 0 1 19 18 H17.5 A0.5 0.5 0 0 1 17 17.5 V6.5 A0.5 0.5 0 0 1 17.5 6 Z M4.5 6 L14.5 12 L4.5 18 Z" },
        toStart: { f: "M5 5 H6.5 A0.5 0.5 0 0 1 7 5.5 V18.5 A0.5 0.5 0 0 1 6.5 19 H5 A0.5 0.5 0 0 1 4.5 18.5 V5.5 A0.5 0.5 0 0 1 5 5 Z M19.5 5 L9 12 L19.5 19 Z" },
        toEnd: { f: "M17.5 5 H19 A0.5 0.5 0 0 1 19.5 5.5 V18.5 A0.5 0.5 0 0 1 19 19 H17.5 A0.5 0.5 0 0 1 17 18.5 V5.5 A0.5 0.5 0 0 1 17.5 5 Z M4.5 5 L15 12 L4.5 19 Z" },
        markIn: { s: "M15.5 3.5 C11.6 3.5 12 6 12 8.5 C12 10.6 11.2 12 8.8 12 C11.2 12 12 13.4 12 15.5 C12 18 11.6 20.5 15.5 20.5" },
        markOut: { s: "M8.5 3.5 C12.4 3.5 12 6 12 8.5 C12 10.6 12.8 12 15.2 12 C12.8 12 12 13.4 12 15.5 C12 18 12.4 20.5 8.5 20.5" },
        goIn: { s: "M8.5 4 C5.6 4 5.9 6.2 5.9 8.6 C5.9 10.7 5.2 12 3.4 12 C5.2 12 5.9 13.3 5.9 15.4 C5.9 17.8 5.6 20 8.5 20 M21 12 H12", f: "M10 12 L15 8 V16 Z" },
        goOut: { s: "M15.5 4 C18.4 4 18.1 6.2 18.1 8.6 C18.1 10.7 18.8 12 20.6 12 C18.8 12 18.1 13.3 18.1 15.4 C18.1 17.8 18.4 20 15.5 20 M3 12 H12", f: "M14 12 L9 8 V16 Z" },
        insert: { f: "M10.5 3 H13.5 V9.5 H17.5 L12 15.5 L6.5 9.5 H10.5 Z M3.5 18 H8.5 A0.5 0.5 0 0 1 9 18.5 V20.5 A0.5 0.5 0 0 1 8.5 21 H3.5 A0.5 0.5 0 0 1 3 20.5 V18.5 A0.5 0.5 0 0 1 3.5 18 Z M15.5 18 H20.5 A0.5 0.5 0 0 1 21 18.5 V20.5 A0.5 0.5 0 0 1 20.5 21 H15.5 A0.5 0.5 0 0 1 15 20.5 V18.5 A0.5 0.5 0 0 1 15.5 18 Z" },
        overwrite: { f: "M10.5 3 H13.5 V9.5 H17.5 L12 15.5 L6.5 9.5 H10.5 Z M3.5 18 H20.5 A0.5 0.5 0 0 1 21 18.5 V20.5 A0.5 0.5 0 0 1 20.5 21 H3.5 A0.5 0.5 0 0 1 3 20.5 V18.5 A0.5 0.5 0 0 1 3.5 18 Z" },
        lift: { c: [0, -0.5], f: "M8 3 H16 V11 H8 Z M12 4.8 L14.4 8.6 H9.6 Z M2 13.5 H9.5 V20 H2 Z M14.5 13.5 H22 V20 H14.5 Z" },
        extract: { c: [0, -0.5], f: "M8 3 H16 V11 H8 Z M12 4.8 L14.4 8.6 H9.6 Z M2 13.5 H7.5 V20 H2 Z M16.5 13.5 H22 V20 H16.5 Z M8.5 13.8 L11.6 16.75 L8.5 19.7 Z M15.5 13.8 L12.4 16.75 L15.5 19.7 Z" },
        select: { f: "M6 2.5 V19.5 L10.2 15.4 L13 21.5 L15.8 20.3 L13 14.3 L18.8 14.3 Z" },
        trackForward: { s: "M3 4.5 H6 M9 4.5 H11 M3 19.5 H6 M9 19.5 H11 M3 7.5 V10 M3 14 V16.5", f: "M11 9 H15.5 V5.2 L22 12 L15.5 18.8 V15 H11 Z" },
        trackBackward: { s: "M21 4.5 H18 M15 4.5 H13 M21 19.5 H18 M15 19.5 H13 M21 7.5 V10 M21 14 V16.5", f: "M13 9 H8.5 V5.2 L2 12 L8.5 18.8 V15 H13 Z" },
        ripple: { s: "M10 3 V21 M10 3 H13 M10 21 H13", f: "M2 12 L8 7 V17 Z M22 12 L15 7 V17 Z" },
        roll: { s: "M12 3 V21", f: "M2 12 L9.5 6 V18 Z M22 12 L14.5 6 V18 Z" },
        razor: { c: [1, -1], f: "M2.5 15.2 L15.2 2.5 L21.5 8.8 L8.8 21.5 Z M9.6 12.6 L12.6 9.6 L14.4 11.4 L11.4 14.4 Z M15.2 2.5 L17.2 0.5 L23.5 6.8 L21.5 8.8 Z" },
        spectralRepair: { f: "M9.5 8.5 H14.5 A1 1 0 0 1 15.5 9.5 V14.5 A1 1 0 0 1 14.5 15.5 H9.5 A1 1 0 0 1 8.5 14.5 V9.5 A1 1 0 0 1 9.5 8.5 Z", s: "M3 6 H21 M3 12 H6.5 M17.5 12 H21 M3 18 H21" },
        slip: { s: "M3 4 V20 M21 4 V20 M9 12 H15", f: "M5.5 12 L10.5 7.5 V16.5 Z M18.5 12 L13.5 7.5 V16.5 Z" },
        hand: { f: "M8 11.5 V5.5 A1.5 1.5 0 0 1 11 5.5 V10 V4 A1.5 1.5 0 0 1 14 4 V10 V5 A1.5 1.5 0 0 1 17 5 V11 V8.5 A1.5 1.5 0 0 1 20 8.5 V14 C20 18.4 17 21.5 12.8 21.5 C9.8 21.5 8 19.8 6.4 17.2 L3.4 12.4 A1.6 1.6 0 0 1 6 10.6 Z" },
        magnet: { f: "M5 15.5 V11.5 A7 7 0 0 1 19 11.5 V15.5 H15 V11.5 A3 3 0 0 0 9 11.5 V15.5 Z M5.5 17 H8.5 A0.5 0.5 0 0 1 9 17.5 V20 A0.5 0.5 0 0 1 8.5 20.5 H5.5 A0.5 0.5 0 0 1 5 20 V17.5 A0.5 0.5 0 0 1 5.5 17 Z M15.5 17 H18.5 A0.5 0.5 0 0 1 19 17.5 V20 A0.5 0.5 0 0 1 18.5 20.5 H15.5 A0.5 0.5 0 0 1 15 20 V17.5 A0.5 0.5 0 0 1 15.5 17 Z" },
        link: { s: "M10 13 A5 5 0 0 0 17.54 13.54 L20.54 10.54 A5 5 0 0 0 13.47 3.47 L11.75 5.18 M14 11 A5 5 0 0 0 6.46 10.46 L3.46 13.46 A5 5 0 0 0 10.53 20.53 L12.24 18.82" },
        marker: { f: "M7 3.5 H17 A1.5 1.5 0 0 1 18.5 5 V13.6 L12 20.5 L5.5 13.6 V5 A1.5 1.5 0 0 1 7 3.5 Z" },
        plus: { s: "M12 5 V19 M5 12 H19" },
        minus: { s: "M5 12 H19" },
        trash: { s: "M4 6.5 H20 M9.5 6.5 V4.5 A1 1 0 0 1 10.5 3.5 H13.5 A1 1 0 0 1 14.5 4.5 V6.5 M6 6.5 L6.9 19.1 A1.5 1.5 0 0 0 8.4 20.5 H15.6 A1.5 1.5 0 0 0 17.1 19.1 L18 6.5 M10 10.5 V16.5 M14 10.5 V16.5" },
        list: { s: "M4 6 H20 M4 12 H20 M4 18 H20" },
        grid: { f: "M5 4 H9.5 A1 1 0 0 1 10.5 5 V9.5 A1 1 0 0 1 9.5 10.5 H5 A1 1 0 0 1 4 9.5 V5 A1 1 0 0 1 5 4 Z M14.5 4 H19 A1 1 0 0 1 20 5 V9.5 A1 1 0 0 1 19 10.5 H14.5 A1 1 0 0 1 13.5 9.5 V5 A1 1 0 0 1 14.5 4 Z M5 13.5 H9.5 A1 1 0 0 1 10.5 14.5 V19 A1 1 0 0 1 9.5 20 H5 A1 1 0 0 1 4 19 V14.5 A1 1 0 0 1 5 13.5 Z M14.5 13.5 H19 A1 1 0 0 1 20 14.5 V19 A1 1 0 0 1 19 20 H14.5 A1 1 0 0 1 13.5 19 V14.5 A1 1 0 0 1 14.5 13.5 Z" },
        exportArrow: { s: "M12 15 V3.5 M7.5 8 L12 3.5 L16.5 8 M4.5 13 V18.5 A2 2 0 0 0 6.5 20.5 H17.5 A2 2 0 0 0 19.5 18.5 V13" },
        eye: { f: "M9 12 A3 3 0 1 0 15 12 A3 3 0 1 0 9 12 Z", s: "M2.5 12 C5.5 6.5 18.5 6.5 21.5 12 C18.5 17.5 5.5 17.5 2.5 12 Z" },
        eyeOff: { s: "M2.5 12 C5.5 6.5 18.5 6.5 21.5 12 C18.5 17.5 5.5 17.5 2.5 12 Z M4.5 4.5 L19.5 19.5" },
        lock: { f: "M7 10.5 H17 A2 2 0 0 1 19 12.5 V19 A2 2 0 0 1 17 21 H7 A2 2 0 0 1 5 19 V12.5 A2 2 0 0 1 7 10.5 Z M12 13.5 H12 A1 1 0 0 1 13 14.5 V16.5 A1 1 0 0 1 12 17.5 H12 A1 1 0 0 1 11 16.5 V14.5 A1 1 0 0 1 12 13.5 Z", s: "M8 10.5 V8 A4 4 0 0 1 16 8 V10.5" },
        unlock: { f: "M7 10.5 H17 A2 2 0 0 1 19 12.5 V19 A2 2 0 0 1 17 21 H7 A2 2 0 0 1 5 19 V12.5 A2 2 0 0 1 7 10.5 Z M12 13.5 H12 A1 1 0 0 1 13 14.5 V16.5 A1 1 0 0 1 12 17.5 H12 A1 1 0 0 1 11 16.5 V14.5 A1 1 0 0 1 12 13.5 Z", s: "M8 10.5 V8 A4 4 0 0 1 15.7 6.4" },
        speaker: { c: [0.5, 0], f: "M3 9 H7.5 L13 4.5 V19.5 L7.5 15 H3 Z", s: "M16 8.5 A5 5 0 0 1 16 15.5 M18.5 6 A8.5 8.5 0 0 1 18.5 18" },
        speakerLow: { c: [-1, 0], f: "M3 9 H7.5 L13 4.5 V19.5 L7.5 15 H3 Z", s: "M16 8.5 A5 5 0 0 1 16 15.5" },
        speakerMuted: { c: [0.5, 0], f: "M3 9 H7.5 L13 4.5 V19.5 L7.5 15 H3 Z", s: "M16 9 L21.5 14.5 M21.5 9 L16 14.5" },
        camera: { f: "M2.5 8 A2 2 0 0 1 4.5 6 H7.6 L9.3 3.8 H14.7 L16.4 6 H19.5 A2 2 0 0 1 21.5 8 V18 A2 2 0 0 1 19.5 20 H4.5 A2 2 0 0 1 2.5 18 Z M12 8.6 A4.3 4.3 0 1 0 12.01 8.6 Z M12 10.8 A2.1 2.1 0 1 1 11.99 10.8 Z" },
        safe: { s: "M4.5 5 H19.5 A1.5 1.5 0 0 1 21 6.5 V17.5 A1.5 1.5 0 0 1 19.5 19 H4.5 A1.5 1.5 0 0 1 3 17.5 V6.5 A1.5 1.5 0 0 1 4.5 5 Z M7.5 8.5 H16.5 A0.5 0.5 0 0 1 17 9 V15 A0.5 0.5 0 0 1 16.5 15.5 H7.5 A0.5 0.5 0 0 1 7 15 V9 A0.5 0.5 0 0 1 7.5 8.5 Z" },
        folder: { f: "M2.5 5 A1 1 0 0 1 3.5 4 H9.5 L11.5 6.5 H20.5 A1 1 0 0 1 21.5 7.5 V19 A1 1 0 0 1 20.5 20 H3.5 A1 1 0 0 1 2.5 19 Z" },
        search: { s: "M4 10.5 A6.5 6.5 0 1 0 17 10.5 A6.5 6.5 0 1 0 4 10.5 Z M15.5 15.5 L20.5 20.5" },
        close: { s: "M6 6 L18 18 M18 6 L6 18" },
        undo: { s: "M8 13 L3.5 8.5 L8 4 M3.5 8.5 H14 A6 6 0 0 1 14 20.5 H10" },
        // The Program Monitor's rotate cursor: an arc around a corner with an
        // arrowhead at each end, as Premiere's.
        // Text alignment, as the Properties panel's buttons draw it.
        textLeft: { s: "M4 6 H20 M4 10 H14 M4 14 H20 M4 18 H12" },
        textCenter: { s: "M4 6 H20 M7 10 H17 M4 14 H20 M8 18 H16" },
        textRight: { s: "M4 6 H20 M10 10 H20 M4 14 H20 M12 18 H20" },
        textJustify: { s: "M4 6 H20 M4 10 H20 M4 14 H20 M4 18 H20" },
        // Rotate 90°: a square with a curved arrow over its corner, either way.
        rotateLeft: { s: "M9 10 H19 V20 H9 Z M5 13 A7 7 0 0 1 12 5 H14 M11 2.5 L14 5 L11 7.5" },
        rotateRight: { s: "M5 10 H15 V20 H5 Z M19 13 A7 7 0 0 0 12 5 H10 M13 2.5 L10 5 L13 7.5" },
        rotateCursor: { s: "M5.5 17.5 A12 12 0 0 1 17.5 5.5 M2.8 14.6 L5.5 17.5 L8.6 15 M14.6 2.8 L17.5 5.5 L15 8.6" },
        redo: { s: "M16 13 L20.5 8.5 L16 4 M20.5 8.5 H10 A6 6 0 0 0 10 20.5 H14" },
        wave: { s: "M3 12 H4.5 M7 8.5 V15.5 M10.5 5 V19 M14 8 V16 M17.5 10 V14 M21 12 H19.5" },
        film: { s: "M6 3.5 H18 A1.5 1.5 0 0 1 19.5 5 V19 A1.5 1.5 0 0 1 18 20.5 H6 A1.5 1.5 0 0 1 4.5 19 V5 A1.5 1.5 0 0 1 6 3.5 Z M8.5 3.5 V20.5 M15.5 3.5 V20.5 M4.5 9.2 H8.5 M4.5 14.8 H8.5 M15.5 9.2 H19.5 M15.5 14.8 H19.5" },
        power: { c: [0, -0.88], s: "M12 3 V11 M7 6.2 A7.5 7.5 0 1 0 17 6.2" },
        playInOut: { f: "M9.5 7.5 L16 12 L9.5 16.5 Z", s: "M6.5 4 H4 V20 H6.5 M17.5 4 H20 V20 H17.5" },
        loop: { s: "M17 2.5 L20.5 6 L17 9.5 M3.5 12 V10 A4 4 0 0 1 7.5 6 H20 M7 21.5 L3.5 18 L7 14.5 M20.5 12 V14 A4 4 0 0 1 16.5 18 H4" },
        wrench: { f: "M21 6.6 L17.9 9.7 L14.6 9.4 L14.3 6.1 L17.4 3 A6 6 0 0 0 9.8 10.4 L3 17.2 A2.6 2.6 0 0 0 6.8 21 L13.6 14.2 A6 6 0 0 0 21 6.6 Z" },
        chevronDown: { s: "M6 9 L12 15 L18 9" },
        help: { s: "M12 3.5 A8.5 8.5 0 1 0 12 20.5 A8.5 8.5 0 1 0 12 3.5 Z M9.6 9.6 A2.5 2.5 0 1 1 13.3 11.8 C12.5 12.2 12 12.7 12 13.6 V14.2", f: "M12 15.9 A1.15 1.15 0 1 0 12 18.2 A1.15 1.15 0 1 0 12 15.9 Z" },
        type: { f: "M4 3.5 H20 V8.5 H17.8 V6 H13.4 V18.2 H16 V20.5 H8 V18.2 H10.6 V6 H6.2 V8.5 H4 Z" },
        verticalType: { f: "M3.5 4 V20 H8.5 V17.8 H6 V13.4 H18.2 V16 H20.5 V8 H18.2 V10.6 H6 V6.2 H8.5 V4 Z" },
        polygon: { c: [0, -0.5], s: "M12 3.5 L20.5 9.6 L17.3 19.5 H6.7 L3.5 9.6 Z" },
        objectMask: { s: "M4 9 V5.5 A1.5 1.5 0 0 1 5.5 4 H9 M15 4 H18.5 A1.5 1.5 0 0 1 20 5.5 V9 M20 15 V18.5 A1.5 1.5 0 0 1 18.5 20 H15 M9 20 H5.5 A1.5 1.5 0 0 1 4 18.5 V15 M9 8.5 C11 7.2 14.5 7.5 15.4 10 C16.3 12.6 14 15.8 11.4 15.6 C8.8 15.4 7.2 11 9 8.5 Z" },
        zoom: { s: "M4 10.5 A6.5 6.5 0 1 0 17 10.5 A6.5 6.5 0 1 0 4 10.5 Z M15.5 15.5 L20.5 20.5 M7.5 10.5 H13.5 M10.5 7.5 V13.5" },
        pen: { f: "M12 2.5 L18.5 10.5 L16 17 H8 L5.5 10.5 Z M11 4.5 H13 V9.6 H11 Z M10.1 11.8 A1.9 1.9 0 1 0 13.9 11.8 A1.9 1.9 0 1 0 10.1 11.8 Z M8.5 18.5 H15.5 A0.5 0.5 0 0 1 16 19 V20.5 A0.5 0.5 0 0 1 15.5 21 H8.5 A0.5 0.5 0 0 1 8 20.5 V19 A0.5 0.5 0 0 1 8.5 18.5 Z" },
        eyedropper: { f: "M12.5 7.5 L16.3 3.7 A2.55 2.55 0 0 1 20.3 7.7 L16.5 11.5 Z", s: "M13.5 10.5 L5.5 18.5 L4 20 M11.5 8.5 L15.5 12.5" },
        settings: { f: "M5.5 6 A2.5 2.5 0 1 0 10.5 6 A2.5 2.5 0 1 0 5.5 6 Z M13 12 A2.5 2.5 0 1 0 18 12 A2.5 2.5 0 1 0 13 12 Z M7.5 18 A2.5 2.5 0 1 0 12.5 18 A2.5 2.5 0 1 0 7.5 18 Z", s: "M4 6 H20 M4 12 H20 M4 18 H20" },
        fx: { c: [2.12, 0], s: "M8.5 20.5 C10.5 20.5 10.8 18.6 11.2 15 L12.2 6.5 C12.6 3.6 13.6 3.5 15.5 3.5 M8 10 H14.5 M14.2 13 L20 20 M20 13 L14.2 20" },
        keyframe: { f: "M12 3 L21 12 L12 21 L3 12 Z" },
        stopwatch: { s: "M5 13.5 A7 7 0 1 0 19 13.5 A7 7 0 1 0 5 13.5 Z M12 13.5 L14.8 10.7 M10 3.5 H14 M12 3.5 V6.5 M17.8 7.7 L19.3 6.2" },
        chevronRight: { s: "M9 6 L15 12 L9 18" },
        chevronUp: { s: "M6 15 L12 9 L18 15" },
        import: { s: "M12 3.5 V15 M7.5 10.5 L12 15 L16.5 10.5 M4.5 13 V18.5 A2 2 0 0 0 6.5 20.5 H17.5 A2 2 0 0 0 19.5 18.5 V13" },
        chevronLeft: { s: "M15 6 L9 12 L15 18" },
        popMonitor: { s: "M11 5 H4 V20 H19 V13 M10 14 L20 4 M13 4 H20 V11" },
        dockMonitor: { s: "M11 5 H4 V20 H19 V13 M20 4 L10 14 M10 7 V14 H17" },
        maximize: { s: "M4 9 V4 H9 M15 4 H20 V9 M20 15 V20 H15 M9 20 H4 V15" },
        mixer: { s: "M6 4 V20 M12 4 V20 M18 4 V20", f: "M4 13 H8 V16 H4 Z M10 7 H14 V10 H10 Z M16 11 H20 V14 H16 Z" },
        sequence: { f: "M3.5 4 H20.5 A0.5 0.5 0 0 1 21 4.5 V7.5 A0.5 0.5 0 0 1 20.5 8 H3.5 A0.5 0.5 0 0 1 3 7.5 V4.5 A0.5 0.5 0 0 1 3.5 4 Z M3.5 10 H13.5 A0.5 0.5 0 0 1 14 10.5 V13.5 A0.5 0.5 0 0 1 13.5 14 H3.5 A0.5 0.5 0 0 1 3 13.5 V10.5 A0.5 0.5 0 0 1 3.5 10 Z M3.5 16 H17.5 A0.5 0.5 0 0 1 18 16.5 V19.5 A0.5 0.5 0 0 1 17.5 20 H3.5 A0.5 0.5 0 0 1 3 19.5 V16.5 A0.5 0.5 0 0 1 3.5 16 Z" },
        proxy: { s: "M10 14 H5.5 A1.5 1.5 0 0 1 4 12.5 V5.5 A1.5 1.5 0 0 1 5.5 4 H12.5 A1.5 1.5 0 0 1 14 5.5 V10 M11.5 10 H18.5 A1.5 1.5 0 0 1 20 11.5 V18.5 A1.5 1.5 0 0 1 18.5 20 H11.5 A1.5 1.5 0 0 1 10 18.5 V11.5 A1.5 1.5 0 0 1 11.5 10 Z" },
        record: { f: "M5 12 A7 7 0 1 0 19 12 A7 7 0 1 0 5 12 Z" },
        transition: { f: "M3 5 L12 12 L3 19 Z M21 5 L12 12 L21 19 Z" },
        stop: { f: "M8 6 H16 A2 2 0 0 1 18 8 V16 A2 2 0 0 1 16 18 H8 A2 2 0 0 1 6 16 V8 A2 2 0 0 1 8 6 Z" },
        check: { s: "M5 12.5 L10 17.5 L19 7" },
        dot: { f: "M12 9 A3 3 0 1 1 11.99 9 Z" },
        slide: { s: "M3 4 V20 M21 4 V20", f: "M7 7.5 H17 V16.5 H7 Z M9.5 12 L12 9.8 V14.2 Z M14.5 12 L12 9.8 V14.2 Z" },
        rateStretch: { s: "M3 5 V19 M21 5 V19 M6 12 H18 M9 9 L6 12 L9 15 M15 9 L18 12 L15 15" },
        ellipse: { s: "M12 5 C17 5 21 8 21 12 C21 16 17 19 12 19 C7 19 3 16 3 12 C3 8 7 5 12 5 Z" },
        rectangle: { s: "M5 5.5 H19 A1.5 1.5 0 0 1 20.5 7 V17 A1.5 1.5 0 0 1 19 18.5 H5 A1.5 1.5 0 0 1 3.5 17 V7 A1.5 1.5 0 0 1 5 5.5 Z" },
        dice: { f: "M7.1 8.5 A1.4 1.4 0 1 0 9.9 8.5 A1.4 1.4 0 1 0 7.1 8.5 Z M10.6 12 A1.4 1.4 0 1 0 13.4 12 A1.4 1.4 0 1 0 10.6 12 Z M14.1 15.5 A1.4 1.4 0 1 0 16.9 15.5 A1.4 1.4 0 1 0 14.1 15.5 Z", s: "M6.5 4 H17.5 A2.5 2.5 0 0 1 20 6.5 V17.5 A2.5 2.5 0 0 1 17.5 20 H6.5 A2.5 2.5 0 0 1 4 17.5 V6.5 A2.5 2.5 0 0 1 6.5 4 Z" },
        warning: { s: "M12 3.5 L21.5 20 H2.5 Z M12 9.5 V14.5", f: "M10.9 17.2 A1.1 1.1 0 1 0 13.1 17.2 A1.1 1.1 0 1 0 10.9 17.2 Z" },
        star: { f: "M12 3 L14.6 9 L21 9.6 L16.2 13.8 L17.6 20.2 L12 16.8 L6.4 20.2 L7.8 13.8 L3 9.6 L9.4 9 Z" },
        // Audio Studio types, as the badges on audio clips.
        soundDialogue: { f: "M3 21 V17.5 C3 16 3.8 15 5 14.3 C4 13 3.5 11.5 3.5 10 A6.5 6.5 0 0 1 15.6 7 L17 10.6 H15.4 V13.2 A2.2 2.2 0 0 1 13.2 15.4 H11.5 V21 Z", s: "M18.6 7.2 A5 5 0 0 1 18.6 13.8 M20.8 5 A8.2 8.2 0 0 1 20.8 16" },
        soundMusic: { s: "M9 18 V5.5 L19.5 3.5 V16", f: "M5.5 18 A3 2.6 0 1 0 11.5 18 A3 2.6 0 1 0 5.5 18 Z M16 16 A3 2.6 0 1 0 22 16 A3 2.6 0 1 0 16 16 Z" },
        soundSfx: { f: "M12 2 L14 8.5 L20.5 6 L16.5 11.5 L22 15 L15.2 15.6 L15.5 22 L11.6 17 L7 21.5 L7.8 15.5 L2 14 L7.5 10.6 L4 4.5 L10.1 7.6 Z" },
        soundAmbience: { s: "M3 9 C6 6 9 12 12 9 C15 6 18 12 21 9 M3 15.5 C6 12.5 9 18.5 12 15.5 C15 12.5 18 18.5 21 15.5" },
        mic: { s: "M12 3 A2.8 2.8 0 0 1 14.8 5.8 V11.2 A2.8 2.8 0 0 1 9.2 11.2 V5.8 A2.8 2.8 0 0 1 12 3 Z M6 11 A6 6 0 0 0 18 11 M12 17 V21 M8.5 21 H15.5" },
        freeform: { f: "M10 9.5 H19.5 A1.5 1.5 0 0 1 21 11 V18.5 A1.5 1.5 0 0 1 19.5 20 H10 A1.5 1.5 0 0 1 8.5 18.5 V11 A1.5 1.5 0 0 1 10 9.5 Z", s: "M6 16 H4.5 A1.5 1.5 0 0 1 3 14.5 V5.5 A1.5 1.5 0 0 1 4.5 4 H13.5 A1.5 1.5 0 0 1 15 5.5 V7" },
        ruler: { s: "M4.5 7.5 H19.5 A1.5 1.5 0 0 1 21 9 V15 A1.5 1.5 0 0 1 19.5 16.5 H4.5 A1.5 1.5 0 0 1 3 15 V9 A1.5 1.5 0 0 1 4.5 7.5 Z M7 7.5 V10.5 M11 7.5 V11.5 M15 7.5 V10.5 M19 7.5 V11.5" },
        keyboard: { f: "M6 9 H7 A0.5 0.5 0 0 1 7.5 9.5 V10.5 A0.5 0.5 0 0 1 7 11 H6 A0.5 0.5 0 0 1 5.5 10.5 V9.5 A0.5 0.5 0 0 1 6 9 Z M10 9 H11 A0.5 0.5 0 0 1 11.5 9.5 V10.5 A0.5 0.5 0 0 1 11 11 H10 A0.5 0.5 0 0 1 9.5 10.5 V9.5 A0.5 0.5 0 0 1 10 9 Z M14 9 H15 A0.5 0.5 0 0 1 15.5 9.5 V10.5 A0.5 0.5 0 0 1 15 11 H14 A0.5 0.5 0 0 1 13.5 10.5 V9.5 A0.5 0.5 0 0 1 14 9 Z M17 9 H18 A0.5 0.5 0 0 1 18.5 9.5 V10.5 A0.5 0.5 0 0 1 18 11 H17 A0.5 0.5 0 0 1 16.5 10.5 V9.5 A0.5 0.5 0 0 1 17 9 Z", s: "M4.5 5.5 H19.5 A2 2 0 0 1 21.5 7.5 V16.5 A2 2 0 0 1 19.5 18.5 H4.5 A2 2 0 0 1 2.5 16.5 V7.5 A2 2 0 0 1 4.5 5.5 Z M7.5 15 H16.5" },
        addMarker: { s: "M7 3.5 H17 A1.5 1.5 0 0 1 18.5 5 V13.6 L12 20.5 L5.5 13.6 V5 A1.5 1.5 0 0 1 7 3.5 Z M12 7.5 V14 M8.75 10.75 H15.25" },
        clearIn: { c: [2.5, 0], s: "M15 4 H9 V20 H15 M14 10 L20 16 M20 10 L14 16" },
        clearOut: { c: [-2.5, 0], s: "M9 4 H15 V20 H9 M4 10 L10 16 M10 10 L4 16" },
        markClip: { f: "M10 9 H14 A1 1 0 0 1 15 10 V14 A1 1 0 0 1 14 15 H10 A1 1 0 0 1 9 14 V10 A1 1 0 0 1 10 9 Z", s: "M8 4 H5 V20 H8 M16 4 H19 V20 H16" },
        prevMarker: { c: [1, -1], f: "M16 4 H22 V11 L19 14 L16 11 Z M13 6 L4 12 L13 18 Z" },
        nextMarker: { c: [-1, -1], f: "M2 4 H8 V11 L5 14 L2 11 Z M11 6 L20 12 L11 18 Z" },
        playAround: { f: "M8.5 6 L16.5 12 L8.5 18 Z", s: "M4 6 V18 M20 6 V18" },
        shuttleLeft: { f: "M12 6 L4 12 L12 18 Z M20 6 L12 12 L20 18 Z" },
        shuttleRight: { f: "M4 6 L12 12 L4 18 Z M12 6 L20 12 L12 18 Z" },
        compare: { s: "M4.5 5 H19.5 A1.5 1.5 0 0 1 21 6.5 V17.5 A1.5 1.5 0 0 1 19.5 19 H4.5 A1.5 1.5 0 0 1 3 17.5 V6.5 A1.5 1.5 0 0 1 4.5 5 Z M12 5 V19" },
        multicam: { s: "M4 4 H10 A1 1 0 0 1 11 5 V10 A1 1 0 0 1 10 11 H4 A1 1 0 0 1 3 10 V5 A1 1 0 0 1 4 4 Z M14 4 H20 A1 1 0 0 1 21 5 V10 A1 1 0 0 1 20 11 H14 A1 1 0 0 1 13 10 V5 A1 1 0 0 1 14 4 Z M4 13 H10 A1 1 0 0 1 11 14 V19 A1 1 0 0 1 10 20 H4 A1 1 0 0 1 3 19 V14 A1 1 0 0 1 4 13 Z M14 13 H20 A1 1 0 0 1 21 14 V19 A1 1 0 0 1 20 20 H14 A1 1 0 0 1 13 19 V14 A1 1 0 0 1 14 13 Z" },
        trim: { s: "M12 3 V21 M5 8 V16 M19 8 V16", f: "M6 12 L10 9 V15 Z M18 12 L14 9 V15 Z" },
        spacer: { s: "M4 12 H20 M4 9 V15 M20 9 V15" },
        syncLock: { f: "M2.5 5 H14 V10.5 H2.5 Z M2.5 13.5 H14 V19 H2.5 Z", s: "M17 7.5 H21 V16.5 H17" },
        // The playhead's head and line over the clip it picks.
        selectionFollows: { f: "M8.5 2.5 H15.5 V5.2 L12 8.2 L8.5 5.2 Z M2.5 11 H10.6 V18 H2.5 Z M13.4 11 H21.5 V18 H13.4 Z", s: "M12 7.5 V21.5" },
        insertNest: { s: "M12 2.5 V21.5 M3 8 H9.5 M14.5 8 H21 M3 16 H9.5 M14.5 16 H21", f: "M3 10.5 H9.5 V13.5 H3 Z M14.5 10.5 H21 V13.5 H14.5 Z" },
        transformBox: { f: "M3 3 H7 V7 H3 Z M17 3 H21 V7 H17 Z M3 17 H7 V21 H3 Z M17 17 H21 V21 H17 Z", s: "M8.5 5 H15.5 M8.5 19 H15.5 M5 8.5 V15.5 M19 8.5 V15.5" },
        zoomPage: { c: [0.75, 0.5], s: "M13 3.5 H4 V20.5 H9 M13 3.5 L16 6.5 V8.5 M15.2 10.5 A4.3 4.3 0 1 1 15.19 10.5 Z M18.4 18.4 L21.5 21.5" },
        chevronsRight: { s: "M5 6 L11 12 L5 18 M13 6 L19 12 L13 18" },
        rectTool: { f: "M7 7.5 H17 A0.5 0.5 0 0 1 17.5 8 V16 A0.5 0.5 0 0 1 17 16.5 H7 A0.5 0.5 0 0 1 6.5 16 V8 A0.5 0.5 0 0 1 7 7.5 Z", s: "M5.5 4.5 H18.5 A2 2 0 0 1 20.5 6.5 V17.5 A2 2 0 0 1 18.5 19.5 H5.5 A2 2 0 0 1 3.5 17.5 V6.5 A2 2 0 0 1 5.5 4.5 Z" },
        listView: { c: [0.5, 0], f: "M3 5 H7.5 V9 H3 Z M3 15 H7.5 V19 H3 Z", s: "M11 7 H21 M11 17 H21" },
        iconView: { f: "M5 4 H19 V15.5 H5 Z M5 17.5 H19 V20 H5 Z" },
        sortIcon: { s: "M4 6 H20 M4 10 H17 M4 14 H13 M4 18 H17" },
        automate: { f: "M2.5 6 H7 V18 H2.5 Z M8.5 6 H12.5 V18 H8.5 Z M14 6 H17.5 V18 H14 Z M19 6 H21.5 V18 H19 Z" },
        newBin: { s: "M3 6 A1 1 0 0 1 4 5 H9.2 L11.2 7.5 H20 A1 1 0 0 1 21 8.5 V18.5 A1 1 0 0 1 20 19.5 H4 A1 1 0 0 1 3 18.5 Z M12 10.5 V16.5 M9 13.5 H15" },
        newItem: { s: "M6 3.5 H13.5 L18.5 8.5 V20.5 H6 Z M13.5 3.5 V8.5 H18.5" },
        // A floppy disk: Save Preset.
        save: { s: "M4.5 3.5 H16.5 L20.5 7.5 V20.5 H3.5 V3.5 Z M7.5 3.5 V8.5 H15.5 V3.5 M7 20.5 V13.5 H17 V20.5" },
        trashOutline: { s: "M4 6.5 H20 M9.5 6.5 V4.5 A1 1 0 0 1 10.5 3.5 H13.5 A1 1 0 0 1 14.5 4.5 V6.5 M6 6.5 L6.9 19.1 A1.5 1.5 0 0 0 8.4 20.5 H15.6 A1.5 1.5 0 0 0 17.1 19.1 L18 6.5 M10 10.5 V16.5 M14 10.5 V16.5" },
        pencil: { f: "M3 21 L4.3 15.3 L15.6 4 A1.4 1.4 0 0 1 17.6 4 L20 6.4 A1.4 1.4 0 0 1 20 8.4 L8.7 19.7 Z" },
        // Reset: an arrow turning back on itself, counter-clockwise.
        resetArrow: { s: "M4 12 A8 8 0 1 0 12 4 A8.6 8.6 0 0 0 6 6.5 L4 8.5 M4 3.5 V8.5 H9" },
        crop: { s: "M7 2.5 V17 H21.5 M2.5 7 H17 V21.5" },
        stopwatchOn: { f: "M5 13.5 A7 7 0 1 0 19 13.5 A7 7 0 1 0 5 13.5 Z M11 14.4 L14.3 11.1 L15.4 12.2 L12.1 15.5 Z", s: "M10 3.5 H14 M12 3.5 V6.5 M17.8 7.7 L19.3 6.2" },
        keyframeOutline: { s: "M12 4 L20 12 L12 20 L4 12 Z" },
        colorControls: { s: "M12 3 A9 9 0 1 1 11.99 3 Z", f: "M12 3 A9 9 0 0 1 12 21 Z" },
        hamburger: { s: "M4 6.5 H20 M4 12 H20 M4 17.5 H20" },
        showFx: { c: [0, -1], s: "M12 2 V7 M12 14 V20", f: "M8 3 L12 7 L16 3 Z" },
        cornerTriangle: { f: "M23 9 V23 H9 Z" },
        cornerDown: { f: "M5 8 H19 L12 16 Z" },
        cornerUp: { f: "M5 16 H19 L12 8 Z" },
        // The keyframe navigator's arrows: small solid triangles.
        // A funnel: Filter Properties.
        funnel: { f: "M3.5 4.5 H20.5 L14 12.5 V19.5 L10 17.5 V12.5 Z" },
        kfPrev: { f: "M16 5 V19 L7 12 Z" },
        kfNext: { f: "M8 5 V19 L17 12 Z" },
        kfLinear: { f: "M12 4.5 L19.5 12 L12 19.5 L4.5 12 Z" },
        kfLinearEdge: { f: "M12 2.6 L21.4 12 L12 21.4 L2.6 12 Z" },
        kfBezier: { f: "M6.5 5 H17.5 L13 12 L17.5 19 H6.5 L11 12 Z" },
        kfBezierEdge: { f: "M4.6 3.6 H19.4 L14.7 12 L19.4 20.4 H4.6 L9.3 12 Z" },
        kfAuto: { f: "M12 5.5 A6.5 6.5 0 1 1 11.99 5.5 Z" },
        kfAutoEdge: { f: "M12 3.6 A8.4 8.4 0 1 1 11.99 3.6 Z" },
        kfHold: { f: "M12 4.5 L4.5 12 L12 19.5 Z M12 6 H18.5 V18 H12 Z" },
        kfHoldEdge: { f: "M13 2.6 L2.6 12 L13 21.4 V19.8 H20.2 V4.2 H13 Z" },
        // Speed keyframe halves (Time Remapping), as Premiere draws them
        // pulled apart: the left and right halves of the diamond.
        kfSpeedLeft: { f: "M12 4.5 L4.5 12 L12 19.5 Z" },
        kfSpeedLeftEdge: { f: "M13 2.6 L2.6 12 L13 21.4 Z" },
        kfSpeedRight: { f: "M12 4.5 L19.5 12 L12 19.5 Z" },
        kfSpeedRightEdge: { f: "M11 2.6 L21.4 12 L11 21.4 Z" },
        // A roving key: a small dot, its time set by the keys around it.
        kfRove: { f: "M12 8.5 A3.5 3.5 0 1 1 11.99 8.5 Z" },
        kfRoveEdge: { f: "M12 6.8 A5.2 5.2 0 1 1 11.99 6.8 Z" },
        // The Effects panel's Accelerated badge: a bolt.
        accelerated: { f: "M13.5 2 L5 13.5 H11 L9.5 22 L19 9.5 H13 Z" },
        sends: { c: [-1, -0.38], s: "M4 20 L13 11 M13 11 A4 4 0 1 1 18 6 M9 12 L12 15", f: "M15 4 A3 3 0 1 1 14.99 4 Z" },
        // Properties panel (Premiere 25): its tabs, Clip/Source and buttons.
        ccBox: { s: "M5 5.5 H19 A2 2 0 0 1 21 7.5 V16.5 A2 2 0 0 1 19 18.5 H5 A2 2 0 0 1 3 16.5 V7.5 A2 2 0 0 1 5 5.5 Z M10.5 10 A2.3 2.3 0 1 0 10.5 14 M17 10 A2.3 2.3 0 1 0 17 14" },
        template: { f: "M8 17.5 L11 13 L13.5 16 L15 14.5 L16.5 17.5 Z M8.4 8 A1.6 1.6 0 1 0 11.6 8 A1.6 1.6 0 1 0 8.4 8 Z", s: "M6.5 3 H17.5 A1.5 1.5 0 0 1 19 4.5 V19.5 A1.5 1.5 0 0 1 17.5 21 H6.5 A1.5 1.5 0 0 1 5 19.5 V4.5 A1.5 1.5 0 0 1 6.5 3 Z" },
        info: { s: "M12 2.8 A9.2 9.2 0 1 1 11.99 2.8 Z M12 11 V17", f: "M12 6.4 A1.3 1.3 0 1 1 11.99 6.4 Z" },
        speedGauge: { c: [0, 0.5], s: "M3.5 17 A8.5 8.5 0 1 1 20.5 17 M12 15 L16 8" },
        fillFrame: { f: "M6 8 H18 A0.5 0.5 0 0 1 18.5 8.5 V15.5 A0.5 0.5 0 0 1 18 16 H6 A0.5 0.5 0 0 1 5.5 15.5 V8.5 A0.5 0.5 0 0 1 6 8 Z", s: "M4 5 H20 A1.5 1.5 0 0 1 21.5 6.5 V17.5 A1.5 1.5 0 0 1 20 19 H4 A1.5 1.5 0 0 1 2.5 17.5 V6.5 A1.5 1.5 0 0 1 4 5 Z" },
        fitFrame: { f: "M9 8 H15 A0.5 0.5 0 0 1 15.5 8.5 V15.5 A0.5 0.5 0 0 1 15 16 H9 A0.5 0.5 0 0 1 8.5 15.5 V8.5 A0.5 0.5 0 0 1 9 8 Z", s: "M4 5 H20 A1.5 1.5 0 0 1 21.5 6.5 V17.5 A1.5 1.5 0 0 1 20 19 H4 A1.5 1.5 0 0 1 2.5 17.5 V6.5 A1.5 1.5 0 0 1 4 5 Z" },
        clipBars: { s: "M4 4 V20 M4 8 H13 M4 12 H20 M4 16 H11" },
        sourceClip: { s: "M3 4 H17 V18 H3 Z M3 8 H17 M7 4 V8 M13 4 V8", f: "M15 14 H21 V21 H15 Z" },
        more: { f: "M5 10.2 A1.8 1.8 0 1 1 4.99 10.2 Z M12 10.2 A1.8 1.8 0 1 1 11.99 10.2 Z M19 10.2 A1.8 1.8 0 1 1 18.99 10.2 Z" },
        // The Color panel: its mask tools (dashed outlines, as Premiere
        // draws them), the tonal range switches and the Detail settings.
        maskEllipse: { s: "M12 5 C17 5 21 8 21 12 M21 12 C21 16 17 19 12 19 M9 18.6 C5.5 17.8 3 15.2 3 12 M3 12 C3 8.8 5.5 6.2 9 5.4" },
        maskRect: { s: "M4 6 H9 M12 6 H15 M18 6 H20 V9 M20 12 V14 M20 17 V18 H17 M14 18 H11 M8 18 H4 V15 M4 12 V10 M4 7 V6" },
        maskPen: { s: "M4 20 L5 15.5 L15.5 5 A1.4 1.4 0 0 1 17.5 5 L19 6.5 A1.4 1.4 0 0 1 19 8.5 L8.5 19 Z M13.5 7 L17 10.5" },
        maskHsl: { s: "M12 3.5 C12 3.5 6 10 6 14 A6 6 0 0 0 18 14 C18 10 12 3.5 12 3.5 Z", f: "M12 9 L15.4 14 A3.6 3.6 0 0 1 8.6 14 Z" },
        maskLuma: { s: "M12 4 V6 M12 18 V20 M4 12 H6 M18 12 H20 M6.3 6.3 L7.7 7.7 M16.3 16.3 L17.7 17.7 M6.3 17.7 L7.7 16.3 M16.3 7.7 L17.7 6.3", f: "M12 8.5 A3.5 3.5 0 1 1 11.99 8.5 Z" },
        globe: { s: "M12 3.5 A8.5 8.5 0 1 1 11.99 3.5 Z M3.5 12 H20.5 M12 3.5 C8.5 7 8.5 17 12 20.5 M12 3.5 C15.5 7 15.5 17 12 20.5" },
        // A mask's Inverted switch: the frame filled round a hole.
        invert: { s: "M4 5 H20 V19 H4 Z", f: "M4 5 H20 V19 H4 Z M12 8 A4 4 0 1 0 12.01 8 Z" },
        halfCircle: { s: "M12 4 A8 8 0 1 1 11.99 4 Z", f: "M12 4 A8 8 0 0 0 12 20 Z" },
        sun: { s: "M12 2.5 V4.5 M12 19.5 V21.5 M2.5 12 H4.5 M19.5 12 H21.5 M5.3 5.3 L6.7 6.7 M17.3 17.3 L18.7 18.7 M5.3 18.7 L6.7 17.3 M17.3 6.7 L18.7 5.3", f: "M12 7.5 A4.5 4.5 0 1 1 11.99 7.5 Z" },
        sliders: { f: "M6.5 8 A2.5 2.5 0 1 0 11.5 8 A2.5 2.5 0 1 0 6.5 8 Z M12.5 16 A2.5 2.5 0 1 0 17.5 16 A2.5 2.5 0 1 0 12.5 16 Z", s: "M4 8 H20 M4 16 H20" }
    })
}
