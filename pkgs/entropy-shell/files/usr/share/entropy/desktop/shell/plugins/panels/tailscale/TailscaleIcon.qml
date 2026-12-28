import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// Our own drawing of the tailnet, on whole pixels. Off, a stair of squares strikes it out; signed out, a red box says "!".
Item {
  id: root

  property real iconSize: Style.font.icon
  property color color: Commons.Color.foreground
  property color badgeColor: Commons.Color.urgent
  property bool crossed: false
  property bool warning: false

  width: iconSize
  height: iconSize
  implicitWidth: iconSize
  implicitHeight: iconSize

  MonoIcon {
    size: Math.round(root.iconSize)
    source: "/usr/share/entropy/icons/apps/tailscale.svg"
    color: root.color
  }

  Repeater {
    model: root.crossed ? Math.floor(root.iconSize / Hud.px) : 0
    Rectangle {
      required property int index
      x: index * Hud.px
      y: Math.round(root.iconSize) - (index + 1) * Hud.px
      width: Hud.px * 2
      height: Hud.px
      color: root.color
    }
  }

  Rectangle {
    visible: root.warning
    anchors.right: parent.right
    anchors.bottom: parent.bottom
    width: Math.max(8, Math.round(root.iconSize * 0.4))
    height: width
    color: root.badgeColor
    Rectangle { x: parent.width / 2 - 1; y: 1; width: 2; height: parent.height - 5; color: Hud.hotText }
    Rectangle { x: parent.width / 2 - 1; y: parent.height - 3; width: 2; height: 2; color: Hud.hotText }
  }
}
