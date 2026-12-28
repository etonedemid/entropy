import QtQuick
import qs.Commons as Commons

// One line of text on the grid. `label` is for our own words, which are lowercase; names people or devices gave stay as they are.
Text {
  property bool label: false
  textFormat: Text.PlainText
  color: Hud.text
  font.family: Hud.family
  font.pixelSize: Hud.ch
  font.capitalization: label ? Font.AllLowercase : Font.MixedCase
  elide: Text.ElideRight
}
