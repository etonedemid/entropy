import QtQuick
import qs.Commons as Commons

// A key's name in a thin outline, and what it does: [Enter] open
Row {
  id: root
  property string key: ""
  property string does: ""
  property color color: Hud.dim
  property bool live: false    // it can be clicked too, so it lights up under the pointer
  readonly property bool lit: live && over.hovered
  signal clicked()
  spacing: Hud.cw / 2
  Rectangle {
    width: cap.implicitWidth + Hud.cw
    height: Hud.ch
    color: root.lit ? Hud.focus : "transparent"
    border.width: 1
    border.color: root.lit ? Hud.focus : root.color
    Text { id: cap; textFormat: Text.PlainText; anchors.centerIn: parent; text: root.key; color: root.lit ? Hud.focusText : root.color; font.family: Hud.family; font.pixelSize: Hud.ch; font.capitalization: Font.AllLowercase }
  }
  Text { textFormat: Text.PlainText; visible: root.does !== ""; text: root.does; color: root.lit ? Hud.pale : root.color; font.family: Hud.family; font.pixelSize: Hud.ch; font.capitalization: Font.AllLowercase }
  HoverHandler { id: over; enabled: root.live; cursorShape: Qt.PointingHandCursor }
  TapHandler { onTapped: root.clicked() }
}
