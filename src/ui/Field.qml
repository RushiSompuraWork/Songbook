import QtQuick

// One line to type in: 40 high, its edge lit while typing.
Rectangle {
    id: field
    property alias input: entry
    property string inputName: ""     // the input's objectName
    property string placeholder: ""
    property bool takesDown: false    // ↓ goes on to what lies below (down())
    property int corner: 6
    property color selectedInk: pal.bg
    required property var pal
    signal down()
    signal keyed(var event)
    signal accepted()
    implicitHeight: 40
    height: implicitHeight
    radius: corner
    color: "transparent"
    border.color: entry.activeFocus ? pal.accent : pal.line
    TextInput {
        id: entry
        objectName: field.inputName
        anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
        verticalAlignment: TextInput.AlignVCenter
        horizontalAlignment: TextInput.AlignLeft
        clip: true
        color: field.pal.ink
        selectionColor: field.pal.accent
        selectedTextColor: field.selectedInk
        font.pixelSize: 14
        onAccepted: field.accepted()
        Keys.onPressed: event => {
            if (field.takesDown && event.key === Qt.Key_Down) {
                field.down()
                event.accepted = true
            } else {
                field.keyed(event)
            }
        }
        Text {
            textFormat: Text.PlainText
            anchors.fill: parent
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignLeft
            elide: Text.ElideRight
            visible: parent.text === ""
            text: field.placeholder
            color: field.pal.dim
            font: parent.font
        }
    }
}
