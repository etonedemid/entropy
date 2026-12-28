import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

Rectangle {
  id: root
  property color foreground: Commons.Color.foreground
  property real strength: 0.12
  width: parent ? parent.width : implicitWidth
  implicitWidth: 100
  implicitHeight: Hud.px
  height: Hud.px
  color: "transparent"
  Dashes { anchors.fill: parent; keep: 0.8; step: Hud.cw * 2; seed: 5 }
}
