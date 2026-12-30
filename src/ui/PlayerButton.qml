import QtQuick
import QtQuick.Controls

// A button under the player: a sign, a label or both; the big one plays.
Rectangle {
    required property var pal
    property string iconFont: ""
    id: cb
    property int glyph: 0
    property string label: ""
    property string tip: ""
    property bool lit: false
    property bool big: false
    property bool small: false
    property bool busy: false      // a turning sign in the glyph's place
    property bool stacked: false   // the label under the glyph, in the same width
    signal clicked()
    readonly property bool drawn: !busy && (glyph === 0xf04b || glyph === 0xf04c)    // play, pause
    width: big ? 48 : stacked ? 36 : (label !== "" ? cbRow.implicitWidth + 20 : (small ? 36 : 40))
    height: big ? 48 : (small ? 36 : 40)
    radius: height / 2
    color: big ? pal.bg2 : cbArea.containsMouse ? pal.bg1 : "transparent"
    Behavior on color { ColorAnimation { duration: 120 } }
    Grid {
        id: cbRow
        anchors.centerIn: parent
        columns: cb.stacked ? 1 : 2
        columnSpacing: cb.label !== "" && (cb.glyph !== 0 || cb.busy) ? 5 : 0    // else a sign alone sits left
        horizontalItemAlignment: Grid.AlignHCenter
        verticalItemAlignment: Grid.AlignVCenter
        PlayPause {
            visible: cb.drawn
            pause: cb.glyph === 0xf04c
            size: cb.big ? 17 : 14
            color: cbGlyph.color
        }
        Text {
            textFormat: Text.PlainText
            id: cbGlyph
            visible: !cb.drawn && (cb.glyph !== 0 || cb.busy)
            text: String.fromCharCode(cb.busy ? 0xf021 : cb.glyph)
            RotationAnimation on rotation {
                running: cb.busy; loops: Animation.Infinite; from: 0; to: 360; duration: 1100
                onRunningChanged: if (!running) cbGlyph.rotation = 0
            }
            font.family: iconFont
            font.pixelSize: cb.big ? 18 : cb.stacked && cb.label !== "" ? 13 : 16
            color: cb.lit || cb.busy ? pal.accent : cb.big || cbArea.containsMouse ? pal.ink : pal.soft
        }
        Text {
            textFormat: Text.PlainText
            visible: cb.label !== ""
            text: cb.label
            font.family: iconFont
            font.pixelSize: cb.stacked && cb.glyph !== 0 ? 9 : 11
            color: cb.lit ? pal.accent : pal.soft
        }
    }
    MouseArea {
        id: cbArea
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: cb.clicked()
    }
    ToolTip.visible: cbArea.containsMouse && cb.tip !== ""
    ToolTip.delay: 450
    ToolTip.text: cb.tip
}
