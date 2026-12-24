import QtQuick

// songbook-shell's colour tokens, taken from the Omarchy theme as its
// engine/omarchy.py takes them; a theme without one gets a mix of its own
// background and text instead.
QtObject {
    readonly property var c: theme.colors
    readonly property color bg: theme.background
    readonly property color ink: theme.foreground
    readonly property color accent: theme.accent

    function mix(a, b, t) {
        return Qt.rgba(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1)
    }

    readonly property color bg1: c.lighter_background || c.dark_background || mix(bg, ink, 0.06)
    readonly property color bg2: c.selection || c.muted || mix(bg, ink, 0.12)
    readonly property color line: c.muted || mix(bg, ink, 0.18)
    readonly property color soft: c.light_foreground || c.bright_foreground || mix(ink, bg, 0.15)
    readonly property color dim: c.dark_foreground || mix(ink, bg, 0.45)
    readonly property color dead: c.red || "#fb4934"
    readonly property color aqua: c.green || "#8ec07c"
}
