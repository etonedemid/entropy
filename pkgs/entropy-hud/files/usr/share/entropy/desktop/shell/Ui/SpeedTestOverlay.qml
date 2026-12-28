import QtQuick
import Quickshell
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import qs.Hud

// Centered speed test overlay shared by the network and disk speed tests: the
// running figure in big letters, its place on the scale as a letter meter, and
// a row per direction. Esc or the scrim close it; Enter measures again.
PanelWindow {
  id: root
  // Right-to-left languages read this window mirrored.
  Binding { target: root.contentItem; property: "LayoutMirroring.enabled"; value: Commons.I18n.rightToLeft }
  Binding { target: root.contentItem; property: "LayoutMirroring.childrenInherit"; value: true }


  required property string fontFamily
  required property bool running
  required property string leftLabel
  required property string rightLabel
  property string unit: "Mbps"
  property string title: ""
  property string heading: Commons.I18n.t("panels.speedtest")
  property string layerNamespace: "entropy-speed-test"
  property string runAgainTooltip: Commons.I18n.t("speedtest.measureAgain")
  property real leftValue: 0
  property real rightValue: 0
  property bool leftLive: false
  property bool rightLive: false
  property string error: ""
  property bool open: false
  // Full-scale latch points for the dials, smallest first. The first stop is
  // the base scale a fresh run starts from.
  property var scaleStops: [100, 250, 500, 1000, 2500, 5000, 10000]
  property real fullScale: scaleStops[0]

  signal closeRequested()
  signal runAgainRequested()

  readonly property bool failed: error !== ""

  function resetScale() {
    fullScale = scaleStops[0]
  }

  function expandScale(value) {
    // Either reading ranges the entire cluster upward. Keeping this latch on
    // the overlay ensures both dials always describe the same scale.
    for (var i = 0; i < scaleStops.length; i++) {
      if (value <= scaleStops[i] * 0.92) {
        if (scaleStops[i] > fullScale) fullScale = scaleStops[i]
        return
      }
    }
    fullScale = scaleStops[scaleStops.length - 1]
  }

  onRunningChanged: if (running) resetScale()
  onScaleStopsChanged: resetScale()
  onLeftValueChanged: expandScale(leftValue)
  onRightValueChanged: expandScale(rightValue)

  visible: open
  // The window is instantiated hidden, so re-acquire focus after mapping and
  // fire the ignition sweep once the surface is actually on screen.
  onOpenChanged: {
    if (open) Qt.callLater(function() {
      if (!root.open) return
      keyCatcher.forceActiveFocus()
    })
  }
  anchors { top: true; bottom: true; left: true; right: true }
  color: "transparent"
  exclusionMode: ExclusionMode.Ignore
  WlrLayershell.namespace: root.layerNamespace
  WlrLayershell.layer: WlrLayer.Overlay
  WlrLayershell.keyboardFocus: WlrKeyboardFocus.Exclusive

  readonly property bool second: rightLive
  readonly property real reading: second ? rightValue : leftValue

  function figure(value) {
    return value > 0 ? Commons.I18n.formatNumber(value, value < 10 ? 1 : 0) : "-"
  }

  Rectangle {
    anchors.fill: parent
    color: Qt.rgba(0, 0, 0, 0.78)

    MouseArea {
      anchors.fill: parent
      onClicked: root.closeRequested()
    }
  }

  Item {
    id: keyCatcher
    anchors.fill: parent
    focus: true

    Keys.onEscapePressed: root.closeRequested()
    Keys.onReturnPressed: if (!root.running) root.runAgainRequested()
    Keys.onEnterPressed: if (!root.running) root.runAgainRequested()

    Scrap {
      id: card
      shown: root.open
      floating: true
      padding: Hud.cw * 2
      width: Hud.cw * 56
      height: content.implicitHeight + padding * 2
      x: Math.round((parent.width - width) / 2)
      y: Math.round((parent.height - height) / 2)

      // Swallow clicks so only the scrim outside the card dismisses.
      MouseArea { anchors.fill: parent; onClicked: {} }

      Column {
        id: content
        x: card.padding
        y: card.padding
        width: parent.width - card.padding * 2
        spacing: Hud.ch / 2

        PanelHero {
          width: parent.width
          title: root.heading
          meta: root.title
          metaLabel: false
          iconComponent: Text {
            textFormat: Text.PlainText
            text: "󰓅"
            color: Hud.text
            width: Hud.ch * 2
            horizontalAlignment: Text.AlignHCenter
            font.family: root.fontFamily
            font.pixelSize: Hud.ch * 2
          }
        }

        PanelSeparator {}

        Item {
          width: parent.width
          height: number.height

          Text {
            id: number
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.figure(root.reading)
            color: Hud.pale
            font.family: Hud.family
            font.pixelSize: Hud.ch * 4
          }
          Column {
            anchors.left: number.right
            anchors.leftMargin: Hud.cw
            anchors.bottom: number.bottom
            anchors.bottomMargin: Hud.ch / 2
            Line { label: true; text: root.second ? root.rightLabel : root.leftLabel; color: Hud.text }
            Line { text: root.unit; color: Hud.dim }
          }
        }

        Meter {
          id: course
          cells: Math.floor(parent.width / Hud.cw) - 2
          value: root.fullScale > 0 ? root.reading / root.fullScale : 0
          fill: root.running ? Hud.hot : Hud.pale
        }

        Item {
          width: parent.width
          height: Hud.ch
          Line { x: Hud.cw; text: "0"; color: Hud.dim }
          Line { anchors.right: parent.right; anchors.rightMargin: Hud.cw; text: Commons.I18n.formatNumber(root.fullScale) + " " + root.unit; color: Hud.dim }
        }

        PanelSeparator {}

        Column {
          width: parent.width
          ResultRow { label: root.leftLabel; value: root.leftValue; live: root.leftLive; waiting: false }
          ResultRow { label: root.rightLabel; value: root.rightValue; live: root.rightLive; waiting: root.running && root.leftLive }
        }

        Line {
          visible: root.failed
          width: parent.width
          wrapMode: Text.Wrap
          elide: Text.ElideNone
          text: root.error
          color: Hud.bad
        }

        Item { width: 1; height: Hud.ch / 2 }

        // Its room stays while a run is on, so nothing shifts.
        Flow {
          width: parent.width
          spacing: Hud.cw * 2
          KeyCap {
            opacity: root.running ? 0 : 1
            key: "enter"
            does: Commons.I18n.t("speedtest.runAgain")
            onClicked: if (!root.running) root.runAgainRequested()
            HoverHandler { id: again; cursorShape: Qt.PointingHandCursor }
            PanelToolTip { visible: again.hovered && !root.running; text: root.runAgainTooltip }
          }
          KeyCap { key: "esc"; does: Commons.I18n.t("panels.close"); onClicked: root.closeRequested() }
        }
      }
    }
  }

  // "[  OK  ] download ............ 512 Mbps"
  component ResultRow: Item {
    id: result
    property string label: ""
    property real value: 0
    property bool live: false
    property bool waiting: false
    width: parent.width
    height: Hud.row

    Status {
      id: state
      anchors.verticalCenter: parent.verticalCenter
      is: result.live ? "busy" : result.waiting ? "" : result.value > 0 ? "ok" : root.failed ? "failed" : ""
    }
    Line {
      anchors.left: state.right
      anchors.leftMargin: Hud.cw
      anchors.verticalCenter: parent.verticalCenter
      label: true
      text: result.label
    }
    Line {
      anchors.right: parent.right
      anchors.verticalCenter: parent.verticalCenter
      text: root.figure(result.value) + " " + root.unit
      color: result.value > 0 ? Hud.pale : Hud.dim
    }
  }
}
