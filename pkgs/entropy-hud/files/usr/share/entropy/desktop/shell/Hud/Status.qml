import QtQuick
import qs.Commons as Commons

// The start-up log's state column: [  OK  ], [FAILED], and the stars that run while something is going on. Instead of a
// spinner, a check mark or a cross. `state` is "busy", "ok", "failed", "skip" or "" (blank, same width).
Line {
  id: root
  property string is: "busy"
  property int at: 0
  readonly property var _stars: ["*     ", "**    ", "***   ", " ***  ", "  *** ", "   ***", "    **", "     *", "    **", "   ***", "  *** ", " ***  ", "***   ", "**    "]
  text: is === "busy" ? "[" + (Hud.still ? " ***  " : _stars[at]) + "]" : is === "ok" ? "[  OK  ]" : is === "failed" ? "[FAILED]" : is === "skip" ? "[ SKIP ]" : "        "
  color: is === "busy" ? Hud.hot : is === "failed" ? Hud.pale : is === "ok" ? Hud.text : Hud.dim
  Timer { interval: 125; repeat: true; running: root.is === "busy" && root.visible && !Hud.still; onTriggered: root.at = (root.at + 1) % root._stars.length }
}
