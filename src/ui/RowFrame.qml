import QtQuick

// What every list row is: 40 high, lit when chosen or under the pointer, with
// the accent at its edge when chosen. A quiet one (a heading, a hint) is bare.
Rectangle {
    id: frame
    property bool chosen: false
    property bool quiet: false
    readonly property bool hovered: hover.hovered
    required property var pal
    height: 40
    color: !quiet && (chosen || hovered) ? pal.bg1 : "transparent"
    // A handler sees the pointer whatever lies over it.
    HoverHandler { id: hover; enabled: !frame.quiet }
    Rectangle { z: 1; width: 2; height: parent.height; color: frame.chosen && !frame.quiet ? frame.pal.accent : "transparent" }
}
