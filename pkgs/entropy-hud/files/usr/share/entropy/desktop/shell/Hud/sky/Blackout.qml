import QtQuick

// The city, its lights and the river. What goes round is counted here, where a day of seconds is still exact.
Painting {
  id: root
  look: "blackout"
  loaded: city.ready && lights.ready && air.ready && clouds.ready && ripples.ready
  readonly property real slide: t * 1.3 % 1088
  readonly property real swell: t * 0.16 % 16
  readonly property real roll: t * 2 * Math.PI / 6 % (2 * Math.PI)
  readonly property real rise: Math.min(1, t / 8)
  readonly property real wind: t * 0.7 % 2880
  readonly property real breath: t * 2 * Math.PI / 150 % (2 * Math.PI)
  readonly property var city: city
  readonly property var lights: lights
  readonly property var air: air
  readonly property var clouds: clouds
  readonly property var ripples: ripples
  Data { id: city; source: root.picture("city") }
  Data { id: lights; source: root.picture("lights") }
  Data { id: air; source: root.picture("sky"); smooth: true }
  Data { id: clouds; source: root.picture("clouds"); smooth: true }
  Data { id: ripples; source: root.picture("ripples") }
}
