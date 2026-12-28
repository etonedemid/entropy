import QtQuick

// Any other galaxy. What it is made of stands in art/others.py, SPIRALS; a turn takes as long as the first one's, or longer.
Painting {
  id: root
  look: "spiral"
  loaded: disk.ready && fixed.ready && list.ready
  readonly property var kinds: ({
    "pinwheel":  { lies: [596, 262, 24, 0.90],  heart: [15, 0.92, 1.5, 0.45], stars: 17880, turn: 540 },
    "barred":    { lies: [560, 262, -24, 0.62], heart: [17, 0.80, 1.7, 0.50], stars: 14715, turn: 480 },
    "sombrero":  { lies: [566, 268, -13, 0.17], heart: [50, 0.80, 2.0, 0.95], stars: 9311,  turn: 600 },
    "halo":      { lies: [588, 262, 18, 0.80],  heart: [24, 0.88, 2.0, 0.00], stars: 16094, turn: 600 }
  })
  readonly property var kind: kinds[sky.name] || kinds.pinwheel
  readonly property vector4d lies: Qt.vector4d(kind.lies[0], kind.lies[1], kind.lies[2] * Math.PI / 180, kind.lies[3])
  readonly property vector4d heart: Qt.vector4d(kind.heart[0], kind.heart[1], kind.heart[2], kind.heart[3])
  readonly property real turn: -t * 2 * Math.PI / kind.turn % (2 * Math.PI)
  readonly property int most: 8191                  // a mesh holds no more
  readonly property var disk: disk
  readonly property var fixed_: fixed
  readonly property var list: list
  Data { id: disk; source: root.picture("disk"); smooth: true }
  Data { id: fixed; source: root.picture("fixed") }
  Data { id: list; source: root.picture("stars") }
  Repeater {
    model: root.loaded ? Math.ceil(root.kind.stars / root.most) : 0
    Sprites {
      required property int index
      painting: root
      first: index * root.most
      count: Math.min(root.most, root.kind.stars - first)
      total: root.kind.stars
      readonly property vector4d lies: root.lies
      readonly property vector4d heart: root.heart
      readonly property real turn: root.turn
      readonly property var disk: root.disk
      readonly property var fixed_: root.fixed_
      readonly property var list: root.list
      vertexShader: Qt.resolvedUrl("../shaders/sky-spiral-stars.vert.qsb")
      fragmentShader: Qt.resolvedUrl("../shaders/sky-spiral-stars.frag.qsb")
    }
  }
}
