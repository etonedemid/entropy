import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// One thing on the desktop: its icon on a black plate, its name in a black box under it.
Item {
  id: tile

  property string label: ""
  property string art: ""
  property string picture: ""          // a picture or video shows itself, as it is
  property string written: ""          // when it was; after "#" it makes a changed picture another one
  property bool off: false             // its program or its target is not there
  property bool lit: false             // the pointer is on it
  property bool picked: false
  property bool taking: false          // lets go here, what is dragged goes into it
  property bool editing: false
  signal named(string text)
  signal gaveUp()

  readonly property color ground: picked ? Hud.focus : Hud.box
  readonly property color ink: picked ? Hud.focusText : off ? Hud.dim : lit ? Hud.pale : Hud.text

  function holds(x, y) {
    return x >= plate.x && x < plate.x + plate.width && y >= plate.y && y < plate.y + plate.height
      || x >= under.x && x < under.x + under.width && y >= under.y && y < under.y + under.height
  }
  function meets(r) {
    function hit(b) { return r.x < b.x + b.width && r.x + r.width > b.x && r.y < b.y + b.height && r.y + r.height > b.y }
    return hit(plate) || hit(under)
  }

  Rectangle {
    id: plate
    x: Math.round((tile.width - width) / 2)
    y: Hud.px * 2
    width: 56
    height: 56
    color: tile.taking ? Hud.hot : tile.ground
    border.width: tile.lit && !tile.picked ? Hud.px : 0
    border.color: Hud.dim

    MonoIcon {
      x: 4
      y: 4
      size: 48
      visible: shown.status !== Image.Ready
      source: tile.art
      color: tile.taking ? Hud.hotText : tile.ink
    }
    Image {
      id: shown
      x: 4
      y: 4
      width: 48
      height: 48
      source: tile.picture ? Util.fileUrl(tile.picture) + "#" + tile.written : ""
      sourceSize: Qt.size(96, 96)
      fillMode: Image.PreserveAspectFit
      asynchronous: true
      autoTransform: true
      mipmap: true
    }
  }

  Rectangle {
    id: under
    x: Math.round((tile.width - width) / 2)
    y: plate.y + plate.height
    width: tile.editing ? tile.width : Math.min(tile.width, Math.ceil(name.contentWidth / 2) * 2 + Hud.cw)
    height: tile.editing ? Hud.row : name.contentHeight
    color: tile.editing ? Hud.well : tile.ground
    border.width: tile.editing ? Hud.px : 0
    border.color: Hud.pale

    Text {
      id: name
      visible: !tile.editing
      x: Math.round((parent.width - width) / 2)
      width: tile.width - Hud.cw
      horizontalAlignment: Text.AlignHCenter
      wrapMode: Text.Wrap
      maximumLineCount: tile.picked ? 6 : 2
      elide: Text.ElideRight
      textFormat: Text.PlainText
      text: tile.label.replace(/([._-])(?=[^\s._-])/g, "\u200b$1")     // a long name breaks before a dot rather than inside a word
      color: tile.ink
      font.family: Hud.family
      font.pixelSize: Hud.ch
    }

    TextInput {
      id: field
      visible: tile.editing
      anchors.fill: parent
      anchors.leftMargin: Hud.cw / 2
      anchors.rightMargin: Hud.cw / 2
      verticalAlignment: TextInput.AlignVCenter
      clip: true
      color: Hud.pale
      selectionColor: Hud.focus
      selectedTextColor: Hud.focusText
      font.family: Hud.family
      font.pixelSize: Hud.ch
      cursorDelegate: Caret { blinking: field.activeFocus }
      onAccepted: tile.named(text)
      Keys.onEscapePressed: tile.gaveUp()
    }
  }

  onEditingChanged: {
    if (!editing) return
    field.text = label
    field.forceActiveFocus()
    var dot = label.lastIndexOf(".")
    if (dot > 0 && label.length - dot < 6) field.select(0, dot)
    else field.selectAll()
  }
  readonly property string typed: field.text
}
