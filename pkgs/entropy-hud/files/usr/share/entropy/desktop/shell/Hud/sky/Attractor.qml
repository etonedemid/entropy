import QtQuick

// Light that runs in waves: the attractor, and every painting art/sky/waves.py takes apart. One wave takes 22 seconds, where
// nothing else is said, and comes on over the first eight.
Painting {
  id: root
  look: "attractor"
  loaded: light.ready && ground.ready && flow.ready && flow2.ready
  readonly property real pace: ({ "sea": 7, "discharge": 11, "circuit": 9, "aurora": 18, "eclipse": 26, "nebula": 30 })[sky.name] || 22
  readonly property real beat: (t % pace) / pace * 2 * Math.PI
  readonly property real grow: Math.min(1, t / 8) * Math.min(1, t / 8) * (3 - 2 * Math.min(1, t / 8))
  readonly property var light: light
  readonly property var ground: ground
  readonly property var flow: flow
  readonly property var flow2: flow2
  Data { id: light; source: root.picture("light") }
  Data { id: ground; source: root.picture("ground") }
  Data { id: flow; source: root.picture("flow") }
  Data { id: flow2; source: root.picture("flow2") }
}
