import QtQuick

// − value +. The value can be typed where `editable`.
Row {
    id: stepper
    property string value: ""
    property bool editable: false
    property string inputName: ""     // the value's objectName
    property int valueWidth: 48
    property int corner: 5
    required property var pal
    signal less()
    signal more()
    signal typed(string text)
    signal done()                     // typing is over: give the keys back
    spacing: 8

    component Step: Rectangle {
        id: step
        property string sign: ""
        signal clicked()
        width: 28
        height: 28
        radius: stepper.corner
        color: stepArea.containsMouse ? stepper.pal.line : stepper.pal.bg2
        Text { textFormat: Text.PlainText; anchors.centerIn: parent; text: step.sign; color: stepper.pal.ink; font.pixelSize: 16 }
        MouseArea { id: stepArea; anchors.fill: parent; anchors.margins: -4; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: step.clicked() }
    }

    Step { sign: "−"; onClicked: stepper.less() }
    TextInput {
        objectName: stepper.inputName
        width: stepper.valueWidth
        anchors.verticalCenter: parent.verticalCenter
        horizontalAlignment: TextInput.AlignHCenter
        readOnly: !stepper.editable
        activeFocusOnPress: stepper.editable
        text: stepper.value
        color: stepper.pal.ink
        font.pixelSize: 13
        selectByMouse: stepper.editable
        onEditingFinished: if (stepper.editable) stepper.typed(text)
        Keys.onEscapePressed: stepper.done()
        onAccepted: stepper.done()
    }
    Step { sign: "+"; onClicked: stepper.more() }
}
