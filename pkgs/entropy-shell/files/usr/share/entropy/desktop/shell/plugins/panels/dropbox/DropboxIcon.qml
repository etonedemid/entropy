import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// Our own drawing of the box, on whole pixels.
Item {
  id: root

  property real iconSize: Style.font.icon
  readonly property real aspectRatio: 1
  property real artworkScale: 1
  property color color: Commons.Color.foreground

  width: iconSize
  height: iconSize
  implicitWidth: iconSize
  implicitHeight: iconSize

  MonoIcon {
    size: Math.round(root.iconSize)
    source: "/usr/share/entropy/icons/apps/dropbox.svg"
    color: root.color
  }
}
