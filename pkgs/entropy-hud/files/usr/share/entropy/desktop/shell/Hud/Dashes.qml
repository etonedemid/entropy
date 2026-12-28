import QtQuick
import QtQuick.Shapes
import qs.Commons as Commons

// A broken line: one dash to a letter cell, some of them missing. `keep` is the share that stays.
Item {
  id: root
  property color color: Hud.faint
  property real keep: 0.36
  property int seed: 1
  property int step: Hud.cw
  property int dash: Hud.cw
  property int stroke: Hud.px
  implicitWidth: 100
  implicitHeight: stroke

  readonly property string _path: {
    var d = "", n = Math.floor(width / step)
    for (var i = 0; i < n; i++)
      if (Hud.chance(i, seed) < keep) d += "M" + i * step + " 0h" + dash + "v" + stroke + "h-" + dash + "z"
    return d === "" ? "M0 0z" : d
  }
  Shape {
    anchors.fill: parent
    preferredRendererType: Shape.GeometryRenderer
    ShapePath { strokeWidth: -1; fillColor: root.color; PathSvg { path: root._path } }
  }
}
