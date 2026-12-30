import QtQuick

// A button with words: a choice among a few, or one thing to do. The chosen
// one is filled: with the accent, or quietly, as a tab is.
Rectangle {
    id: button
    property string text: ""
    property bool chosen: false
    property bool quiet: false        // a tab: grey when chosen, faint when not
    property bool framed: false       // on its own, with a line round it
    property int corner: 6
    required property var pal
    signal clicked()
    width: words.implicitWidth + 20
    height: 36
    radius: corner
    color: chosen ? (quiet ? pal.bg2 : pal.accent) : framed ? (area.containsMouse ? pal.bg2 : "transparent") : quiet ? "transparent" : pal.bg2
    border.color: pal.line
    border.width: framed ? 1 : 0
    Text {
        textFormat: Text.PlainText
        id: words
        anchors.centerIn: parent
        text: button.text
        font.pixelSize: 13
        color: button.chosen ? (button.quiet ? button.pal.ink : button.pal.bg) : button.quiet ? button.pal.dim : button.pal.ink
    }
    MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: button.clicked() }
}
