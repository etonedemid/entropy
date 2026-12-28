import QtQuick

// The sphere turns once in eight minutes, the pointer goes round with it, and the groups of waves swell and fade, the
// longest in a minute and the shortest in twenty seconds. All angles are worked out here, where numbers are fine enough.
Painting {
  id: root
  look: "firstlight"
  loaded: waves.ready && fixed.ready
  function angle(period) { return (t % period) / period * 2 * Math.PI }
  readonly property real turn: angle(480)
  readonly property real hand: (18 + 72 - (t % 480) * 72 / 480) % 72
  readonly property real shine: Math.min(1, t / 6)
  readonly property vector4d ca: Qt.vector4d(Math.cos(angle(58)), Math.cos(angle(47)), Math.cos(angle(41)), Math.cos(angle(36)))
  readonly property vector4d sa: Qt.vector4d(Math.sin(angle(58)), Math.sin(angle(47)), Math.sin(angle(41)), Math.sin(angle(36)))
  readonly property vector4d cb: Qt.vector4d(Math.cos(angle(31)), Math.cos(angle(27)), Math.cos(angle(23)), Math.cos(angle(19)))
  readonly property vector4d sb: Qt.vector4d(Math.sin(angle(31)), Math.sin(angle(27)), Math.sin(angle(23)), Math.sin(angle(19)))
  readonly property var waves: waves
  readonly property var fixed_: fixed
  Data { id: waves; source: root.picture("waves"); smooth: true }
  Data { id: fixed; source: root.picture("fixed") }
}
