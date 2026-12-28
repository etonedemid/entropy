import QtQuick
import qs.Commons as Commons

// Black letters in a red box: a title, or something dangerous. `big` doubles the letters, `times: 4` is for whole screens,
// `plain` makes the box pale.
Rectangle {
  id: root
  property string text: ""
  property bool big: false
  property int times: big ? 2 : 1
  property bool plain: false
  property color ink: plain ? Hud.focusText : Hud.hotText
  property bool lower: true
  color: plain ? Hud.focus : Hud.hot
  implicitWidth: label.implicitWidth + Hud.cw * times
  implicitHeight: Hud.ch * times + (times > 1 ? 0 : 2)
  Text {
    id: label
    textFormat: Text.PlainText
    anchors.verticalCenter: parent.verticalCenter
    x: Hud.cw * root.times / 2
    width: Math.min(implicitWidth, root.width - 2 * x)
    text: root.text
    color: root.ink
    elide: Text.ElideRight
    font.family: Hud.family
    font.pixelSize: Hud.ch * root.times
    font.capitalization: root.lower ? Font.AllLowercase : Font.MixedCase
  }
}
