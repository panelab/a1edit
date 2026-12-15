import QtQuick
import QtQuick.Controls.Basic
MenuSeparator {
    topPadding: 5; bottomPadding: 5; leftPadding: Style.menuLabelInset; rightPadding: Style.menuLabelInset
    contentItem: Rectangle {
        implicitHeight: 1; implicitWidth: 0; color: Style.menuSeparator
    }
}
