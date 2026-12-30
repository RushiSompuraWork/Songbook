import QtQuick
import QtQuick.Controls

// A small button on a row, saying what it does under the pointer.
Rectangle {
    required property var pal
    property string iconFont: ""
    property int corner: 5
    id: rb
    property int glyph: 0
    property string tip: ""
    property bool lit: false
    property int size: 13
    signal clicked()
    width: 28
    height: 26
    radius: corner
    color: rbArea.containsMouse ? pal.bg2 : "transparent"
    Behavior on color { ColorAnimation { duration: 120 } }
    Text {
        textFormat: Text.PlainText
        anchors.centerIn: parent
        text: String.fromCharCode(rb.glyph)
        font.family: iconFont
        font.pixelSize: rb.size
        color: rb.lit || rbArea.containsMouse ? pal.accent : pal.soft
    }
    MouseArea {
        id: rbArea
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: rb.clicked()
    }
    ToolTip.visible: rbArea.containsMouse && rb.tip !== ""
    ToolTip.delay: 450
    ToolTip.text: rb.tip
}
