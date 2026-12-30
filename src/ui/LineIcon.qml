import QtQuick
import QtQuick.Shapes

// A line drawing on a 24 grid, for what the icon font lacks.
Item {
    id: li
    property string path: ""
    property color color: "white"
    width: 18
    height: 18
    Shape {
        width: 24
        height: 24
        scale: li.width / 24
        transformOrigin: Item.TopLeft
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: li.color
            strokeWidth: 1.8
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: li.path }
        }
    }
}
