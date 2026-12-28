import QtQuick
import qs.Commons as Commons
import qs.Hud

// A row of the Entropy panels: "> icon  name      note      value". Under the cursor it is a pale box with black letters,
// or a red one when it is dangerous. The pointer moves the cursor only when it moves, so a panel opens with none.
Rectangle {
  id: root

  property string icon: ""             // a name in /usr/share/entropy/icons/apps
  property string name: ""
  property bool label: false           // our own words, so lowercase
  property string tail: ""             // theirs, after our words: names, as they are
  property string note: ""
  property bool noteLabel: true        // false when the note is a name
  property string value: ""
  property bool valueLabel: true       // false when it carries a unit: GiB, W
  property bool pickable: true
  property bool lit: false
  property bool danger: false
  property bool busy: false            // the running stars in place of the value
  property bool awake: true            // false while the panel is shut: nothing may animate then
  property int nameX: Hud.cw * (icon !== "" ? 5 : 2)
  property int noteCells: 0
  property int valueCells: 0
  property color nameColor: danger ? Hud.hot : Hud.text
  property color noteColor: Hud.dim
  property color valueColor: Hud.pale
  property color tailColor: nameColor
  readonly property color ink: danger ? Hud.hotText : Hud.focusText
  default property alias lead: leadHolder.data

  signal clicked()
  signal pointed()

  implicitHeight: Hud.row
  color: !lit ? "transparent" : danger ? Hud.hot : Hud.focus

  Line { visible: root.lit; x: Hud.cw / 2; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: root.ink }
  MonoIcon {
    visible: root.icon !== ""
    x: Hud.cw * 2
    anchors.verticalCenter: parent.verticalCenter
    source: root.icon !== "" ? "file:///usr/share/entropy/icons/apps/" + root.icon + ".png" : ""
    size: 24
    color: root.lit ? root.ink : Hud.text
  }
  Item { id: leadHolder; x: Hud.cw * 2; anchors.verticalCenter: parent.verticalCenter; height: Hud.ch }
  Line {
    id: title
    x: root.nameX
    width: Math.min(implicitWidth, room)
    readonly property real room: Math.max(0, (root.noteCells > 0 ? note.x : root.width - Hud.cw - end.width) - x - Hud.cw)
    anchors.verticalCenter: parent.verticalCenter
    label: root.label
    text: root.name
    color: root.lit ? root.ink : root.nameColor
  }
  Line {
    visible: root.tail !== ""
    x: title.x + title.width + Hud.cw
    width: Math.max(0, title.room - title.width - Hud.cw)
    anchors.verticalCenter: parent.verticalCenter
    text: root.tail
    color: root.lit ? root.ink : root.tailColor
  }
  Line {
    id: note
    visible: root.noteCells > 0
    x: root.width - Hud.cw * (2 + root.valueCells + root.noteCells)
    width: Hud.cw * root.noteCells
    anchors.verticalCenter: parent.verticalCenter
    label: root.noteLabel
    text: root.note
    color: root.lit ? root.ink : root.noteColor
  }
  Item {
    id: end
    width: root.busy ? stars.implicitWidth : root.valueCells > 0 ? Hud.cw * root.valueCells : amount.implicitWidth
    height: Hud.ch
    x: root.width - Hud.cw - width
    anchors.verticalCenter: parent.verticalCenter
    Line {
      id: amount
      visible: !root.busy
      anchors.right: parent.right
      width: Math.min(implicitWidth, root.width - root.nameX - Hud.cw * 2)
      label: root.valueLabel
      text: root.value
      color: root.lit ? root.ink : root.valueColor
    }
    Status { id: stars; visible: root.busy && root.awake; color: root.lit ? root.ink : Hud.hot }
  }
  MouseArea {
    anchors.fill: parent
    enabled: root.pickable
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    onPositionChanged: root.pointed()
    onClicked: root.clicked()
  }
}
