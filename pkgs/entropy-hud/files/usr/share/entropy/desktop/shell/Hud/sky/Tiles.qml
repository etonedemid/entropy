import QtQuick

// The slab stands; its tiles come loose, fly for two or three minutes and fall to dust, while new ones appear at the edge.
Painting {
  id: root
  look: "tiles"
  loaded: fixed.ready && list.ready
  readonly property real hour: t % 7200    // every tile goes round a whole number of times in it
  readonly property real begun: t < 7200 ? 1 : 0
  readonly property var fixed_: fixed
  readonly property var list: list
  Data { id: fixed; source: root.picture("fixed") }
  Data { id: list; source: root.picture("tiles") }
  Sprites {
    painting: root
    count: 7 * 598                         // the number make.py says, each with the six squares it falls into
    readonly property real hour: root.hour
    readonly property real begun: root.begun
    readonly property var list: root.list
    vertexShader: Qt.resolvedUrl("../shaders/sky-tile.vert.qsb")
    fragmentShader: Qt.resolvedUrl("../shaders/sky-tile.frag.qsb")
  }
}
