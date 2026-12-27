import QtQuick
import QtQuick.Shapes

Item {
    id: glyph
    required property string name
    required property color ink
    implicitWidth: 20
    implicitHeight: width
    readonly property var paths: ({
        pulse: "M1 13 L6 13 L10 3 L14 21 L18 10 L20 13 L23 13",
        fan: "M10 12 A2 2 0 1 0 14 12 A2 2 0 1 0 10 12 M10 11 C1 12 1 5 5 4 C10 3 10 7 11 10 M13 10 C12 1 19 1 20 5 C21 10 17 10 14 11 M14 13 C23 12 23 19 19 20 C14 21 14 17 13 14 M11 14 C12 23 5 23 4 19 C3 14 7 14 10 13",
        chip: "M5 5 H19 V19 H5 Z M9 9 H15 V15 H9 Z M9 2 V5 M15 2 V5 M9 19 V22 M15 19 V22 M2 9 H5 M2 15 H5 M19 9 H22 M19 15 H22",
        gpu: "M2 5 H22 V17 H2 Z M6 17 V20 H15 V17 M5 11 A3 3 0 1 0 11 11 A3 3 0 1 0 5 11 M15 9 H19 M15 13 H19",
        ram: "M2 6 H22 V16 H2 Z M5 16 V19 M9 16 V19 M15 16 V19 M19 16 V19 M6 10 V12 M10 10 V12 M14 10 V12 M18 10 V12",
        "switch": "M9 3 H15 V9 H9 Z M3 15 H9 V21 H3 Z M15 15 H21 V21 H15 Z M12 9 V12 M6 15 V12 H18 V15",
        swap: "M3 7 H21 L17 3 M21 17 H3 L7 21",
        drive: "M2 14 L5 5 H19 L22 14 V19 H2 Z M2 14 H22 M6 16.5 H7 M10 16.5 H11",
        rate: "M3 3 V20 H22 M6 14 L11 8 L15 13 L21 6",
        process: "M3 4 H21 V20 H3 Z M7 9 L10 12 L7 15 M13 15 H17",
        keys: "M2 5 H22 V19 H2 Z M6 9 H6.5 M10 9 H10.5 M14 9 H14.5 M18 9 H18.5 M6 12 H6.5 M10 12 H10.5 M14 12 H14.5 M18 12 H18.5 M8 15 H16"
    })
    Shape {
        width: 24
        height: 24
        scale: glyph.width / 24
        transformOrigin: Item.TopLeft
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            fillColor: "transparent"
            strokeColor: glyph.ink
            strokeWidth: glyph.name === "pulse" ? 2 : 1.7
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: glyph.paths[glyph.name] || "" }
        }
    }
}
