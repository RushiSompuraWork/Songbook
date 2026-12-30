import QtQuick

// The one box: type or paste into it. Its fill is the volume, always shown; a
// click types, and held a moment, a drag turns it.
Rectangle {
    id: box
    property alias input: field
    property string placeholder: ""
    property string fontFamily: ""
    property int volume: 0            // 0 to 100
    property int corner: 6
    required property var pal
    property color selectedInk: pal.bg
    signal turned(int volume)
    height: 40
    color: "transparent"
    border.color: field.activeFocus || field.text !== "" ? pal.accent : pal.line
    border.width: 1
    radius: corner
    Rectangle {
        objectName: "volumeFill"
        opacity: area.turning ? 1 : 0.6
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom; margins: 1 }
        width: (parent.width - 2) * box.volume / 100
        radius: parent.radius
        color: box.pal.bg2
    }
    TextInput {
        id: field
        objectName: "searchField"
        anchors { fill: parent; leftMargin: 12; rightMargin: 12 }
        verticalAlignment: TextInput.AlignVCenter
        horizontalAlignment: TextInput.AlignLeft
        clip: true
        color: box.pal.ink
        selectionColor: box.pal.accent
        selectedTextColor: box.selectedInk
        font.family: box.fontFamily
        font.pixelSize: 14
        Text {
            textFormat: Text.PlainText
            anchors.fill: parent
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignLeft
            visible: parent.text === ""
            color: box.pal.dim
            font: parent.font
            elide: Text.ElideRight
            text: box.placeholder
        }
    }
    MouseArea {
        id: area
        objectName: "volumeArea"
        property bool turning: false
        anchors.fill: parent
        preventStealing: true
        cursorShape: turning ? Qt.SizeHorCursor : Qt.IBeamCursor
        pressAndHoldInterval: 600
        onPressAndHold: turning = true
        onPositionChanged: mouse => { if (turning) box.turned(Math.round(Math.max(0, Math.min(1, mouse.x / width)) * 100)) }
        onReleased: mouse => {
            if (!turning && containsMouse) {
                field.forceActiveFocus()
                field.cursorPosition = field.positionAt(mouse.x - field.x)
            }
            turning = false
        }
        onCanceled: turning = false
    }
}
