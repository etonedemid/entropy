import QtQuick
import QtQuick.Controls
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// A name tag: black letters in a small pale box.
ToolTip {
  id: root
  property color panelForeground: Hud.focusText
  property color panelBackground: Hud.focus
  property color panelBorder: Commons.Color.tooltip.border
  property string fontFamily: Style.font.family
  property real fontSize: Hud.ch
  delay: 400
  padding: 0
  enter: null
  exit: null
  background: Rectangle { color: Hud.focus }
  contentItem: Text {
    textFormat: Text.PlainText
    text: root.text
    color: Hud.focusText
    font.family: root.fontFamily
    font.pixelSize: Hud.ch
    font.capitalization: Font.AllLowercase
    wrapMode: Text.WordWrap
    leftPadding: Hud.cw / 2
    rightPadding: Hud.cw / 2
    topPadding: 1
    bottomPadding: 1
  }
}
