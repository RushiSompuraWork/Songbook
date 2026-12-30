import QtQuick

// A plain row of a list: a name, a few words at its end, and one button if it
// has one (`extra`). The one that is on has the accent.
RowFrame {
    id: row
    property string name: ""
    property string meta: ""
    property bool on: false
    property string metaFont: ""
    default property alias extra: end.data
    signal clicked()
    chosen: on
    Text {
        textFormat: Text.PlainText
        anchors { left: parent.left; right: note.left; verticalCenter: parent.verticalCenter; leftMargin: 24; rightMargin: note.text !== "" ? 10 : 2 }
        elide: Text.ElideRight
        text: row.name
        color: row.on ? row.pal.accent : row.pal.ink
        font.pixelSize: 13
    }
    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: row.clicked() }
    Text {
        textFormat: Text.PlainText
        id: note
        anchors { right: end.left; rightMargin: end.width > 0 ? 8 : 0; verticalCenter: parent.verticalCenter }
        text: row.meta
        color: row.pal.dim
        font.family: row.metaFont
        font.pixelSize: 11
    }
    Row {
        id: end
        anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 16 }
    }
}
