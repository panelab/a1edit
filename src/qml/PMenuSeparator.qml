import QtQuick
import QtQuick.Controls.Basic

// macOS's divider: a faint hairline, inset from both sides as far as the
// rows' labels are from the highlight's edge (PMenuItem.edge).
MenuSeparator {
    topPadding: 5
    bottomPadding: 5
    leftPadding: 10
    rightPadding: 10
    contentItem: Rectangle {
        implicitHeight: 1
        implicitWidth: 0
        color: Style.menuSeparator
    }
}
