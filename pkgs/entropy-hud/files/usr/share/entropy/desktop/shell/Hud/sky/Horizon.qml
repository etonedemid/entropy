import QtQuick

// The gas goes round in 30 s at the inner edge of the disk and in six minutes at the outer one; the sky behind the hole
// turns once in two hours.
Painting {
  id: root
  look: "horizon"
  loaded: front.ready && round.ready && gas.ready && ray.ready && ground.ready && band.ready && list.ready && lens.ready
  readonly property real turn: -t * 2 * Math.PI / 7200 % (2 * Math.PI)
  // The two lots of gas in each of the three rings. A lives from -period / 2 to period / 2 and is brightest at 0, B half a
  // period later. Every life starts elsewhere on the circle; only the first gas of A is that of the still picture.
  readonly property var periods: [32, 96, 288]
  function each(f) { return Qt.vector4d(f(periods[0]), f(periods[1]), f(periods[2]), 0) }
  function place(life) { return life * 0.618034 % 1 * 2 * Math.PI }
  readonly property vector4d ageA: each(p => (t + p / 2) % p - p / 2)
  readonly property vector4d ageB: each(p => t % p - p / 2)
  readonly property vector4d placeA: each(p => place(Math.floor(t / p + 0.5)))
  readonly property vector4d placeB: each(p => place(Math.floor(t / p) + 0.37))
  readonly property vector4d strongA: each(p => 0.5 + 0.5 * Math.cos(2 * Math.PI * (t % p) / p))
  readonly property vector4d young: each(p => t < p / 2 ? 1 : 0)
  readonly property var front: front
  readonly property var round_: round
  readonly property var gas: gas
  readonly property var ray: ray
  readonly property var ground: ground
  readonly property var band: band
  readonly property var list: list
  readonly property var lens: lens
  Data { id: front; source: root.picture("front") }
  Data { id: round; source: root.picture("round") }
  Data { id: gas; source: root.picture("gas"); smooth: true }
  Data { id: ray; source: root.picture("ray") }
  Data { id: ground; source: root.picture("ground") }
  Data { id: band; source: root.picture("band"); smooth: true }
  Data { id: list; source: root.picture("stars") }
  Data { id: lens; source: root.picture("lens") }
  Repeater {
    model: root.loaded ? 11 : 0
    Sprites {
      required property int index
      painting: root
      first: index * 7808
      count: 7808
      total: 2 * 41033
      readonly property real turn: root.turn
      readonly property vector4d ageA: root.ageA
      readonly property vector4d ageB: root.ageB
      readonly property vector4d placeA: root.placeA
      readonly property vector4d placeB: root.placeB
      readonly property vector4d strongA: root.strongA
      readonly property vector4d young: root.young
      readonly property var front: root.front
      readonly property var round_: root.round_
      readonly property var gas: root.gas
      readonly property var ray: root.ray
      readonly property var ground: root.ground
      readonly property var band: root.band
      readonly property var list: root.list
      readonly property var lens: root.lens
      vertexShader: Qt.resolvedUrl("../shaders/sky-horizon-stars.vert.qsb")
      fragmentShader: Qt.resolvedUrl("../shaders/sky-horizon-stars.frag.qsb")
    }
  }
}
