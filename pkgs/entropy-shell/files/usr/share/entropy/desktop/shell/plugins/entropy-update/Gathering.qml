import QtQuick
import qs.Commons as Commons
import qs.Hud
import "Model.js" as Model

// A galaxy and one star for every package that is new. Loose at first, a star comes near and turns pale when its package is
// downloaded, and falls into an arm when it is installed; the galaxy lights up from its core as the whole goes on. Everything
// stands on squares of `sq` pixels and moves only when the numbers do.
Item {
  id: root
  property int sq: 4
  property int cx: width / 2               // the core
  property int cy: height / 2
  property rect free: Qt.rect(0, 0, width, height)     // where the loose stars may be
  property var covers: []                  // what lies over the sky: no star shows half beside it
  property real share: 1
  property var packages: []
  property var progress: ({ download: 0, install: 0, aur: 0 })
  property int lit: -1                     // the package under the cursor
  property bool live: true                 // somebody sees it
  signal pointed(int at)

  // The strip is made by art/gathering.py: its sizes, and the shape of the arms.
  readonly property int across: 152
  readonly property int down: 120
  readonly property int frames: 53
  readonly property real half: 85 / 1.02
  readonly property real flat_: 0.7
  readonly property real tilt: -26 * Math.PI / 180
  readonly property real wind: 0.27
  readonly property int x0: cx - across / 2 * sq
  readonly property int y0: cy - down / 2 * sq

  function mix(a, b, t) { return a + (b - a) * t }
  function clear(x, y, more) {
    if (x < 0 || y < 0 || x + sq > width || y + sq > height) return false
    for (var i = 0; i < covers.length; i++) {
      var r = covers[i]
      if (x + sq + more > r.x && x - more < r.x + r.width && y + sq + more > r.y && y - more < r.y + r.height) return false
    }
    return true
  }
  // A place in the galaxy's own plane, as squares from the core.
  function out(angle, far) {
    var u = Math.cos(angle) * far * half, v = Math.sin(angle) * far * half * flat_
    return Qt.point(u * Math.cos(tilt) + v * Math.sin(tilt), v * Math.cos(tilt) - u * Math.sin(tilt))
  }
  function plane(x, y) {
    var u = (x * Math.cos(tilt) - y * Math.sin(tilt)) / half, v = (x * Math.sin(tilt) + y * Math.cos(tilt)) / half / flat_
    return { angle: Math.atan2(v, u), far: Math.hypot(u, v) }
  }

  // Outside, or in the dark between the arms: that is where a loose star can be seen.
  function dark(p) {
    if (p.far > 1.05) return true
    var off = p.angle - 0.6 - Math.log(Math.max(p.far, 0.01)) / wind, turn = off / Math.PI
    return p.far > 0.72 && Math.abs(turn - Math.round(turn)) * Math.PI * p.far > 0.42
  }

  // ---- The stars. A very large update has more packages than stars.

  readonly property int count: Math.min(packages.length, 400)
  function packageOf(star) { return Math.floor((star + 0.5) * packages.length / count) }
  function starOf(at) { return at < 0 || at >= packages.length ? -1 : Math.max(0, Math.min(count - 1, Math.floor(at * count / packages.length))) }

  readonly property var paths: {
    var all = []
    for (var i = 0; i < count; i++) {
      var p = null
      for (var n = 0; n < 60; n++) {
        var x = free.x + Hud.chance(i * 61 + n, 3) * free.width, y = free.y + Hud.chance(i * 61 + n, 8) * free.height
        p = plane((x - cx) / sq, (y - cy) / sq)
        if (dark(p)) break
      }
      var near = p.angle - 0.5 - 0.6 * Hud.chance(i, 21), deep = 0.3 + 0.64 * Hud.chance(i, 23)
      // The arms wind outward with the angle, so what falls in along them turns the other way.
      var arm = 0.6 + Math.log(deep) / wind, land = arm - Math.PI * Math.ceil((arm - near + 0.7) / Math.PI)
      all.push({ angle: [p.angle, near, land], far: [p.far, 1.05 + 0.17 * Hud.chance(i, 22), deep] })
    }
    return all
  }
  readonly property var parts: Model.sums(packages)
  readonly property var goals: {
    var all = [], own = 0
    for (var n = 0; n < packages.length; n++) if (packages[n].group !== "aur") own++
    for (var i = 0; i < count; i++) {
      var at = packageOf(i)
      if (at >= own) all.push(progress.aur >= 1 ? 2 : 0)
      else all.push((at + 1) / own <= progress.install + 1e-6 ? 2 : parts[at] <= progress.download + 1e-6 ? 1 : 0)
    }
    return all
  }
  onGoalsChanged: if (Hud.still || !live) Qt.callLater(fly, 0); else flight.on = true

  // Moves what is not where it belongs. With reduced motion, or nobody looking, everything is there at once.
  function fly(step) {
    var more = false
    for (var i = 0; i < stars.count; i++) {
      var star = stars.itemAt(i)
      if (!star || star.leg === star.goal) continue
      star.leg = step <= 0 || star.goal < star.leg ? star.goal : Math.min(star.goal, star.leg + step)
      if (star.leg !== star.goal) more = true
    }
    return more
  }
  Timer { id: flight; property bool on: false; interval: 66; repeat: true; running: on && root.visible && root.live && !Hud.still; onTriggered: on = root.fly(0.06) }
  onLiveChanged: fly(0)

  // ---- The picture.

  Repeater {
    model: 46
    Rectangle {
      required property int index
      readonly property int n: index
      width: root.sq; height: root.sq
      visible: root.clear(x, y, 0) && (x > root.free.x || y > root.height / 4)       // not beside the title
      x: root.x0 + Math.floor((Hud.chance(n, 51) * root.width - root.x0) / root.sq) * root.sq
      y: root.y0 + Math.floor((Hud.chance(n, 52) * root.height - root.y0) / root.sq) * root.sq
      color: n % 4 ? Commons.Util.mix(Hud.faint, Hud.box, 0.4) : Hud.faint
    }
  }

  // Only the frame that shows is kept; the shader colors it.
  Image {
    id: strip
    source: "gather.png"
    sourceClipRect: Qt.rect(Math.floor(Hud.clamp(root.share) * (root.frames - 1) + 1e-6) * root.across, 0, root.across, root.down)
    smooth: false
    visible: false
  }
  ShaderEffect {
    x: root.x0
    y: root.y0
    width: root.across * root.sq
    height: root.down * root.sq
    visible: strip.status === Image.Ready
    property var source: strip
    property real turn: 0
    property real frames: 1
    property real flat_: 0
    property color c1: Commons.Util.mix(Hud.faint, Hud.box, 0.5)
    property color c2: Hud.faint
    property color c3: Commons.Util.mix(Hud.hot, Hud.box, 0.35)
    property color c4: Hud.hot
    property color c5: Hud.text
    property color c6: Hud.pale
    fragmentShader: "file:///usr/share/entropy/desktop/shell/Hud/shaders/galaxy.frag.qsb"
  }

  // Near what lies over it the galaxy dissolves, square by square, so that no straight edge cuts through an arm.
  // One pixel of the canvas is one square; it is painted anew only when something over the sky has moved.
  Canvas {
    id: haze
    readonly property int reach: 16          // squares until all of the galaxy is there
    readonly property string over: JSON.stringify(root.covers.map(function(r) { return [(r.x - root.x0) / root.sq, (r.y - root.y0) / root.sq, (r.x + r.width - root.x0) / root.sq, (r.y + r.height - root.y0) / root.sq] }))
    readonly property color ink: Hud.box
    x: root.x0
    y: root.y0
    width: root.across
    height: root.down
    scale: root.sq
    transformOrigin: Item.TopLeft
    smooth: false
    onOverChanged: requestPaint()
    onInkChanged: requestPaint()
    onPaint: {
      var c = getContext("2d"), all = JSON.parse(over), grid = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5]
      c.clearRect(0, 0, width, height)
      c.fillStyle = ink
      for (var i = 0; i < all.length; i++) {
        // What lies over the sky, in whole squares, and around it a rim of single ones.
        var r = all[i], x0 = Math.floor(r[0]), y0 = Math.floor(r[1]), x1 = Math.ceil(r[2]), y1 = Math.ceil(r[3]), right = Math.min(width, x1 + reach), below = Math.min(height, y1 + reach)
        if (right <= 0 || below <= 0 || x0 - reach >= width || y0 - reach >= height) continue
        c.fillRect(x0, y0, x1 - x0, y1 - y0)
        for (var y = Math.max(0, y0 - reach); y < below; y++)
          for (var x = Math.max(0, x0 - reach); x < right; x++) {
            if (y >= y0 && y < y1 && x >= x0 && x < x1) { x = x1 - 1; continue }
            if (Math.hypot(Math.max(x0 - x, x - x1 + 1, 0), Math.max(y0 - y, y - y1 + 1, 0)) / reach < 1 - (grid[(y & 3) * 4 + (x & 3)] + 0.5) / 16) c.fillRect(x, y, 1, 1)
          }
      }
    }
  }

  Repeater {
    id: stars
    model: root.count
    Item {
      id: star
      required property int index
      readonly property int at: root.packageOf(index)
      readonly property var path: root.paths[index]
      readonly property real goal: root.goals[index] === undefined ? 0 : root.goals[index]
      property real leg: goal
      Component.onCompleted: leg = goal     // no binding: it follows by flying
      readonly property int from: Math.min(1, Math.floor(leg))
      readonly property real way: { var t = leg - from; return t * t * (3 - 2 * t) }
      readonly property point place: path ? root.out(root.mix(path.angle[from], path.angle[from + 1], way), root.mix(path.far[from], path.far[from + 1], way)) : Qt.point(0, 0)
      readonly property bool lit: root.lit >= 0 && root.starOf(root.lit) === index
      readonly property bool big: !!root.packages[at] && root.packages[at].bytes >= 67108864
      visible: leg < 2 && root.clear(x, y, big ? root.sq : 0)       // a cut square is no square
      z: lit ? 1 : 0
      x: root.cx + Math.floor(place.x) * root.sq
      y: root.cy + Math.floor(place.y) * root.sq
      width: root.sq
      height: root.sq
      Loader {
        active: star.big || star.lit
        sourceComponent: Item {
          Rectangle { x: -root.sq; width: root.sq * 3; height: root.sq; color: star.lit ? Hud.pale : Hud.hot }
          Rectangle { y: -root.sq; width: root.sq; height: root.sq * 3; color: star.lit ? Hud.pale : Hud.hot }
        }
      }
      Rectangle { anchors.fill: parent; color: star.lit || star.leg >= 1 || star.big ? Hud.pale : Hud.text }
    }
  }

  // The sight around the star of the package under the cursor.
  Item {
    id: sight
    readonly property Item star: root.lit >= 0 && root.count > 0 ? stars.itemAt(root.starOf(root.lit)) : null
    visible: !!star && star.visible
    x: star ? star.x - root.sq * 4 : 0
    y: star ? star.y - root.sq * 4 : 0
    width: root.sq * 9
    height: root.sq * 9
    Repeater {
      model: 8
      Rectangle {
        required property int index
        readonly property bool flat_: index < 4
        width: flat_ ? root.sq * 3 : root.sq
        height: flat_ ? root.sq : root.sq * 3
        x: index % 2 ? sight.width - width : 0
        y: index % 4 > 1 ? sight.height - height : 0
        color: Hud.pale
      }
    }
  }

  // Pointing at a star points at its package.
  MouseArea {
    anchors.fill: parent
    hoverEnabled: true
    acceptedButtons: Qt.NoButton
    enabled: root.count > 0
    onPositionChanged: function(mouse) {
      var best = -1, least = 14 * 14
      for (var i = 0; i < stars.count; i++) {
        var star = stars.itemAt(i)
        if (!star || !star.visible) continue
        var d = Math.pow(star.x + root.sq / 2 - mouse.x, 2) + Math.pow(star.y + root.sq / 2 - mouse.y, 2)
        if (d < least) { least = d; best = i }
      }
      if (best >= 0) root.pointed(root.packageOf(best))
    }
  }
}
