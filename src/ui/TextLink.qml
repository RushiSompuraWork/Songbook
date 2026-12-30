import QtQuick

// One thing to do, as plain words that brighten under the pointer.
Text {
    id: link
    property string areaName: ""      // the click area's objectName
    required property var pal
    signal clicked()
    textFormat: Text.PlainText
    color: area.containsMouse ? pal.ink : pal.dim
    font.pixelSize: 13
    MouseArea {
        id: area
        objectName: link.areaName
        anchors.fill: parent
        anchors.margins: -6
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: link.clicked()
    }
}
