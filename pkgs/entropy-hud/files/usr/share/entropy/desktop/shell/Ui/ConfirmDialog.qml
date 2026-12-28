import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

Item {
  id: root

  property bool opened: false
  property string message: ""
  property string cancelText: Commons.I18n.t("common.cancel")
  property string confirmText: Commons.I18n.t("common.confirm")
  property int selectedIndex: 1
  property color background: Commons.Color.background
  property color foreground: Commons.Color.foreground
  property color scrim: Util.alpha(Hud.box, 0.7)
  property color selectedBackground: Util.alpha(Commons.Color.foreground, 0.08)
  property color selectedText: Commons.Color.accent
  property string fontFamily: Style.font.family
  property int cornerRadius: Style.cornerRadius

  signal canceled()
  signal confirmed()

  function handleKey(event) {
    if (!root.opened) return false

    if (event.key === Qt.Key_Escape) {
      root.canceled()
      return true
    } else if (event.key === Qt.Key_Left || event.key === Qt.Key_Right || event.text === "h" || event.text === "l" || event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
      root.selectedIndex = root.selectedIndex === 0 ? 1 : 0
      return true
    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
      if (root.selectedIndex === 0) root.canceled()
      else root.confirmed()
      return true
    }

    return false
  }

  visible: opened

  Rectangle {
    anchors.fill: parent
    color: root.scrim

    MouseArea { anchors.fill: parent; onClicked: root.canceled() }

    Scrap {
      id: card
      shown: root.opened
      restless: false
      seed: 13
      width: Math.min(parent.width - Hud.cw * 2, Math.max(Hud.cw * 42, buttons.implicitWidth + Hud.cw * 4))
      // Grows with the wrapped message so narrow hosts (like the menu card)
      // don't squeeze the text into the buttons.
      height: messageText.y + messageText.height + Hud.ch + Hud.row + Hud.cw * 2
      anchors.centerIn: parent
      ticks: false
      border.width: Hud.px
      border.color: Hud.hot

      MouseArea { anchors.fill: parent; onClicked: {} }

      // A red bar along the top, like the box behind a title.
      Rectangle { width: parent.width; height: Hud.cw; color: Hud.hot }

      Text {
        id: messageText
        textFormat: Text.PlainText
        x: Hud.cw * 2
        y: Hud.cw * 3
        width: parent.width - Hud.cw * 4
        text: root.message
        color: Hud.pale
        font.family: root.fontFamily
        font.pixelSize: Hud.ch
        wrapMode: Text.WordWrap
      }

      Row {
        id: buttons
        anchors.right: parent.right
        anchors.rightMargin: Hud.cw * 2
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Hud.cw * 2
        spacing: Hud.cw * 2

        Repeater {
          model: [root.cancelText, root.confirmText]

          Rectangle {
            required property int index
            required property string modelData

            readonly property bool selected: root.selectedIndex === index
            readonly property bool destructive: index === 1

            width: name.implicitWidth + Hud.cw * 4
            height: Hud.row
            color: !selected ? "transparent" : destructive ? Hud.hot : Hud.focus
            border.width: selected ? 0 : 1
            border.color: Hud.dim

            Text {
              textFormat: Text.PlainText
              visible: parent.selected
              x: Hud.cw / 2
              anchors.verticalCenter: parent.verticalCenter
              text: ">"
              color: name.color
              font.family: root.fontFamily
              font.pixelSize: Hud.ch
            }
            Text {
              id: name
              textFormat: Text.PlainText
              x: Hud.cw * 2
              anchors.verticalCenter: parent.verticalCenter
              text: parent.modelData
              color: !parent.selected ? Hud.text : parent.destructive ? Hud.hotText : Hud.focusText
              font.family: root.fontFamily
              font.pixelSize: Hud.ch
              font.capitalization: Font.AllLowercase
            }

            MouseArea {
              anchors.fill: parent
              hoverEnabled: true
              cursorShape: Qt.PointingHandCursor
              onEntered: root.selectedIndex = index
              onClicked: {
                if (index === 0) root.canceled()
                else root.confirmed()
              }
            }
          }
        }
      }
    }
  }
}
