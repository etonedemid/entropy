import QtQuick
import qs.Commons as Commons

// A scrap of terminal: an opaque black box with a broken top edge. It tears into place when it opens and, unless the
// shell is calm, slips for an instant now and then. It takes BorderSurface's place in the shell's surfaces, so it has the
// same insets and padding; it never draws a border.
Rectangle {
  id: root

  property var borderSpec: null
  property real padding: 0
  property real topPadding: padding
  property real rightPadding: padding
  property real bottomPadding: padding
  property real leftPadding: padding
  readonly property real borderTop: 0
  readonly property real borderRight: 0
  readonly property real borderBottom: 0
  readonly property real borderLeft: 0
  readonly property real contentTopInset: topPadding
  readonly property real contentRightInset: rightPadding
  readonly property real contentBottomInset: bottomPadding
  readonly property real contentLeftInset: leftPadding

  property bool shown: true
  property bool restless: true          // slips by itself while it is open
  property int seed: 1
  property bool ticks: true
  property bool floating: false         // over windows, which are black too: broken line at the bottom as well
  property color tick: Hud.faint
  property string tag: ""               // whose it is: a pale name over the top edge, two letters in (leave half a row above)
  property bool tagHot: false
  property bool tagLower: false
  // Seconds between slips, at least and at most.
  property real restMin: 9
  property real restMax: 26

  color: Hud.box
  radius: 0

  function slip(strong) {
    if (Hud.still || width < 1 || !visible) return
    _left = strong ? 4 : 2
    _strong = !!strong
    _step()
  }

  property int _left: 0
  property bool _strong: false
  property real _shift: 0
  property real _amount: 0
  property real _reach: 0
  property real _roll: 0
  function _step() {
    if (_left <= 0) { _amount = 0; _shift = 0; return }
    _roll = Math.random() * 400
    _shift = Math.round((Math.random() - 0.5) * (_strong ? 4 * _left : 6))
    _amount = _strong ? 0.24 * _left : 0.09
    _reach = _strong ? 14 * _left : 10
    _left--
    _next.restart()
  }
  property Timer _next: Timer { interval: 26 + Math.random() * 22; onTriggered: root._step() }
  property Timer _rest: Timer {
    running: root.restless && root.shown && root.visible && !Hud.calm
    interval: 1000 * (root.restMin + Math.random() * (root.restMax - root.restMin))
    onTriggered: { root.slip(false); interval = 1000 * (root.restMin + Math.random() * (root.restMax - root.restMin)); restart() }
  }
  onShownChanged: if (shown) slip(true)
  Component.onCompleted: if (shown) slip(true)

  layer.enabled: _amount > 0
  layer.effect: ShaderEffect {
    property vector2d size: Qt.vector2d(width, height)
    property real shift: root._shift
    property real amount: root._amount
    property real reach: root._reach
    property real roll: root._roll
    property real band: Hud.ch / 4
    property color ghost: Hud.hot
    fragmentShader: Qt.resolvedUrl("shaders/tear.frag.qsb")
  }

  Dashes {
    visible: root.ticks && root.floating
    width: parent.width
    anchors.bottom: parent.bottom
    z: 5
    seed: root.seed + 40
    color: root.tick
  }
  Dashes {
    visible: root.ticks
    width: parent.width
    z: 5
    seed: root.seed
    color: root.tick
  }
  TitleBox {
    visible: root.tag !== ""
    x: Hud.cw * 2
    y: -Math.round(height / 2)
    z: 6
    plain: !root.tagHot
    lower: root.tagLower
    text: root.tag
    width: Math.min(implicitWidth, root.width - Hud.cw * 4)
  }
}
