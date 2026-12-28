import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// "$ output": what the lines below belong to.
Text {
  id: root
  property color foreground: Commons.Color.foreground
  property string fontFamily: Style.font.family
  property real fontSize: Hud.ch
  textFormat: Text.PlainText
  color: Hud.bad
  font.family: fontFamily
  font.pixelSize: Hud.ch
  font.capitalization: Font.AllLowercase
  leftPadding: text !== "" ? Hud.cw * 2 : 0
  Text { visible: root.text !== ""; text: "$"; color: Hud.hot; font.family: root.font.family; font.pixelSize: root.font.pixelSize }
}
