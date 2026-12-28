import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// [x] or [ ].
Item {
  id: root

  property bool checked: false
  property bool busy: false
  readonly property bool mirrored: LayoutMirroring.enabled
  property bool interactive: true
  property bool hasCursor: false
  property bool cursorRing: interactive
  property int cursorPad: Hud.cw / 2
  property bool rounded: false
  property color foreground: Commons.Color.foreground
  property color accent: Commons.Color.accent

  signal toggled()
  signal hovered(bool isHovered)

  readonly property alias containsMouse: mouse.containsMouse
  readonly property bool hot: hasCursor || mouse.containsMouse
  property int trackHeight: Hud.ch
  property int trackWidth: Hud.cw * 3
  property int knobInset: 0
  property int knobSize: Hud.cw
  readonly property int _pad: cursorRing ? cursorPad : 0

  implicitWidth: trackWidth + _pad * 2
  implicitHeight: trackHeight + (cursorRing ? 4 : 0)

  readonly property bool _lit: hot && interactive
  Rectangle { anchors.fill: parent; visible: root._lit; color: Hud.focus }
  Row {
    anchors.centerIn: parent
    component Letter: Text { textFormat: Text.PlainText; font.family: Hud.family; font.pixelSize: Hud.ch }
    Letter { text: "["; color: root._lit ? Hud.focusText : Hud.text }
    Letter { text: root.busy ? "." : (root.checked ? "x" : " "); color: root._lit ? Hud.focusText : Hud.pale }
    Letter { text: "]"; color: root._lit ? Hud.focusText : Hud.text }
  }

  MouseArea {
    id: mouse
    anchors.fill: parent
    enabled: root.interactive
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    onContainsMouseChanged: root.hovered(containsMouse)
    onClicked: if (!root.busy) root.toggled()
  }
}
