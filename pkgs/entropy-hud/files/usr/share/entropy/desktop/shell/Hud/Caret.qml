import QtQuick
import qs.Commons as Commons

// The blinking caret, in the HUD's own rhythm.
Rectangle {
  id: root
  property bool blinking: visible
  property bool on: true
  width: Hud.px
  height: Hud.ch
  color: Hud.pale
  opacity: on ? 1 : 0
  function solid() { on = true; if (blinking) beat.restart() }
  Timer { id: beat; interval: 530; repeat: true; running: root.blinking && !Hud.still; onTriggered: root.on = !root.on; onRunningChanged: root.on = true }
}
