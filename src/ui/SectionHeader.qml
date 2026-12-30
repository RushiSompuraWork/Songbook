import QtQuick

// A section's name, then a line to the edge. Put it in a row 30 high.
Item {
    id: header
    property string text: ""
    required property var pal
    Text {
        textFormat: Text.PlainText
        id: name
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: 24; bottomMargin: 6 }
        text: header.text
        color: header.pal.dim
        font.pixelSize: 11
        font.weight: Font.Medium
    }
    Rectangle {
        anchors { left: name.right; right: parent.right; verticalCenter: name.verticalCenter; leftMargin: 10; rightMargin: 24 }
        height: 1
        color: header.pal.line
    }
}
