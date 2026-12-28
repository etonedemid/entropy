import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// The head of a panel: its icon at twice the size, its name in a red box, and what it is doing under that.
Item {
  id: root

  property Component iconComponent: null
  property string title: ""
  property string meta: ""
  property string detail: ""
  property color foreground: Commons.Color.foreground
  property string fontFamily: Style.font.family
  property real iconSize: Style.font.display
  property real iconOpacity: 1.0
  property alias metaOpacity: metaText.opacity
  property bool metaLabel: true        // false when meta is a name, which keeps its own spelling
  property bool detailLabel: false     // true when detail is our own words, lowercase
  property Component trailingControl: null

  readonly property color dim: Hud.dim
  readonly property real trailingInset: trailingLoader.item && trailingLoader.item.visible ? trailingLoader.width + Hud.cw : 0

  width: parent ? parent.width : implicitWidth
  implicitHeight: Math.max(iconLoader.implicitHeight, heroLabels.implicitHeight, trailingLoader.implicitHeight)

  Loader {
    id: iconLoader
    sourceComponent: root.iconComponent
    anchors.left: parent.left
    anchors.verticalCenter: parent.verticalCenter
    opacity: root.iconOpacity
  }

  Column {
    id: heroLabels
    anchors.left: iconLoader.right
    // The name starts on the grid, six cells in or past a wider icon.
    anchors.leftMargin: Math.max(Hud.cw * 6, Math.ceil(iconLoader.width / Hud.cw + 1) * Hud.cw) - iconLoader.width
    anchors.right: parent.right
    anchors.rightMargin: root.trailingInset
    anchors.verticalCenter: parent.verticalCenter
    spacing: 2

    Row {
      visible: root.title !== "" || root.detail !== ""
      width: parent.width
      spacing: Hud.cw
      TitleBox {
        id: titleBox
        visible: root.title !== ""
        text: root.title
        width: Math.min(implicitWidth, parent.width)
      }
      Text {
        id: detailText
        width: Math.min(implicitWidth, Math.max(0, parent.width - (titleBox.visible ? titleBox.width + Hud.cw : 0)))
        elide: Text.ElideRight
        textFormat: Text.PlainText
        visible: root.detail !== ""
        anchors.verticalCenter: parent.verticalCenter
        text: root.detail
        color: root.detailLabel ? Hud.dim : Hud.pale
        font.family: root.fontFamily
        font.pixelSize: Hud.ch
        font.capitalization: root.detailLabel ? Font.AllLowercase : Font.MixedCase
      }
    }

    Text {
      id: metaText
      textFormat: Text.PlainText
      width: parent.width
      text: root.meta
      visible: text !== ""
      color: Hud.pale
      leftPadding: Hud.cw / 2
      font.family: root.fontFamily
      font.pixelSize: Hud.ch
      font.capitalization: root.metaLabel ? Font.AllLowercase : Font.MixedCase
      elide: Text.ElideRight
    }
  }

  Loader {
    id: trailingLoader
    sourceComponent: root.trailingControl
    anchors.right: parent.right
    anchors.verticalCenter: parent.verticalCenter
  }
}
