import QtQuick
import QtQuick.Shapes

// A block's ground and outline with the skin's clipped corner at the top right (Skin.qml
// `cutKey`, `cutPanel`; board 74 `.pop.console .band`, `.seg`): a plain rectangle when
// `cut` is 0, rounded by `radius`. Sits behind the block's own content.
Item {
  id: root

  property int cut: 0
  property real radius: 0
  property color fill: "transparent"
  property color stroke: "transparent"
  property real strokeWidth: 0

  Rectangle {
    visible: root.cut <= 0
    anchors.fill: parent
    radius: root.radius
    color: root.fill
    border.width: root.strokeWidth
    border.color: root.stroke
  }

  Shape {
    visible: root.cut > 0
    anchors.fill: parent
    preferredRendererType: Shape.CurveRenderer

    ShapePath {
      id: path
      readonly property real h: root.strokeWidth / 2
      readonly property real c: Math.min(root.cut, root.width / 2, root.height / 2)
      fillColor: root.fill
      strokeColor: root.strokeWidth > 0 ? root.stroke : "transparent"
      strokeWidth: root.strokeWidth
      joinStyle: ShapePath.MiterJoin
      startX: h; startY: h
      PathLine { x: root.width - path.c; y: path.h }
      PathLine { x: root.width - path.h; y: path.c }
      PathLine { x: root.width - path.h; y: root.height - path.h }
      PathLine { x: path.h; y: root.height - path.h }
      PathLine { x: path.h; y: path.h }
    }
  }
}
