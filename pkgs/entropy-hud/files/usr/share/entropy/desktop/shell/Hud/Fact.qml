import QtQuick
import qs.Commons as Commons

// "label        value": the label dim, the value pale and ending at the right edge. Theirs may be long, so it elides.
Item {
  id: root
  property string label: ""
  property string value: ""
  property color valueColor: Hud.pale
  implicitWidth: name.implicitWidth + Hud.cw + amount.implicitWidth
  implicitHeight: Hud.ch + 4
  Line { id: name; label: true; anchors.verticalCenter: parent.verticalCenter; width: Math.min(implicitWidth, root.width); text: root.label; color: Hud.dim }
  Line {
    id: amount
    anchors.right: parent.right
    anchors.verticalCenter: parent.verticalCenter
    width: Math.min(implicitWidth, Math.max(0, root.width - name.width - Hud.cw))
    horizontalAlignment: Text.AlignRight
    text: root.value
    color: root.valueColor
  }
}
