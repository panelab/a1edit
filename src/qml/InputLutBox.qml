import QtQuick
PComboBox {
    id: box
    property string value: ""
    signal picked(string path)
    boxed: true
    readonly property var entries: {
        const list = [{ name: qsTr("None"), path: "" }].concat(library.looks)
        if (value !== "" && !list.some(e => e.path === value)) list.push({ name: value.split("/").pop(), path: value })
        return list.concat([{ name: qsTr("Browse…"), path: "browse" }])
    }
    model: entries.map(e => e.name)
    sections: [1, entries.length - 1]
    currentIndex: Math.max(0, entries.findIndex(e => e.path === value))
    onActivated: (index) => {
        const entry = entries[index]
        if (entry.path === "browse") {
            currentIndex = Qt.binding(() => Math.max(0, entries.findIndex(e => e.path === value)))
            win.chooseFile(false, qsTr("Choose an Input LUT (.cube)"), "", qsTr("Cube LUTs"), ["*.cube", "*.CUBE"], (path) => box.picked(path))
        } else { box.picked(entry.path) }
    }
}
