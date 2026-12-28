import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// The square in a panel hero's corner, such as the agents panel's +: grey
// until hovered or reached by the keyboard, then outlined in the accent.
Rectangle {
  id: heroButton
  signal clicked()
  signal hovered()
  property string glyph: ""
  property string tooltip: ""
  property bool hasCursor: false
  property string fontFamily: Style.font.family
  readonly property bool hot: heroMouse.containsMouse || hasCursor
  readonly property color grey: Qt.darker(Commons.Color.foreground, 1.55)

  implicitWidth: Style.space(34)
  implicitHeight: implicitWidth
  radius: 0
  color: hot ? Hud.focus : "transparent"
  border.width: hot ? 0 : 1
  border.color: Hud.faint

  Text {
    anchors.centerIn: parent
    textFormat: Text.PlainText
    text: heroButton.glyph
    color: heroButton.hot ? Hud.focusText : Hud.text
    font.family: heroButton.fontFamily
    font.pixelSize: Style.font.heading
  }

  MouseArea {
    id: heroMouse
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    onEntered: heroButton.hovered()
    onClicked: heroButton.clicked()
  }

  PanelToolTip {
    visible: heroMouse.containsMouse
    text: heroButton.tooltip
  }
}
