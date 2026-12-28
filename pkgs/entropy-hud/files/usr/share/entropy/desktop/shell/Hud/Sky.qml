import QtQuick

// A wallpaper that moves, over the still picture of the same name: it wakes out of it square by square and starts from the
// very state the picture shows. art/sky makes its data, Hud/sky has one part a wallpaper. Nothing here runs by itself:
// the owner says when it may move, and a painting whose shader or data does not load stays invisible.
Item {
  id: root
  property string name: ""                 // galaxy, event-horizon, ...
  property var ramp: []                    // its eight colors in this theme
  property bool moving: false
  property int beat: 50                    // milliseconds a frame
  property real t: 0
  property real wake: 0
  property string place: "file:///usr/share/entropy/sky"
  readonly property string shelf: place + "/" + name
  readonly property bool ready: painting.item ? painting.item.ready : false
  // Without a graphics card the processor would draw it, with seven cores: the picture stays still then.
  property bool software: false
  // A part built when that is known already says it from the start, which no signal of its own would tell us.
  readonly property bool drawnSlowly: painting.item ? painting.item.software : false
  onDrawnSlowlyChanged: if (drawnSlowly) { software = true; Qt.callLater(painting.load) }
  readonly property var parts: ({
    "galaxy": "Galaxy", "event-horizon": "Horizon", "loose-tiles": "Tiles", "blackout": "Blackout", "first-light": "FirstLight", "giant": "Giant",
    "pinwheel": "Spiral", "barred": "Spiral", "sombrero": "Spiral", "halo": "Spiral",
    "attractor": "Attractor", "veil": "Attractor", "orbits": "Attractor", "web": "Attractor", "remnant": "Attractor", "discharge": "Attractor",
    "aurora": "Attractor", "eclipse": "Attractor", "nebula": "Attractor", "circuit": "Attractor", "sea": "Attractor" })
  clip: true

  Loader {
    id: painting
    // Covers the screen as the still picture does.
    readonly property real k: Math.max(root.width / 960, root.height / 540)
    width: 960 * k
    height: 540 * k
    x: Math.round((root.width - width) / 2)
    y: Math.round((root.height - height) / 2)
    Component.onCompleted: load()
    function load() {
      var part = root.ramp.length === 8 && !root.software ? root.parts[root.name] : undefined
      setSource(part ? Qt.resolvedUrl("sky/" + part + ".qml") : "", { "sky": root })
    }
  }
  onNameChanged: { t = 0; wake = 0; painting.load() }

  // The first seconds are slower, so that the picture is not torn into motion. Time that was not drawn does not count.
  property real last: 0
  Timer {
    interval: root.beat
    repeat: true
    running: root.moving && root.ready && root.visible
    onRunningChanged: root.last = Date.now()
    onTriggered: {
      var now = Date.now(), dt = Math.min(0.2, Math.max(0, (now - root.last) / 1000)); root.last = now
      // A shader's numbers grow coarse after hours: it goes back into the still picture then and wakes anew.
      if (root.t > 14400) { root.wake -= dt / 1.6; if (root.wake <= 0) { root.wake = 0; root.t = 0 } }
      else if (root.wake < 1) root.wake = Math.min(1, root.wake + dt / 1.6)
      root.t += dt * Math.min(1, 0.15 + root.t / 3)
    }
  }
}
