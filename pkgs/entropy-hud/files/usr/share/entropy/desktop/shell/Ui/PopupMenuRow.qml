import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// One row of a small popup menu, like the dock's right-click menu: a label,
// a checkmark when `checked`, and `triggered()` on click. The menu owning it
// closes itself in its handler. `highlighted` lights it as hover does, for a
// menu walked with the keyboard. A row that opens a submenu is marked
// `submenu`; `hovered` lets the menu open it as the pointer arrives.
Rectangle {
  id: row

  property string text: ""
  property bool checked: false
  property bool highlighted: false
  property bool submenu: false
  // The side the submenu opens on, for its mark to point there.
  property bool submenuBefore: Commons.I18n.rightToLeft
  readonly property bool hovered: rowMouse.containsMouse
  // The width the label needs with room kept for a mark after it, for a menu
  // to size itself to its widest row.
  readonly property real contentWidth: label.implicitWidth + Style.spacing.controlPaddingX * 3 + Style.font.body
  signal triggered()

  width: parent ? parent.width : 0
  height: visible ? Hud.row : 0
  readonly property bool lit: rowMouse.containsMouse || highlighted
  color: lit ? Hud.focus : "transparent"

  Text {
    id: label
    anchors.verticalCenter: parent.verticalCenter
    anchors.left: parent.left
    anchors.leftMargin: Hud.cw * 2
    textFormat: Text.PlainText
    text: row.text
    color: row.lit ? Hud.focusText : Commons.Color.popups.text
    font.capitalization: Font.AllLowercase
    font.family: Style.font.family
    font.pixelSize: Style.font.body
  }

  Text {
    visible: row.lit
    x: Hud.cw / 2
    anchors.verticalCenter: parent.verticalCenter
    text: ">"
    color: Hud.focusText
    font.family: Style.font.family
    font.pixelSize: Style.font.body
  }

  Text {
    visible: row.checked || row.submenu
    anchors.verticalCenter: parent.verticalCenter
    anchors.right: parent.right
    anchors.rightMargin: Style.spacing.controlPaddingX
    textFormat: Text.PlainText
    text: row.submenu ? (row.submenuBefore ? "‹" : "›") : "[x]"
    color: row.lit ? Hud.focusText : row.submenu ? Hud.dim : Hud.pale
    font.family: Style.font.family
    font.pixelSize: Style.font.body
  }

  MouseArea {
    id: rowMouse
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    onClicked: row.triggered()
  }
}
