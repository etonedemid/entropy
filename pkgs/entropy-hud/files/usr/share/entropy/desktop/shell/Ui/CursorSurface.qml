import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// A row or tile. Under the cursor it turns to reverse video, whatever it holds: a pale box, black letters.
BorderSurface {
  id: root

  property bool hasCursor: false
  property bool current: false
  property bool outline: false
  property bool bordered: false

  property color foreground: Commons.Color.foreground
  property color accent: Commons.Color.accent
  property color fill: "transparent"
  property color currentFill: Hud.well

  radius: 0
  color: hasCursor ? "transparent" : (current ? currentFill : "transparent")
  borderSpec: !hasCursor && bordered ? Border.flat(Hud.faint, 1) : Border.none()

  layer.enabled: hasCursor && width > 0 && height > 0
  layer.effect: Reverse {}
}
