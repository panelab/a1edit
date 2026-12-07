import QtQuick
import QtQuick.Controls.Basic

// The emoji picker for titles: a sheet of emoji by category with a search
// field and the ones used lately first. Picking one emits `picked` and the
// text editor puts it at the caret; the renderer draws it in the emoji font
// (Preferences > Graphics).
Popup {
    id: picker
    signal picked(string emoji)
    // Most recent first, kept for the session.
    property var recent: []
    property string query: ""
    property int category: 0
    padding: 8
    width: 8 * 34 + 2 * padding
    height: 300
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    focus: true

    // Each entry: the emoji, then the words it's found by.
    readonly property var categories: [
        { name: qsTr("Smileys"), icon: "😀", items: [
            ["😀", QT_TR_NOOP("grinning smile happy")], ["😃", QT_TR_NOOP("smiley happy")], ["😄", QT_TR_NOOP("smile happy laugh")], ["😁", QT_TR_NOOP("grin beaming")],
            ["😆", QT_TR_NOOP("laughing")], ["😅", QT_TR_NOOP("sweat smile")], ["🤣", QT_TR_NOOP("rofl rolling laughing")], ["😂", QT_TR_NOOP("joy tears laughing")],
            ["🙂", QT_TR_NOOP("slight smile")], ["😉", QT_TR_NOOP("wink")], ["😊", QT_TR_NOOP("blush smile")], ["😇", QT_TR_NOOP("innocent halo angel")],
            ["🥰", QT_TR_NOOP("love hearts smiling")], ["😍", QT_TR_NOOP("heart eyes love")], ["🤩", QT_TR_NOOP("star struck")], ["😘", QT_TR_NOOP("kiss blow")],
            ["😋", QT_TR_NOOP("yum tongue")], ["😛", QT_TR_NOOP("tongue")], ["😜", QT_TR_NOOP("wink tongue crazy")], ["🤪", QT_TR_NOOP("zany crazy")],
            ["🤔", QT_TR_NOOP("thinking hmm")], ["🤨", QT_TR_NOOP("raised eyebrow")], ["😐", QT_TR_NOOP("neutral")], ["😑", QT_TR_NOOP("expressionless")],
            ["😶", QT_TR_NOOP("no mouth silent")], ["🙄", QT_TR_NOOP("eye roll")], ["😏", QT_TR_NOOP("smirk")], ["😬", QT_TR_NOOP("grimace")],
            ["😌", QT_TR_NOOP("relieved")], ["😔", QT_TR_NOOP("pensive sad")], ["😴", QT_TR_NOOP("sleeping zzz")], ["🤯", QT_TR_NOOP("mind blown exploding")],
            ["🥳", QT_TR_NOOP("party celebrate")], ["😎", QT_TR_NOOP("cool sunglasses")], ["🤓", QT_TR_NOOP("nerd glasses")], ["😕", QT_TR_NOOP("confused")],
            ["😮", QT_TR_NOOP("open mouth wow surprised")], ["😲", QT_TR_NOOP("astonished shocked")], ["😳", QT_TR_NOOP("flushed embarrassed")], ["🥺", QT_TR_NOOP("pleading")],
            ["😢", QT_TR_NOOP("cry sad tear")], ["😭", QT_TR_NOOP("sob crying")], ["😱", QT_TR_NOOP("scream fear")], ["😤", QT_TR_NOOP("triumph huff")],
            ["😡", QT_TR_NOOP("angry rage mad")], ["🤬", QT_TR_NOOP("cursing swearing")], ["😈", QT_TR_NOOP("devil smiling")], ["💀", QT_TR_NOOP("skull dead")],
            ["💩", QT_TR_NOOP("poop")], ["🤡", QT_TR_NOOP("clown")], ["👻", QT_TR_NOOP("ghost")], ["👽", QT_TR_NOOP("alien")], ["🤖", QT_TR_NOOP("robot")] ] },
        { name: qsTr("People"), icon: "👍", items: [
            ["👍", QT_TR_NOOP("thumbs up like yes")], ["👎", QT_TR_NOOP("thumbs down dislike no")], ["👌", QT_TR_NOOP("ok")], ["✌️", QT_TR_NOOP("victory peace")],
            ["🤞", QT_TR_NOOP("fingers crossed luck")], ["🤟", QT_TR_NOOP("love you")], ["🤘", QT_TR_NOOP("rock horns")], ["👏", QT_TR_NOOP("clap applause")],
            ["🙌", QT_TR_NOOP("raised hands hooray")], ["👐", QT_TR_NOOP("open hands")], ["🙏", QT_TR_NOOP("pray please thanks")], ["🤝", QT_TR_NOOP("handshake deal")],
            ["👋", QT_TR_NOOP("wave hello bye")], ["✋", QT_TR_NOOP("raised hand stop")], ["👉", QT_TR_NOOP("point right")], ["👈", QT_TR_NOOP("point left")],
            ["👆", QT_TR_NOOP("point up")], ["👇", QT_TR_NOOP("point down")], ["☝️", QT_TR_NOOP("index up")], ["✊", QT_TR_NOOP("fist")],
            ["👊", QT_TR_NOOP("punch fist bump")], ["💪", QT_TR_NOOP("muscle strong flex")], ["🫶", QT_TR_NOOP("heart hands")], ["✍️", QT_TR_NOOP("writing")],
            ["👀", QT_TR_NOOP("eyes look")], ["👁️", QT_TR_NOOP("eye")], ["🧠", QT_TR_NOOP("brain")], ["👶", QT_TR_NOOP("baby")],
            ["🧒", QT_TR_NOOP("child")], ["👩", QT_TR_NOOP("woman")], ["👨", QT_TR_NOOP("man")], ["🧑", QT_TR_NOOP("person")],
            ["👵", QT_TR_NOOP("old woman")], ["👴", QT_TR_NOOP("old man")], ["🧑‍💻", QT_TR_NOOP("technologist laptop coder")], ["🧑‍🎤", QT_TR_NOOP("singer")],
            ["🧑‍🍳", QT_TR_NOOP("cook chef")], ["🧑‍🎨", QT_TR_NOOP("artist")], ["🕺", QT_TR_NOOP("dancing man")], ["💃", QT_TR_NOOP("dancing woman")],
            ["🏃", QT_TR_NOOP("running")], ["🚶", QT_TR_NOOP("walking")], ["🙋", QT_TR_NOOP("raising hand")], ["🤷", QT_TR_NOOP("shrug")],
            ["🤦", QT_TR_NOOP("facepalm")], ["🙇", QT_TR_NOOP("bow")] ] },
        { name: qsTr("Nature"), icon: "🐶", items: [
            ["🐶", QT_TR_NOOP("dog puppy")], ["🐱", QT_TR_NOOP("cat kitten")], ["🐭", QT_TR_NOOP("mouse")], ["🐰", QT_TR_NOOP("rabbit bunny")],
            ["🦊", QT_TR_NOOP("fox")], ["🐻", QT_TR_NOOP("bear")], ["🐼", QT_TR_NOOP("panda")], ["🐨", QT_TR_NOOP("koala")],
            ["🐯", QT_TR_NOOP("tiger")], ["🦁", QT_TR_NOOP("lion")], ["🐮", QT_TR_NOOP("cow")], ["🐷", QT_TR_NOOP("pig")],
            ["🐸", QT_TR_NOOP("frog")], ["🐵", QT_TR_NOOP("monkey")], ["🐔", QT_TR_NOOP("chicken")], ["🐧", QT_TR_NOOP("penguin")],
            ["🐦", QT_TR_NOOP("bird")], ["🦄", QT_TR_NOOP("unicorn")], ["🐝", QT_TR_NOOP("bee")], ["🦋", QT_TR_NOOP("butterfly")],
            ["🐢", QT_TR_NOOP("turtle")], ["🐍", QT_TR_NOOP("snake")], ["🐙", QT_TR_NOOP("octopus")], ["🐬", QT_TR_NOOP("dolphin")],
            ["🐳", QT_TR_NOOP("whale")], ["🦈", QT_TR_NOOP("shark")], ["🌵", QT_TR_NOOP("cactus")], ["🌲", QT_TR_NOOP("tree evergreen")],
            ["🌴", QT_TR_NOOP("palm tree")], ["🍀", QT_TR_NOOP("clover luck")], ["🍁", QT_TR_NOOP("maple leaf autumn")], ["🌸", QT_TR_NOOP("blossom flower")],
            ["🌹", QT_TR_NOOP("rose flower")], ["🌻", QT_TR_NOOP("sunflower")], ["🌞", QT_TR_NOOP("sun face")], ["🌙", QT_TR_NOOP("moon crescent")],
            ["⭐", QT_TR_NOOP("star")], ["🌟", QT_TR_NOOP("glowing star")], ["✨", QT_TR_NOOP("sparkles")], ["⚡", QT_TR_NOOP("lightning zap")],
            ["🔥", QT_TR_NOOP("fire hot lit")], ["🌈", QT_TR_NOOP("rainbow")], ["☀️", QT_TR_NOOP("sun sunny")], ["⛅", QT_TR_NOOP("cloud sun")],
            ["🌧️", QT_TR_NOOP("rain")], ["❄️", QT_TR_NOOP("snowflake cold")], ["⛄", QT_TR_NOOP("snowman")], ["🌊", QT_TR_NOOP("wave ocean")] ] },
        { name: qsTr("Food"), icon: "🍕", items: [
            ["🍎", QT_TR_NOOP("apple")], ["🍌", QT_TR_NOOP("banana")], ["🍉", QT_TR_NOOP("watermelon")], ["🍇", QT_TR_NOOP("grapes")],
            ["🍓", QT_TR_NOOP("strawberry")], ["🍒", QT_TR_NOOP("cherries")], ["🍑", QT_TR_NOOP("peach")], ["🥑", QT_TR_NOOP("avocado")],
            ["🍅", QT_TR_NOOP("tomato")], ["🌶️", QT_TR_NOOP("pepper hot")], ["🌽", QT_TR_NOOP("corn")], ["🥕", QT_TR_NOOP("carrot")],
            ["🍞", QT_TR_NOOP("bread")], ["🧀", QT_TR_NOOP("cheese")], ["🍳", QT_TR_NOOP("egg cooking")], ["🥓", QT_TR_NOOP("bacon")],
            ["🍔", QT_TR_NOOP("burger hamburger")], ["🍟", QT_TR_NOOP("fries")], ["🍕", QT_TR_NOOP("pizza")], ["🌭", QT_TR_NOOP("hot dog")],
            ["🌮", QT_TR_NOOP("taco")], ["🍣", QT_TR_NOOP("sushi")], ["🍜", QT_TR_NOOP("noodles ramen")], ["🍿", QT_TR_NOOP("popcorn movie")],
            ["🍩", QT_TR_NOOP("donut doughnut")], ["🍪", QT_TR_NOOP("cookie")], ["🎂", QT_TR_NOOP("birthday cake")], ["🍰", QT_TR_NOOP("cake")],
            ["🍫", QT_TR_NOOP("chocolate")], ["🍦", QT_TR_NOOP("ice cream")], ["☕", QT_TR_NOOP("coffee hot")], ["🍵", QT_TR_NOOP("tea")],
            ["🍺", QT_TR_NOOP("beer")], ["🍻", QT_TR_NOOP("cheers beers")], ["🍷", QT_TR_NOOP("wine")], ["🥂", QT_TR_NOOP("champagne toast cheers")] ] },
        { name: qsTr("Activities"), icon: "⚽", items: [
            ["⚽", QT_TR_NOOP("soccer football")], ["🏀", QT_TR_NOOP("basketball")], ["🏈", QT_TR_NOOP("american football")], ["⚾", QT_TR_NOOP("baseball")],
            ["🎾", QT_TR_NOOP("tennis")], ["🏐", QT_TR_NOOP("volleyball")], ["🏓", QT_TR_NOOP("ping pong")], ["⛳", QT_TR_NOOP("golf")],
            ["🏆", QT_TR_NOOP("trophy win")], ["🥇", QT_TR_NOOP("gold medal first")], ["🥈", QT_TR_NOOP("silver medal second")], ["🥉", QT_TR_NOOP("bronze medal third")],
            ["🎮", QT_TR_NOOP("video game controller")], ["🎲", QT_TR_NOOP("dice game")], ["🎯", QT_TR_NOOP("target bullseye")], ["🎳", QT_TR_NOOP("bowling")],
            ["🎨", QT_TR_NOOP("art palette paint")], ["🎬", QT_TR_NOOP("clapper film movie")], ["🎤", QT_TR_NOOP("microphone sing")], ["🎧", QT_TR_NOOP("headphones music")],
            ["🎸", QT_TR_NOOP("guitar")], ["🎹", QT_TR_NOOP("piano keys")], ["🥁", QT_TR_NOOP("drum")], ["🎻", QT_TR_NOOP("violin")],
            ["🎉", QT_TR_NOOP("party popper tada celebrate")], ["🎊", QT_TR_NOOP("confetti")], ["🎈", QT_TR_NOOP("balloon")], ["🎁", QT_TR_NOOP("gift present")],
            ["🎄", QT_TR_NOOP("christmas tree")], ["🎃", QT_TR_NOOP("pumpkin halloween")], ["🎆", QT_TR_NOOP("fireworks")], ["🎟️", QT_TR_NOOP("ticket")] ] },
        { name: qsTr("Travel"), icon: "✈️", items: [
            ["🚗", QT_TR_NOOP("car")], ["🚕", QT_TR_NOOP("taxi")], ["🚌", QT_TR_NOOP("bus")], ["🚑", QT_TR_NOOP("ambulance")],
            ["🚓", QT_TR_NOOP("police car")], ["🚒", QT_TR_NOOP("fire engine")], ["🚲", QT_TR_NOOP("bicycle bike")], ["🏍️", QT_TR_NOOP("motorcycle")],
            ["🚀", QT_TR_NOOP("rocket launch")], ["✈️", QT_TR_NOOP("airplane plane flight")], ["🚁", QT_TR_NOOP("helicopter")], ["⛵", QT_TR_NOOP("sailboat")],
            ["🚢", QT_TR_NOOP("ship")], ["🚂", QT_TR_NOOP("train locomotive")], ["🚦", QT_TR_NOOP("traffic light")], ["⛽", QT_TR_NOOP("fuel gas")],
            ["🏠", QT_TR_NOOP("house home")], ["🏢", QT_TR_NOOP("office building")], ["🏰", QT_TR_NOOP("castle")], ["🗽", QT_TR_NOOP("statue liberty")],
            ["🗼", QT_TR_NOOP("tower")], ["⛰️", QT_TR_NOOP("mountain")], ["🏖️", QT_TR_NOOP("beach")], ["🏝️", QT_TR_NOOP("island")],
            ["🌍", QT_TR_NOOP("globe earth world")], ["🗺️", QT_TR_NOOP("map world")], ["📍", QT_TR_NOOP("pin location")], ["🧭", QT_TR_NOOP("compass")] ] },
        { name: qsTr("Objects"), icon: "💡", items: [
            ["📱", QT_TR_NOOP("phone mobile")], ["💻", QT_TR_NOOP("laptop computer")], ["🖥️", QT_TR_NOOP("desktop computer")], ["⌨️", QT_TR_NOOP("keyboard")],
            ["📷", QT_TR_NOOP("camera photo")], ["🎥", QT_TR_NOOP("movie camera video")], ["📺", QT_TR_NOOP("television tv")], ["📻", QT_TR_NOOP("radio")],
            ["🔋", QT_TR_NOOP("battery")], ["🔌", QT_TR_NOOP("plug")], ["💡", QT_TR_NOOP("bulb idea light")], ["🔦", QT_TR_NOOP("flashlight")],
            ["📚", QT_TR_NOOP("books")], ["📖", QT_TR_NOOP("book open")], ["✏️", QT_TR_NOOP("pencil")], ["📝", QT_TR_NOOP("memo note")],
            ["📌", QT_TR_NOOP("pushpin")], ["📎", QT_TR_NOOP("paperclip")], ["✂️", QT_TR_NOOP("scissors cut")], ["🔒", QT_TR_NOOP("lock locked")],
            ["🔑", QT_TR_NOOP("key")], ["🔨", QT_TR_NOOP("hammer")], ["🛠️", QT_TR_NOOP("tools")], ["⚙️", QT_TR_NOOP("gear settings")],
            ["💰", QT_TR_NOOP("money bag")], ["💵", QT_TR_NOOP("dollar cash")], ["💳", QT_TR_NOOP("credit card")], ["💎", QT_TR_NOOP("gem diamond")],
            ["📦", QT_TR_NOOP("package box")], ["📅", QT_TR_NOOP("calendar date")], ["⏰", QT_TR_NOOP("alarm clock")], ["⌛", QT_TR_NOOP("hourglass time")],
            ["🔔", QT_TR_NOOP("bell notification")], ["📣", QT_TR_NOOP("megaphone announce")], ["📢", QT_TR_NOOP("loudspeaker")], ["🔍", QT_TR_NOOP("search magnifier")] ] },
        { name: qsTr("Symbols"), icon: "❤️", items: [
            ["❤️", QT_TR_NOOP("red heart love")], ["🧡", QT_TR_NOOP("orange heart")], ["💛", QT_TR_NOOP("yellow heart")], ["💚", QT_TR_NOOP("green heart")],
            ["💙", QT_TR_NOOP("blue heart")], ["💜", QT_TR_NOOP("purple heart")], ["🖤", QT_TR_NOOP("black heart")], ["🤍", QT_TR_NOOP("white heart")],
            ["💔", QT_TR_NOOP("broken heart")], ["💕", QT_TR_NOOP("two hearts")], ["💖", QT_TR_NOOP("sparkling heart")], ["💯", QT_TR_NOOP("hundred 100 perfect")],
            ["✅", QT_TR_NOOP("check mark done yes")], ["❌", QT_TR_NOOP("cross mark no wrong")], ["⭕", QT_TR_NOOP("circle")], ["❗", QT_TR_NOOP("exclamation")],
            ["❓", QT_TR_NOOP("question")], ["⚠️", QT_TR_NOOP("warning caution")], ["🚫", QT_TR_NOOP("prohibited no")], ["⛔", QT_TR_NOOP("no entry")],
            ["➡️", QT_TR_NOOP("arrow right")], ["⬅️", QT_TR_NOOP("arrow left")], ["⬆️", QT_TR_NOOP("arrow up")], ["⬇️", QT_TR_NOOP("arrow down")],
            ["🔄", QT_TR_NOOP("repeat refresh")], ["▶️", QT_TR_NOOP("play")], ["⏸️", QT_TR_NOOP("pause")], ["⏹️", QT_TR_NOOP("stop")],
            ["🔴", QT_TR_NOOP("red circle record")], ["🟢", QT_TR_NOOP("green circle")], ["🔵", QT_TR_NOOP("blue circle")], ["🟡", QT_TR_NOOP("yellow circle")],
            ["🆕", QT_TR_NOOP("new")], ["🆗", QT_TR_NOOP("ok button")], ["🔝", QT_TR_NOOP("top")], ["™️", QT_TR_NOOP("trademark")],
            ["©️", QT_TR_NOOP("copyright")], ["®️", QT_TR_NOOP("registered")], ["💬", QT_TR_NOOP("speech bubble chat")], ["💤", QT_TR_NOOP("zzz sleep")] ] }
    ]
    // Each emoji with its words in English and in the interface's language
    // (the keywords are translatable), lower case, made once per language.
    readonly property var searchable: {
        const out = []
        for (const c of categories)
            for (const e of c.items) {
                const translated = qsTr(e[1])
                out.push([e[0], (translated === e[1] ? e[1] : e[1] + " " + translated).toLowerCase()])
            }
        return out
    }
    // What the grid shows: search matches over every category, or the
    // category picked (Recent is -1).
    readonly property var shown: {
        const q = query.trim().toLowerCase()
        if (q !== "") {
            const out = []
            for (const e of searchable)
                if (e[1].indexOf(q) >= 0)
                    out.push(e[0])
            return out
        }
        if (category < 0)
            return recent
        return categories[category].items.map(e => e[0])
    }
    function use(emoji) {
        recent = [emoji].concat(recent.filter(e => e !== emoji)).slice(0, 24)
        close()
        picked(emoji)
    }
    onAboutToShow: {
        query = ""
        search.text = ""
        category = recent.length > 0 ? -1 : 0
        search.forceActiveFocus()
    }

    background: Rectangle {
        color: Style.menu
        radius: Style.menuRadius
        border.color: Style.menuRim
        border.width: 1
    }
    contentItem: Column {
        spacing: 6
        PTextField {
            id: search
            objectName: "emojiSearch"
            width: parent.width
            placeholderText: qsTr("Search emoji")
            onTextChanged: picker.query = text
            Keys.onReturnPressed: if (picker.shown.length > 0) picker.use(picker.shown[0])
            Keys.onEnterPressed: if (picker.shown.length > 0) picker.use(picker.shown[0])
            // Down goes into the grid; the arrows move there and Enter
            // inserts the highlighted one.
            Keys.onDownPressed: if (grid.count > 0) { grid.currentIndex = 0; grid.forceActiveFocus() }
        }
        Row {
            visible: picker.query === ""
            spacing: 2
            Repeater {
                model: picker.categories.length + 1
                Rectangle {
                    readonly property int cat: index - 1
                    width: 30; height: 24; radius: 4
                    visible: cat >= 0 || picker.recent.length > 0
                    color: picker.category === cat ? Style.selection : catArea.containsMouse ? Style.hover : "transparent"
                    Text {
                        anchors.centerIn: parent
                        text: parent.cat < 0 ? "🕘" : picker.categories[parent.cat].icon
                        font.pixelSize: 15
                    }
                    MouseArea {
                        id: catArea
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: picker.category = parent.cat
                    }
                    activeFocusOnTab: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: cat < 0 ? qsTr("Recently used") : picker.categories[cat].name
                    Keys.onSpacePressed: picker.category = cat
                    Keys.onReturnPressed: picker.category = cat
                    border.width: activeFocus ? 1 : 0
                    border.color: Style.accent
                    PTip { visible: catArea.containsMouse; text: parent.cat < 0 ? qsTr("Recently used") : picker.categories[parent.cat].name }
                }
            }
        }
        GridView {
            id: grid
            objectName: "emojiGrid"
            width: parent.width
            height: picker.availableHeight - search.height - (picker.query === "" ? 30 : 0) - 12
            cellWidth: 34
            cellHeight: 34
            clip: true
            model: picker.shown
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            keyNavigationEnabled: true
            currentIndex: -1
            Keys.onReturnPressed: if (currentIndex >= 0) picker.use(picker.shown[currentIndex])
            Keys.onEnterPressed: if (currentIndex >= 0) picker.use(picker.shown[currentIndex])
            Keys.onUpPressed: (event) => {
                if (currentIndex < Math.floor(width / cellWidth)) { search.forceActiveFocus(); event.accepted = true }
                else event.accepted = false
            }
            delegate: Rectangle {
                required property string modelData
                required property int index
                width: 32; height: 32; radius: 5
                color: cell.containsMouse ? Style.hover : grid.activeFocus && grid.currentIndex === index ? Style.selection : "transparent"
                Accessible.role: Accessible.Button
                Accessible.name: modelData
                Text {
                    anchors.centerIn: parent
                    text: parent.modelData
                    font.pixelSize: 20
                }
                MouseArea {
                    id: cell
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: picker.use(parent.modelData)
                }
            }
            Text {
                anchors.centerIn: parent
                visible: grid.count === 0
                text: picker.category < 0 && picker.query === "" ? qsTr("No emoji used yet") : qsTr("No matches")
                color: Style.textDim
                font.pixelSize: Style.body
            }
        }
    }
}
