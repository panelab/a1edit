import QtQuick
import QtQuick.Templates as T

// macOS's divider: a faint hairline, inset from both sides as far as the
// rows' labels are from the highlight's edge (Style.menuLabelInset).
// On the template itself, sized here as the style's separator was.
T.MenuSeparator {
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: implicitContentHeight + topPadding + bottomPadding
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
