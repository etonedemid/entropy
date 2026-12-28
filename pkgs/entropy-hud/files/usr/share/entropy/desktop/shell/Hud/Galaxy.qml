import QtQuick
import qs.Commons as Commons

// The mark, a small galaxy, in the shell's colors. `turning` turns its arms; `ink` draws it in one color, for colored boxes.
Item {
  id: root
  property bool turning: false
  property int beat: 90                    // milliseconds a step; sixteen steps are half a turn, after which it looks the same
  property color ink: "transparent"
  property int step: 0
  implicitWidth: 28
  implicitHeight: 28
  Image { id: strip; source: "file:///usr/share/entropy/logo/galaxy-28x16.png"; smooth: false; visible: false }
  ShaderEffect {
    width: 28
    height: 28
    visible: strip.status === Image.Ready
    property var source: strip
    property real turn: root.step
    property real frames: 16
    property real flat_: root.ink.a > 0 ? 1 : 0
    property color c1: Commons.Util.mix(Hud.faint, Hud.box, 0.5)
    property color c2: Hud.faint
    property color c3: Commons.Util.mix(Hud.hot, Hud.box, 0.35)
    property color c4: root.ink.a > 0 ? root.ink : Hud.hot
    property color c5: Hud.text
    property color c6: Hud.pale
    fragmentShader: Qt.resolvedUrl("shaders/galaxy.frag.qsb")
  }
  Timer { interval: root.beat; repeat: true; running: root.turning && root.visible && !Hud.still; onTriggered: root.step = (root.step + 1) % 16 }
}
