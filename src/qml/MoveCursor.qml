import QtQuick
Item { Component.onCompleted: if (parent && typeof trimCursors !== "undefined") trimCursors.apply(parent, "move", false) }
