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
            ["😀", "grinning smile happy"], ["😃", "smiley happy"], ["😄", "smile happy laugh"], ["😁", "grin beaming"],
            ["😆", "laughing"], ["😅", "sweat smile"], ["🤣", "rofl rolling laughing"], ["😂", "joy tears laughing"],
            ["🙂", "slight smile"], ["😉", "wink"], ["😊", "blush smile"], ["😇", "innocent halo angel"],
            ["🥰", "love hearts smiling"], ["😍", "heart eyes love"], ["🤩", "star struck"], ["😘", "kiss blow"],
            ["😋", "yum tongue"], ["😛", "tongue"], ["😜", "wink tongue crazy"], ["🤪", "zany crazy"],
            ["🤔", "thinking hmm"], ["🤨", "raised eyebrow"], ["😐", "neutral"], ["😑", "expressionless"],
            ["😶", "no mouth silent"], ["🙄", "eye roll"], ["😏", "smirk"], ["😬", "grimace"],
            ["😌", "relieved"], ["😔", "pensive sad"], ["😴", "sleeping zzz"], ["🤯", "mind blown exploding"],
            ["🥳", "party celebrate"], ["😎", "cool sunglasses"], ["🤓", "nerd glasses"], ["😕", "confused"],
            ["😮", "open mouth wow surprised"], ["😲", "astonished shocked"], ["😳", "flushed embarrassed"], ["🥺", "pleading"],
            ["😢", "cry sad tear"], ["😭", "sob crying"], ["😱", "scream fear"], ["😤", "triumph huff"],
            ["😡", "angry rage mad"], ["🤬", "cursing swearing"], ["😈", "devil smiling"], ["💀", "skull dead"],
            ["💩", "poop"], ["🤡", "clown"], ["👻", "ghost"], ["👽", "alien"], ["🤖", "robot"] ] },
        { name: qsTr("People"), icon: "👍", items: [
            ["👍", "thumbs up like yes"], ["👎", "thumbs down dislike no"], ["👌", "ok"], ["✌️", "victory peace"],
            ["🤞", "fingers crossed luck"], ["🤟", "love you"], ["🤘", "rock horns"], ["👏", "clap applause"],
            ["🙌", "raised hands hooray"], ["👐", "open hands"], ["🙏", "pray please thanks"], ["🤝", "handshake deal"],
            ["👋", "wave hello bye"], ["✋", "raised hand stop"], ["👉", "point right"], ["👈", "point left"],
            ["👆", "point up"], ["👇", "point down"], ["☝️", "index up"], ["✊", "fist"],
            ["👊", "punch fist bump"], ["💪", "muscle strong flex"], ["🫶", "heart hands"], ["✍️", "writing"],
            ["👀", "eyes look"], ["👁️", "eye"], ["🧠", "brain"], ["👶", "baby"],
            ["🧒", "child"], ["👩", "woman"], ["👨", "man"], ["🧑", "person"],
            ["👵", "old woman"], ["👴", "old man"], ["🧑‍💻", "technologist laptop coder"], ["🧑‍🎤", "singer"],
            ["🧑‍🍳", "cook chef"], ["🧑‍🎨", "artist"], ["🕺", "dancing man"], ["💃", "dancing woman"],
            ["🏃", "running"], ["🚶", "walking"], ["🙋", "raising hand"], ["🤷", "shrug"],
            ["🤦", "facepalm"], ["🙇", "bow"] ] },
        { name: qsTr("Nature"), icon: "🐶", items: [
            ["🐶", "dog puppy"], ["🐱", "cat kitten"], ["🐭", "mouse"], ["🐰", "rabbit bunny"],
            ["🦊", "fox"], ["🐻", "bear"], ["🐼", "panda"], ["🐨", "koala"],
            ["🐯", "tiger"], ["🦁", "lion"], ["🐮", "cow"], ["🐷", "pig"],
            ["🐸", "frog"], ["🐵", "monkey"], ["🐔", "chicken"], ["🐧", "penguin"],
            ["🐦", "bird"], ["🦄", "unicorn"], ["🐝", "bee"], ["🦋", "butterfly"],
            ["🐢", "turtle"], ["🐍", "snake"], ["🐙", "octopus"], ["🐬", "dolphin"],
            ["🐳", "whale"], ["🦈", "shark"], ["🌵", "cactus"], ["🌲", "tree evergreen"],
            ["🌴", "palm tree"], ["🍀", "clover luck"], ["🍁", "maple leaf autumn"], ["🌸", "blossom flower"],
            ["🌹", "rose flower"], ["🌻", "sunflower"], ["🌞", "sun face"], ["🌙", "moon crescent"],
            ["⭐", "star"], ["🌟", "glowing star"], ["✨", "sparkles"], ["⚡", "lightning zap"],
            ["🔥", "fire hot lit"], ["🌈", "rainbow"], ["☀️", "sun sunny"], ["⛅", "cloud sun"],
            ["🌧️", "rain"], ["❄️", "snowflake cold"], ["⛄", "snowman"], ["🌊", "wave ocean"] ] },
        { name: qsTr("Food"), icon: "🍕", items: [
            ["🍎", "apple"], ["🍌", "banana"], ["🍉", "watermelon"], ["🍇", "grapes"],
            ["🍓", "strawberry"], ["🍒", "cherries"], ["🍑", "peach"], ["🥑", "avocado"],
            ["🍅", "tomato"], ["🌶️", "pepper hot"], ["🌽", "corn"], ["🥕", "carrot"],
            ["🍞", "bread"], ["🧀", "cheese"], ["🍳", "egg cooking"], ["🥓", "bacon"],
            ["🍔", "burger hamburger"], ["🍟", "fries"], ["🍕", "pizza"], ["🌭", "hot dog"],
            ["🌮", "taco"], ["🍣", "sushi"], ["🍜", "noodles ramen"], ["🍿", "popcorn movie"],
            ["🍩", "donut doughnut"], ["🍪", "cookie"], ["🎂", "birthday cake"], ["🍰", "cake"],
            ["🍫", "chocolate"], ["🍦", "ice cream"], ["☕", "coffee hot"], ["🍵", "tea"],
            ["🍺", "beer"], ["🍻", "cheers beers"], ["🍷", "wine"], ["🥂", "champagne toast cheers"] ] },
        { name: qsTr("Activities"), icon: "⚽", items: [
            ["⚽", "soccer football"], ["🏀", "basketball"], ["🏈", "american football"], ["⚾", "baseball"],
            ["🎾", "tennis"], ["🏐", "volleyball"], ["🏓", "ping pong"], ["⛳", "golf"],
            ["🏆", "trophy win"], ["🥇", "gold medal first"], ["🥈", "silver medal second"], ["🥉", "bronze medal third"],
            ["🎮", "video game controller"], ["🎲", "dice game"], ["🎯", "target bullseye"], ["🎳", "bowling"],
            ["🎨", "art palette paint"], ["🎬", "clapper film movie"], ["🎤", "microphone sing"], ["🎧", "headphones music"],
            ["🎸", "guitar"], ["🎹", "piano keys"], ["🥁", "drum"], ["🎻", "violin"],
            ["🎉", "party popper tada celebrate"], ["🎊", "confetti"], ["🎈", "balloon"], ["🎁", "gift present"],
            ["🎄", "christmas tree"], ["🎃", "pumpkin halloween"], ["🎆", "fireworks"], ["🎟️", "ticket"] ] },
        { name: qsTr("Travel"), icon: "✈️", items: [
            ["🚗", "car"], ["🚕", "taxi"], ["🚌", "bus"], ["🚑", "ambulance"],
            ["🚓", "police car"], ["🚒", "fire engine"], ["🚲", "bicycle bike"], ["🏍️", "motorcycle"],
            ["🚀", "rocket launch"], ["✈️", "airplane plane flight"], ["🚁", "helicopter"], ["⛵", "sailboat"],
            ["🚢", "ship"], ["🚂", "train locomotive"], ["🚦", "traffic light"], ["⛽", "fuel gas"],
            ["🏠", "house home"], ["🏢", "office building"], ["🏰", "castle"], ["🗽", "statue liberty"],
            ["🗼", "tower"], ["⛰️", "mountain"], ["🏖️", "beach"], ["🏝️", "island"],
            ["🌍", "globe earth world"], ["🗺️", "map world"], ["📍", "pin location"], ["🧭", "compass"] ] },
        { name: qsTr("Objects"), icon: "💡", items: [
            ["📱", "phone mobile"], ["💻", "laptop computer"], ["🖥️", "desktop computer"], ["⌨️", "keyboard"],
            ["📷", "camera photo"], ["🎥", "movie camera video"], ["📺", "television tv"], ["📻", "radio"],
            ["🔋", "battery"], ["🔌", "plug"], ["💡", "bulb idea light"], ["🔦", "flashlight"],
            ["📚", "books"], ["📖", "book open"], ["✏️", "pencil"], ["📝", "memo note"],
            ["📌", "pushpin"], ["📎", "paperclip"], ["✂️", "scissors cut"], ["🔒", "lock locked"],
            ["🔑", "key"], ["🔨", "hammer"], ["🛠️", "tools"], ["⚙️", "gear settings"],
            ["💰", "money bag"], ["💵", "dollar cash"], ["💳", "credit card"], ["💎", "gem diamond"],
            ["📦", "package box"], ["📅", "calendar date"], ["⏰", "alarm clock"], ["⌛", "hourglass time"],
            ["🔔", "bell notification"], ["📣", "megaphone announce"], ["📢", "loudspeaker"], ["🔍", "search magnifier"] ] },
        { name: qsTr("Symbols"), icon: "❤️", items: [
            ["❤️", "red heart love"], ["🧡", "orange heart"], ["💛", "yellow heart"], ["💚", "green heart"],
            ["💙", "blue heart"], ["💜", "purple heart"], ["🖤", "black heart"], ["🤍", "white heart"],
            ["💔", "broken heart"], ["💕", "two hearts"], ["💖", "sparkling heart"], ["💯", "hundred 100 perfect"],
            ["✅", "check mark done yes"], ["❌", "cross mark no wrong"], ["⭕", "circle"], ["❗", "exclamation"],
            ["❓", "question"], ["⚠️", "warning caution"], ["🚫", "prohibited no"], ["⛔", "no entry"],
            ["➡️", "arrow right"], ["⬅️", "arrow left"], ["⬆️", "arrow up"], ["⬇️", "arrow down"],
            ["🔄", "repeat refresh"], ["▶️", "play"], ["⏸️", "pause"], ["⏹️", "stop"],
            ["🔴", "red circle record"], ["🟢", "green circle"], ["🔵", "blue circle"], ["🟡", "yellow circle"],
            ["🆕", "new"], ["🆗", "ok button"], ["🔝", "top"], ["™️", "trademark"],
            ["©️", "copyright"], ["®️", "registered"], ["💬", "speech bubble chat"], ["💤", "zzz sleep"] ] }
    ]
    // What the grid shows: search matches over every category, or the
    // category picked (Recent is -1).
    readonly property var shown: {
        const q = query.trim().toLowerCase()
        if (q !== "") {
            const out = []
            for (const c of categories)
                for (const e of c.items)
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
