import QtQuick
import QtQuick.Controls

// The row of pages along the bottom. It takes a list and draws it:
// {id, name, go, glyph, path, tip}; glyph is in the icon font, else path is
// a line drawing. Names show on every button, or on none.
Item {
    id: bar
    property var items: []
    property string current: ""
    required property var pal
    property string iconFont: ""
    property int corner: 6
    signal chosen(string go)
    height: 60
    Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: bar.pal.line }
    // The longest name decides.
    FontMetrics { id: metrics; font.pixelSize: 13 }
    readonly property real cell: (row.width - row.spacing * (items.length - 1)) / items.length
    readonly property bool named: items.every(k => metrics.advanceWidth(k.name) + 40 <= cell)
    Row {
        id: row
        anchors { fill: parent; margins: 8; topMargin: 9 }
        spacing: 6
        Repeater {
            model: bar.items
            delegate: Rectangle {
                id: tab
                required property var modelData
                readonly property bool on: bar.current === modelData.id
                readonly property color ink: on ? bar.pal.ink : bar.pal.soft
                objectName: "tab-" + modelData.id
                width: bar.cell
                height: row.height
                radius: bar.corner
                color: on ? bar.pal.bg2 : area.containsMouse ? bar.pal.bg1 : "transparent"
                Row {
                    anchors.centerIn: parent
                    spacing: 7
                    LineIcon {
                        visible: !tab.modelData.glyph
                        anchors.verticalCenter: parent.verticalCenter
                        color: tab.ink
                        path: tab.modelData.path || ""
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: !!tab.modelData.glyph
                        anchors.verticalCenter: parent.verticalCenter
                        text: String.fromCharCode(tab.modelData.glyph || 0)
                        font.family: bar.iconFont
                        font.pixelSize: 16
                        color: tab.ink
                    }
                    Text {
                        textFormat: Text.PlainText
                        objectName: "tabName-" + tab.modelData.id
                        visible: bar.named
                        anchors.verticalCenter: parent.verticalCenter
                        text: tab.modelData.name
                        font.pixelSize: 13
                        color: tab.ink
                    }
                }
                MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: bar.chosen(tab.modelData.go) }
                ToolTip.visible: area.containsMouse
                ToolTip.delay: 450
                ToolTip.text: tab.modelData.tip
            }
        }
    }
}
