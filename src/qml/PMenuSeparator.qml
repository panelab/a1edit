import QtQuick
import QtQuick.Controls.Basic

// macOS's divider: a faint hairline, inset from both sides as far as the
// rows' labels are from the highlight's edge (Style.menuLabelInset).
MenuSeparator {
    topPadding: 5
    bottomPadding: 5
    leftPadding: Style.menuLabelInset
    rightPadding: Style.menuLabelInset
    contentItem: Rectangle {
        implicitHeight: 1
        implicitWidth: 0
        color: Style.menuSeparator
    }
}
