import QtQuick

// The clouds go round in about seven minutes, the rings in five to thirteen.
Painting {
  id: root
  look: "giant"
  loaded: ball.ready && ring.ready && shine.ready && fixed.ready && clouds.ready && rings.ready && grain.ready
  readonly property real spin: t % 7200 / 7200
  readonly property var ball: ball
  readonly property var ring: ring
  readonly property var shine: shine
  readonly property var fixed_: fixed
  readonly property var clouds: clouds
  readonly property var rings: rings
  readonly property var grain: grain
  Data { id: ball; source: root.picture("ball") }
  Data { id: ring; source: root.picture("ring") }
  Data { id: shine; source: root.picture("shine") }
  Data { id: fixed; source: root.picture("fixed") }
  Data { id: clouds; source: root.picture("clouds"); smooth: true }
  Data { id: rings; source: root.picture("rings") }
  Data { id: grain; source: root.picture("grain"); smooth: true }
}
