// The screensaver: loose bytes gather into a galaxy, it turns, it comes apart, and again. With a text of the person's own
// they gather into that instead, hold it, and fall apart. The first key, click or movement ends it. Started by
// entropy-launch-screensaver, which also cleans the text.
import QtQuick
import Quickshell
import Quickshell.Wayland

ShellRoot {
  id: root

  // Animations off: one finished galaxy, standing still.
  readonly property bool still: Quickshell.env("ENTROPY_STILL") === "1"
  // From the theme, in the palette's order: box text pale dim faint hot.
  readonly property var theme: String(Quickshell.env("ENTROPY_INK") || "").split(" ")
  readonly property bool themed: theme.length === 6 && theme[0] !== "#040202"
  readonly property var ink: themed ? [theme[4], theme[3], theme[5], theme[1], theme[2]] : ["#5c1316", "#981010", "#e01414", "#ff6a60", "#ffe8e0"]
  // Lines of one character to a column; "\u0001" is the second column of a wide letter. "": the galaxy.
  readonly property var words: {
    var text = String(Quickshell.env("ENTROPY_SAVER_TEXT") || "")
    return text === "" ? [] : text.split("\n").map(function(line) { return Array.from(line) })
  }
  readonly property int wordsWide: words.reduce(function(most, line) { return Math.max(most, line.length) }, 0)
  readonly property real gather: 10       // seconds
  readonly property real turning: 26
  readonly property real parting: 10
  // When the pointer last moved by too little to end it.
  property double nudged: 0

  // A key that Hyprland keeps for itself never comes to our window, and still somebody is there.
  IdleMonitor {
    timeout: 1
    respectInhibitors: false
    onIsIdleChanged: if (!isIdle) unseen.restart()
  }
  Timer { id: unseen; interval: 200; onTriggered: if (Date.now() - root.nudged > 1000) Qt.quit() }

  Variants {
    model: Quickshell.screens

    PanelWindow {
      id: panel
      required property var modelData

      screen: modelData
      anchors { top: true; bottom: true; left: true; right: true }
      exclusionMode: ExclusionMode.Ignore
      color: root.themed ? root.theme[0] : "#040202"
      WlrLayershell.layer: WlrLayer.Overlay
      WlrLayershell.keyboardFocus: WlrKeyboardFocus.Exclusive
      WlrLayershell.namespace: "entropy-screensaver"

      // The letter grid: 10 by 20 pixels, as everywhere.
      readonly property int cols: Math.ceil(width / 10)
      readonly property int rows: Math.ceil(height / 20)
      property var stars: []
      property var background: []
      property real clock: root.still ? root.gather + 1 : 0
      property var layers: ["", "", "", "", ""]

      function gauss() { return Math.sqrt(-2 * Math.log(Math.random() + 1e-9)) * Math.cos(2 * Math.PI * Math.random()) }
      function ease(k) { k = Math.max(0, Math.min(1, k)); return 1 - Math.pow(1 - k, 3) }
      function letter() { return "0123456789abcdef"[Math.floor(Math.random() * 16)] }

      // The person's text in the middle of the screen: a particle for each letter. What does not fit is cut at the right and the bottom.
      function spell() {
        var out = [], left = Math.max(0, Math.floor((cols - root.wordsWide) / 2)), top = Math.max(0, Math.floor((rows - root.words.length) / 2))
        for (var y = 0; y < root.words.length; y++) {
          var line = root.words[y]
          for (var x = 0; x < line.length; x++) {
            var col = left + x, row = top + y, two = line[x + 1] === "\u0001"
            if (line[x] === " " || line[x] === "\u0001" || col < 0 || row < 0 || col + (two ? 1 : 0) >= cols || row >= rows) continue
            out.push({ col: col, row: row, is: line[x], two: two, ch: letter(), x: Math.random() * cols * 10, y: Math.random() * rows * 20,
                       come: Math.random() * 0.55, go: Math.random() * 0.4, vx: gauss(), vy: gauss() })
          }
        }
        stars = out
      }

      // Where each letter belongs in the disk, where it comes from, and when it leaves.
      function scatter() {
        if (root.words.length) { spell(); return }
        var out = [], count = Math.round(cols * rows * 0.5)
        for (var i = 0; i < count; i++) {
          var kind = Math.random(), r, a, weight = 1
          if (kind < 0.17) { r = Math.abs(gauss()) * 0.085; a = Math.random() * 6.283; weight = 1.3 }
          else if (kind < 0.94) {
            r = 0.08 + Math.pow(Math.random(), 1.2) * 0.95
            var faint = kind > 0.82
            a = Math.log(r) / 0.34 + (Math.random() < 0.5 ? 0 : Math.PI) + (faint ? Math.PI / 2 : 0) + gauss() * (faint ? 0.15 : 0.105) / (r + 0.22)
            weight = faint ? 0.5 : 1.2 - 0.55 * r
          } else { r = Math.sqrt(Math.random()) * 1.05; a = Math.random() * 6.283; weight = 0.3 }
          out.push({ r: r, a: a, w: weight, ch: letter(), x: Math.random() * cols * 10, y: Math.random() * rows * 20,
                     come: Math.random() * 0.55, go: (1 - Math.min(1, r)) * 0.45 + Math.random() * 0.2,
                     vx: gauss(), vy: gauss() })
        }
        stars = out
      }

      function sky() {
        var out = []
        for (var i = 0; i < cols * rows / 90; i++)
          out.push({ c: Math.floor(Math.random() * cols), r: Math.floor(Math.random() * rows), ch: Math.random() < 0.85 ? "." : "+", l: Math.random() < 0.8 ? 0 : 1 })
        background = out
      }

      function draw() {
        if (cols < 2 || rows < 2) return
        if (!background.length) sky()
        if (!stars.length) scatter()
        if (root.words.length) { drawWords(); return }
        var n = cols * rows, mass = new Float32Array(n), glyph = new Array(n)
        var t = clock, form = t / root.gather, part = (t - root.gather - root.turning) / root.parting
        var cx = cols * 5, cy = rows * 10, R = Math.min(cols * 10 * 0.45, rows * 20 * 0.86)
        var spin = -t * 0.16, cos = Math.cos(-0.36), sin = Math.sin(-0.36)
        for (var i = 0; i < stars.length; i++) {
          var s = stars[i], a = s.a + spin
          var u = s.r * Math.cos(a) * R, v = s.r * Math.sin(a) * R * 0.56
          var x = cx + u * cos - v * sin, y = cy + u * sin + v * cos, w = s.w, loose = false
          if (form < 1) {
            var k = ease((form - s.come) / 0.45)
            x = s.x + (x - s.x) * k; y = s.y + (y - s.y) * k
            if (k < 1) { loose = true; w = 0.25 + w * k * 0.75 }
          }
          if (part > 0) {
            var g = Math.max(0, part - s.go) / 0.6
            if (g > 0) {
              x += ((x - cx) * 0.9 + s.vx * 190) * g * g
              y += ((y - cy) * 0.9 + s.vy * 190) * g * g
              w *= Math.max(0, 1 - g * 0.8); loose = true
            }
          }
          if (w <= 0.05 || x < 0 || y < 0) continue
          var col = Math.floor(x / 10), row = Math.floor(y / 20)
          if (col >= cols || row >= rows) continue
          var at = row * cols + col
          mass[at] += w
          // A letter on the move changes now and then.
          if (!glyph[at]) glyph[at] = loose && Math.random() < 0.08 ? (s.ch = letter()) : s.ch
        }
        put(mass.length, function(q) {
          var m = mass[q]
          return m > 0 ? { level: m < 0.7 ? 0 : m < 1.6 ? 1 : m < 3 ? 2 : m < 5.5 ? 3 : 4, ch: glyph[q] } : null
        })
      }

      // The letters on their way into the text, in it, and on their way out.
      function drawWords() {
        var cells = new Array(cols * rows), t = clock, form = t / root.gather, part = (t - root.gather - root.turning) / root.parting
        var cx = cols * 5, cy = rows * 10
        for (var i = 0; i < stars.length; i++) {
          var s = stars[i], x = s.col * 10 + 5, y = s.row * 20 + 10, loose = false, gone = 0
          if (form < 1) {
            var k = ease((form - s.come) / 0.45)
            x = s.x + (x - s.x) * k; y = s.y + (y - s.y) * k
            loose = k < 0.999
          }
          if (part > s.go) {
            gone = (part - s.go) / 0.6
            x += ((x - cx) * 0.9 + s.vx * 190) * gone * gone
            y += ((y - cy) * 0.9 + s.vy * 190) * gone * gone
            loose = true
          }
          if (gone > 1.2 || x < 0 || y < 0) continue
          var col = Math.floor(x / 10), row = Math.floor(y / 20)
          if (col >= cols || row >= rows) continue
          var at = row * cols + col
          if (!loose) cells[at] = { level: 3, ch: s.is, two: s.two }
          else if (!cells[at]) {
            if (Math.random() < 0.08) s.ch = letter()
            cells[at] = { level: gone > 0.5 ? 0 : 1, ch: s.ch }
          }
        }
        put(cells.length, function(q) { return cells[q] || null })
      }

      // The five layers of text: what CELL says lies at each place, else the sky behind.
      function put(n, cell) {
        var fixed = new Array(n)
        for (var j = 0; j < background.length; j++) {
          var b = background[j], p = b.r * cols + b.c
          fixed[p] = b
        }
        var lines = [[], [], [], [], []]
        for (var y2 = 0; y2 < rows; y2++) {
          var line = ["", "", "", "", ""]
          for (var x2 = 0; x2 < cols; x2++) {
            var q = y2 * cols + x2, found = cell(q), level = -1, ch = " ", two = false
            if (found) { level = found.level; ch = found.ch; two = found.two === true }
            else if (fixed[q]) { level = fixed[q].l; ch = fixed[q].ch }
            for (var l = 0; l < 5; l++) line[l] += l === level ? ch : two ? "  " : " "
            // A wide letter takes the next column too.
            if (two) x2++
          }
          for (var l2 = 0; l2 < 5; l2++) lines[l2].push(line[l2])
        }
        layers = lines.map(function(l) { return l.join("\n") })
      }

      onColsChanged: { stars = []; background = []; draw() }
      onRowsChanged: { stars = []; background = []; draw() }

      Repeater {
        model: 5
        delegate: Text {
          required property int index
          text: panel.layers[index]
          textFormat: Text.PlainText
          color: root.ink[index]
          font.family: "Entropy Mono"
          font.pixelSize: 20
          lineHeightMode: Text.FixedHeight
          lineHeight: 20
          renderType: Text.NativeRendering
        }
      }

      Timer {
        interval: 100
        repeat: true
        running: !root.still
        onTriggered: {
          panel.clock += interval / 1000
          if (panel.clock > root.gather + root.turning + root.parting) { panel.clock = 0; panel.scatter() }
          panel.draw()
        }
      }

      // The first half second is the start itself: a menu closing or the pointer settling.
      Timer { id: grace; interval: 500; running: true }

      MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons
        cursorShape: Qt.BlankCursor
        property point from: Qt.point(-1, -1)
        onPositionChanged: function(mouse) {
          if (from.x < 0 || grace.running) from = Qt.point(mouse.x, mouse.y)
          else if (Math.abs(mouse.x - from.x) + Math.abs(mouse.y - from.y) > 6) Qt.quit()
          else root.nudged = Date.now()
        }
        onPressed: Qt.quit()
        onWheel: Qt.quit()
      }

      Item {
        focus: true
        Keys.onPressed: function(event) { event.accepted = true; Qt.quit() }
      }
    }
  }
}
