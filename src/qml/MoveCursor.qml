import QtQuick

// Put inside a MouseArea whose cursor is the four-way move arrows: it swaps
// Qt's own (a coarse bitmap on macOS) for the app's drawn one. No size, no
// input; the cursorShape beside it stays as the fallback.
Item {
    Component.onCompleted: if (parent && typeof trimCursors !== "undefined") trimCursors.apply(parent, "move", false)
}
