import QtQuick
import qs.Commons as Commons

// A row one can pick: "> name        value". Lit, it is a pale box with black letters. `mark` true or false adds [x] or [ ].
Rectangle {
  id: root
  property string text: ""
  property string value: ""
  property var mark: undefined
  property bool lit: area.containsMouse
  property bool danger: false          // lit, it is a red box instead
  property bool label: true            // our own words, so lowercase; turn off for names
  property color ink: lit ? (danger ? Hud.hotText : Hud.focusText) : Hud.text
  signal clicked()
  signal pointed()
  width: parent ? parent.width : implicitWidth
  implicitWidth: name.x + name.implicitWidth + Hud.cw * 2 + end.implicitWidth
  implicitHeight: Hud.row
  color: !lit ? "transparent" : danger ? Hud.hot : Hud.focus
  Line { visible: root.lit; x: Hud.cw / 2; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: root.ink }
  Line {
    id: name
    x: Hud.cw * 2
    width: Math.min(implicitWidth, end.x - x - Hud.cw)
    anchors.verticalCenter: parent.verticalCenter
    label: root.label
    text: (root.mark === undefined ? "" : root.mark ? "[x] " : "[ ] ") + root.text
    color: root.ink
  }
  Line { id: end; anchors.right: parent.right; anchors.rightMargin: Hud.cw; anchors.verticalCenter: parent.verticalCenter; text: root.value; color: root.lit ? root.ink : Hud.pale }
  MouseArea {
    id: area
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    onEntered: root.pointed()
    onClicked: root.clicked()
  }
}
