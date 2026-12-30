import QtQuick

// A row filled from the left as far as something has gone: read, played, saved.
Rectangle {
    property real share: 0      // 0 to 1
    anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
    width: parent.width * Math.max(0, Math.min(1, share))
}
