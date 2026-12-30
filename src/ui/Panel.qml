import QtQuick
import QtQuick.Controls

// A box over the window: one veil behind it, one look, in the middle.
Popup {
    id: panel
    required property var pal
    property int corner: 8
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    padding: 20
    background: Rectangle { color: panel.pal.bg1; radius: panel.corner; border.color: panel.pal.line; border.width: 1 }
    Overlay.modal: Veil { tint: panel.pal.bg }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 140; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: 100 } }
}
