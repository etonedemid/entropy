import QtQuick
import Quickshell.Io
import qs.Commons as Commons

// The dump behind a whole screen: red bytes spread over a darkened picture from one point, and now and then a few rows slip.
// The bytes are the kernel's own counters. One texture holds them all, so a dump that stands still costs nothing.
Item {
  id: root

  property bool shown: true
  property real originX: width / 2
  property real originY: height / 2
  property int time: 700
  property real shade: 0.8              // how much of the picture the dark under the bytes covers
  property real light: 1                // of the bytes; 0.5 is the dump at half strength
  property bool restless: true

  property real _reach: 0
  property vector4d _band: Qt.vector4d(-1, 0, 0, 0)
  readonly property int _columns: 64
  readonly property int _rows: 54

  function _start() {
    spread.stop()
    _band = Qt.vector4d(-1, 0, 0, 0)
    _reach = shown && Hud.still ? 1 : 0
    if (shown && !Hud.still) spread.start()
  }
  onShownChanged: _start()
  Component.onCompleted: _start()

  function slip(times) {
    if (Hud.still || !visible) return
    slipping.left = times
    slipping.step()
  }

  // Numbers as they lie in memory, lowest byte first; small ones say nothing. The sheet is as large as one Full HD screen, and
  // a larger one repeats it.
  function _dump(numbers) {
    var bytes = [], digits = "0123456789ABCDEF", lines = []
    for (var i = 0; i < numbers.length; i++)
      for (var n = Number(numbers[i]); n > 0; n = Math.floor(n / 256)) bytes.push(n & 255)
    for (var row = 0, at = 0; row < _rows; row++) {
      var line = ""
      for (var col = 0; col < _columns; col++, at++) {
        var b = bytes.length > 0 ? bytes[at % bytes.length] ^ (Math.floor(at / bytes.length) * 91 & 255) : Math.floor(Hud.chance(at, 5) * 256)
        line += digits[b >> 4] + digits[b & 15] + " "
      }
      lines.push(line)
    }
    return lines.join("\n")
  }
  component Counters: FileView { blockAllReads: true; preload: false; printErrors: false }
  Counters { id: memory; path: "/proc/vmstat" }
  Counters { id: zones; path: "/proc/zoneinfo" }
  Counters { id: processors; path: "/proc/stat" }
  Counters { id: interrupts; path: "/proc/interrupts" }

  Text {
    id: sheet
    width: root._columns * Hud.cw * 3
    height: root._rows * Hud.ch
    text: root._dump((memory.text() + zones.text() + processors.text() + interrupts.text()).match(/[0-9]{3,}/g) || [])
    textFormat: Text.PlainText
    color: Hud.pale
    font.family: Hud.family
    font.pixelSize: Hud.ch
    lineHeightMode: Text.FixedHeight
    lineHeight: Hud.ch
  }
  ShaderEffectSource { id: picture; sourceItem: sheet; hideSource: true; live: false; smooth: false; visible: false }

  ShaderEffect {
    anchors.fill: parent
    visible: root._reach > 0
    property vector2d size: Qt.vector2d(width, height)
    property vector2d sheet: Qt.vector2d(root._columns * Hud.cw * 3, root._rows * Hud.ch)
    property vector2d cell: Qt.vector2d(Hud.cw * 3, Hud.ch)
    property vector2d origin: Qt.vector2d(root.originX, root.originY)
    property real reach: root._reach
    property real shade: root.shade
    property real light: root.light
    property vector4d band: root._band
    property color back: Hud.box
    property color ink: Commons.Util.mix(Hud.box, Hud.hot, 0.46)
    property color pale: root.light < 1 ? Hud.text : Hud.pale
    property var bytes: picture
    fragmentShader: Qt.resolvedUrl("shaders/dump.frag.qsb")
  }

  NumberAnimation { id: spread; target: root; property: "_reach"; from: 0; to: 1; duration: root.time; onFinished: root.slip(2) }
  Timer {
    id: slipping
    property int left: 0
    interval: 45
    onTriggered: step()
    function step() {
      if (left-- <= 0) { root._band = Qt.vector4d(-1, 0, 0, 0); return }
      var rows = Math.ceil(root.height / Hud.ch)
      root._band = Qt.vector4d(Math.floor(Math.random() * rows), 1 + Math.floor(Math.random() * 4), Math.round((Math.random() - 0.5) * 12) * Hud.cw, 0)
      restart()
    }
  }
  Timer {
    running: root.restless && root.shown && root.visible && !Hud.calm && !spread.running
    interval: 4000 + Math.random() * 9000
    onTriggered: { root.slip(3); interval = 4000 + Math.random() * 9000; restart() }
  }
}
