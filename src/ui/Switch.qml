import QtQuick

// On or off. It only shows which: the row it sits in takes the click.
Rectangle {
    id: knob
    property bool on: false
    required property var pal
    width: 34
    height: 20
    radius: height / 2
    color: on ? pal.accent : pal.bg2
    border.color: pal.line
    Rectangle {
        width: 14
        height: 14
        radius: 7
        y: 3
        x: knob.on ? 17 : 3
        color: knob.on ? knob.pal.bg : knob.pal.dim
        Behavior on x { NumberAnimation { duration: 120 } }
    }
}
