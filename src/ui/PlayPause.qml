import QtQuick
import QtQuick.Shapes

// Play or pause, drawn: the icon font's signs sit off the middle of a round
// button. The triangle stands a little right of its box's middle, where the
// eye takes it to be centred.
Item {
    id: sign
    property bool pause: false
    property color color: "white"
    property real size: 16
    width: size
    height: size
    Shape {
        visible: !sign.pause
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: sign.color
            strokeWidth: sign.size / 9    // rounds the corners
            joinStyle: ShapePath.RoundJoin
            fillColor: sign.color
            startX: sign.size * 0.24; startY: sign.size * 0.1
            PathLine { x: sign.size * 0.94; y: sign.size * 0.5 }
            PathLine { x: sign.size * 0.24; y: sign.size * 0.9 }
            PathLine { x: sign.size * 0.24; y: sign.size * 0.1 }
        }
    }
    Repeater {
        model: sign.pause ? 2 : 0
        Rectangle {
            required property int index
            x: sign.size * (index === 0 ? 0.16 : 0.59)
            y: sign.size * 0.06
            width: sign.size * 0.25
            height: sign.size * 0.88
            radius: 1.5
            color: sign.color
        }
    }
}
