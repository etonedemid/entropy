import QtQuick
import qs.Commons as Commons

// [######++--] in letters. `owed` is a second amount after the first, drawn as plus signs: what is reserved, or coming.
Row {
  id: root
  property real value: 0
  property real owed: 0
  property int cells: 16
  property color fill: Hud.pale
  property color empty: Hud.faint
  property color owedColor: Hud.text
  property color frame: Hud.text
  readonly property int full: Hud.filled(value, cells)
  readonly property int plus: Math.max(0, Math.min(cells - full, Hud.filled(value + owed, cells) - full))
  component Run: Text { textFormat: Text.PlainText; font.family: Hud.family; font.pixelSize: Hud.ch }
  Run { text: "["; color: root.frame }
  Run { text: Hud.repeat("#", root.full); color: root.fill }
  Run { text: Hud.repeat("+", root.plus); color: root.owedColor }
  Run { text: Hud.repeat("-", root.cells - root.full - root.plus); color: root.empty }
  Run { text: "]"; color: root.frame }
}
