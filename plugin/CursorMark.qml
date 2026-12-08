import QtQuick

// The cursor as the Console skin marks it (Skin.qml `cursorMark`; board 74
// `.pop.console .row.cur::before, ::after`): two accent brackets, at the top left and the
// bottom right, a little outside the row. Fills its parent; drawn only while `shown`.
Item {
  id: root

  property bool shown: false
  property color color: "white"
  property real arm: 8
  property real thickness: 2

  anchors.fill: parent
  anchors.margins: -thickness
  visible: shown
  z: 10

  Rectangle { x: 0; y: 0; width: root.arm; height: root.thickness; color: root.color }
  Rectangle { x: 0; y: 0; width: root.thickness; height: root.arm; color: root.color }
  Rectangle { x: root.width - root.arm; y: root.height - root.thickness; width: root.arm; height: root.thickness; color: root.color }
  Rectangle { x: root.width - root.thickness; y: root.height - root.arm; width: root.thickness; height: root.arm; color: root.color }
}
