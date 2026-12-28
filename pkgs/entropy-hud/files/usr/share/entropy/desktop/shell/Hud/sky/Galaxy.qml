import QtQuick

// The disk turns once in eight minutes.
Painting {
  id: root
  look: "galaxy"
  loaded: disk.ready && fixed.ready && list.ready
  readonly property real turn: -t * 2 * Math.PI / 480 % (2 * Math.PI)
  readonly property var disk: disk
  readonly property var fixed_: fixed
  readonly property var list: list
  Data { id: disk; source: root.picture("disk"); smooth: true }
  Data { id: fixed; source: root.picture("fixed") }
  Data { id: list; source: root.picture("stars") }
  Repeater {
    model: root.loaded ? 2 : 0
    Sprites {
      required property int index
      painting: root
      first: index * 7808
      count: 7808
      total: 15615
      readonly property real turn: root.turn
      readonly property var disk: root.disk
      readonly property var fixed_: root.fixed_
      readonly property var list: root.list
      vertexShader: Qt.resolvedUrl("../shaders/sky-stars.vert.qsb")
      fragmentShader: Qt.resolvedUrl("../shaders/sky-stars.frag.qsb")
    }
  }
}
