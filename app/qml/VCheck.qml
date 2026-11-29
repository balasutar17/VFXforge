import QtQuick

// A tick box with a label.
Item {
    id: root

    property bool checked: false
    property string text: ""
    signal toggled(bool nowChecked)

    implicitHeight: theme.touch ? 32 : 22
    implicitWidth: box.width + (label.text.length > 0 ? label.implicitWidth + 8 : 0)

    Rectangle {
        id: box
        anchors.verticalCenter: parent.verticalCenter
        width: theme.touch ? 22 : 16
        height: width
        radius: theme.touch ? 5 : 3
        color: root.checked ? theme.accent : theme.field
        border.width: 1
        border.color: root.checked ? theme.accent : theme.faint

        Rectangle {
            anchors.centerIn: parent
            visible: root.checked
            width: box.width / 2
            height: width
            radius: 2
            color: theme.accentText
        }
    }

    Text {
        id: label
        anchors.left: box.right
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        text: root.text
        color: theme.text
        font.pixelSize: theme.fontSize
    }

    MouseArea {
        anchors.fill: parent
        anchors.margins: -theme.hitSlop
        onClicked: root.toggled(!root.checked)
    }
}
