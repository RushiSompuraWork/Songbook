import QtQuick

// What lies behind a panel: the window's own background, nearly solid. One
// for every panel, so none turns the window light.
Rectangle {
    required property color tint
    color: Qt.rgba(tint.r, tint.g, tint.b, 0.85)
}
