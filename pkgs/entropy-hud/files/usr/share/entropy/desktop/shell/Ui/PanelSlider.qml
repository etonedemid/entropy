import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

// [########------]: an amount one can drag, in letters.
Item {
  id: root

  property QtObject bar: null
  property real value: 0
  property real minimum: 0
  property real maximum: 1
  property real step: 0.05
  property bool integer: false
  property color trackColor: Hud.faint
  property color fillColor: Hud.pale
  property color knobColor: Hud.pale
  property bool dragging: false
  property real trackHeight: Hud.ch
  property real knobSize: Hud.cw * 2
  property real liveValue: value
  property int tickCount: 0
  property color tickColor: Hud.box

  onValueChanged: if (!dragging) liveValue = value

  signal moved(real value)
  signal released(real value)
  signal rightClicked()

  implicitWidth: Style.space(200)
  implicitHeight: Hud.row

  readonly property real range: Math.max(0.0001, maximum - minimum)
  readonly property real progress: Math.max(0, Math.min(1, (liveValue - minimum) / range))
  readonly property bool _hot: mouseArea.containsMouse || root.dragging
  readonly property bool mirrored: LayoutMirroring.enabled
  readonly property int cells: Math.max(4, Math.floor(width / Hud.cw) - 2)
  function trackX(fraction) { return track.x + Hud.cw + cells * Hud.cw * (mirrored ? 1 - fraction : fraction) }

  Meter {
    id: track
    anchors.verticalCenter: parent.verticalCenter
    value: root.progress
    cells: root.cells
    fill: root._hot ? Hud.bad : root.fillColor
    empty: root.trackColor
    frame: root._hot ? Hud.pale : Hud.text
  }

  MouseArea {
    id: mouseArea
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    acceptedButtons: Qt.LeftButton | Qt.RightButton

    function valueFromX(x) {
      var fraction = Math.max(0, Math.min(1, (x - track.x - Hud.cw) / (root.cells * Hud.cw)))
      if (root.mirrored) fraction = 1 - fraction
      var raw = root.minimum + fraction * root.range
      if (root.integer) raw = Math.round(raw)
      return Math.max(root.minimum, Math.min(root.maximum, raw))
    }

    onPressed: function(mouse) {
      if (mouse.button !== Qt.LeftButton) return
      root.dragging = true
      var next = valueFromX(mouse.x)
      root.liveValue = next
      root.moved(next)
    }
    onClicked: function(mouse) { if (mouse.button === Qt.RightButton) root.rightClicked() }
    onPositionChanged: function(mouse) {
      if (!root.dragging) return
      var next = valueFromX(mouse.x)
      root.liveValue = next
      root.moved(next)
    }
    onReleased: function(mouse) {
      if (mouse.button !== Qt.LeftButton) return
      root.dragging = false
      root.released(root.liveValue)
      root.liveValue = root.value
    }
    onCanceled: {
      if (!root.dragging) return
      root.dragging = false
      root.liveValue = root.value
    }
    onWheel: function(wheel) {
      if (wheel.angleDelta.y === 0) return
      var delta = wheel.angleDelta.y > 0 ? root.step : -root.step
      var next = Math.max(root.minimum, Math.min(root.maximum, root.liveValue + delta))
      if (root.integer) next = Math.round(next)
      root.liveValue = next
      root.moved(next)
      root.released(next)
    }
  }
}
