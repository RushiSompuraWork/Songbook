import QtQuick
import QtQuick.Controls

// The first look round: the window dimmed but for one part at a time, and a
// few words about it. Shown once on a new computer, and from Settings.
Popup {
    id: tour
    objectName: "tour"
    required property var pal
    property int corner: 8
    property color accent: "orange"
    property color accentInk: "black"
    // {items: what is lit (none: nothing), title, text}
    property var steps: []
    property var programs: []
    property int step: 0
    signal guideWanted()    // said once the tour is gone
    property bool toGuide: false
    function openGuide() { toGuide = true; close() }
    onClosed: if (toGuide) { toGuide = false; Qt.callLater(guideWanted) }

    readonly property var now: steps[step] || ({ items: [], title: "", text: "" })
    readonly property bool last: step >= steps.length - 1
    // Where the lit part is, in the window.
    property rect lit: Qt.rect(0, 0, 0, 0)
    function place() {
        let l = 1e9, t = 1e9, r = 0, b = 0
        for (const item of now.items || []) {
            if (!item || !item.visible || item.width <= 0 || item.height <= 0)
                continue
            const p = item.mapToItem(parent, 0, 0)
            l = Math.min(l, p.x); t = Math.min(t, p.y)
            r = Math.max(r, p.x + item.width); b = Math.max(b, p.y + item.height)
        }
        if (r <= l) {
            lit = Qt.rect(0, 0, 0, 0)
            return
        }
        l = Math.max(2, l - 4); t = Math.max(2, t - 4)
        lit = Qt.rect(l, t, Math.min(width - 2, r + 4) - l, Math.min(height - 2, b + 4) - t)
    }
    function next() { if (last) close(); else ++step }
    function back() { if (step > 0) --step }

    onNowChanged: Qt.callLater(place)
    onWidthChanged: Qt.callLater(place)
    onHeightChanged: Qt.callLater(place)
    onAboutToShow: step = 0
    onOpened: { place(); body.forceActiveFocus() }

    x: 0; y: 0
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    padding: 0
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    background: Item {}
    Overlay.modal: Item {}

    component Dim: Rectangle { color: tour.pal.bg; opacity: 0.82 }
    component Choice: Text {
        signal picked()
        textFormat: Text.PlainText
        font.pixelSize: 13
        color: tour.pal.dim
        MouseArea { anchors.fill: parent; anchors.margins: -8; cursorShape: Qt.PointingHandCursor; onClicked: parent.picked() }
    }

    contentItem: Item {
        id: body
        focus: true
        Keys.onPressed: event => {
            const k = event.key
            if (k === Qt.Key_Right || k === Qt.Key_Return || k === Qt.Key_Enter || k === Qt.Key_Space) tour.next()
            else if (k === Qt.Key_Left || k === Qt.Key_Backspace) tour.back()
            else if (k === Qt.Key_O && tour.last) tour.openGuide()
            else return
            event.accepted = true
        }
        MouseArea { anchors.fill: parent }    // nothing under it is pressed
        // Four sides of the lit part.
        Dim { width: parent.width; height: tour.lit.width > 0 ? tour.lit.y : parent.height }
        Dim { visible: tour.lit.width > 0; y: tour.lit.y + tour.lit.height; width: parent.width; height: parent.height - y }
        Dim { visible: tour.lit.width > 0; y: tour.lit.y; width: tour.lit.x; height: tour.lit.height }
        Dim { visible: tour.lit.width > 0; x: tour.lit.x + tour.lit.width; y: tour.lit.y; width: parent.width - x; height: tour.lit.height }
        Rectangle {
            visible: tour.lit.width > 0
            x: tour.lit.x; y: tour.lit.y; width: tour.lit.width; height: tour.lit.height
            color: "transparent"
            border.color: tour.accent
            border.width: 2
            radius: Math.min(6, tour.corner)
        }
        Rectangle {
            id: card
            width: Math.min(360, parent.width - 24)
            height: inner.implicitHeight + 32
            radius: tour.corner
            color: tour.pal.bg1
            border.color: tour.pal.line
            // Under the lit part, else over it, else low in the window.
            readonly property real under: tour.lit.y + tour.lit.height + 12
            readonly property real over: tour.lit.y - height - 12
            x: tour.lit.width > 0 ? Math.max(12, Math.min(parent.width - width - 12, tour.lit.x + (tour.lit.width - width) / 2))
                                  : (parent.width - width) / 2
            y: tour.lit.width <= 0 ? (parent.height - height) / 2
               : under + height <= parent.height - 12 ? under
               : over >= 12 ? over : parent.height - height - 12
            Column {
                id: inner
                x: 16; y: 16
                width: parent.width - 32
                spacing: 8
                Text { textFormat: Text.PlainText; text: qsTr("%1 of %2").arg(tour.step + 1).arg(tour.steps.length); color: tour.pal.dim; font.pixelSize: 11 }
                Text { textFormat: Text.PlainText; width: parent.width; wrapMode: Text.Wrap; text: tour.now.title; color: tour.pal.ink; font.pixelSize: 14; font.weight: Font.Medium }
                Text { textFormat: Text.PlainText; width: parent.width; wrapMode: Text.Wrap; text: tour.now.text; color: tour.pal.ink; font.pixelSize: 12 }
                // The programs it uses, on the last step.
                Text { textFormat: Text.PlainText; visible: tour.last && tour.programs.length > 0; text: qsTr("Programs it uses"); color: tour.pal.dim; font.pixelSize: 11; topPadding: 4 }
                Repeater {
                    model: tour.last ? tour.programs : []
                    delegate: Text {
                        textFormat: Text.PlainText
                        required property var modelData
                        width: inner.width
                        wrapMode: Text.Wrap
                        text: (modelData.found ? "✓ " : "✗ ") + modelData.name + " · " + modelData.what
                              + (modelData.found ? "" : " · " + qsTr("not installed"))
                        color: modelData.found ? tour.pal.dim : tour.pal.dead
                        font.pixelSize: 11
                    }
                }
                Item {
                    width: parent.width
                    height: 30
                    Choice { anchors { left: parent.left; bottom: parent.bottom } visible: !tour.last; text: qsTr("Skip"); onPicked: tour.close() }
                    Choice { anchors { left: parent.left; bottom: parent.bottom } visible: tour.last; text: qsTr("Open the guide (O)"); color: tour.accent
                             onPicked: tour.openGuide() }
                    Row {
                        anchors { right: parent.right; bottom: parent.bottom }
                        spacing: 20
                        Choice { visible: tour.step > 0; text: qsTr("Back"); onPicked: tour.back() }
                        Choice { objectName: "tourNext"; text: tour.last ? qsTr("Got it") : qsTr("Next"); color: tour.accent; onPicked: tour.next() }
                    }
                }
            }
        }
    }
}
