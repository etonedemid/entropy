import QtQuick
import QtQuick.Shapes
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import qs.Hud

// A big pixel fingerprint that lights up along its ridges from the core
// outward, a little further for every touch the reader accepts, and under it
// each step of the setup with how it went.
Item {
  id: view

  required property var ctl

  signal closeRequested()

  readonly property string retryText: {
    switch (ctl.hint) {
    case "short": return Commons.I18n.t("fingerprint.retryShort")
    case "center": return Commons.I18n.t("fingerprint.retryCenter")
    case "lift": return Commons.I18n.t("fingerprint.retryLift")
    case "fast": return Commons.I18n.t("fingerprint.retryFast")
    case "nomatch": return Commons.I18n.t("fingerprint.retryNoMatch")
    case "again": return Commons.I18n.t("fingerprint.retryAgain")
    }
    return ""
  }

  readonly property string failureText: {
    switch (ctl.failure) {
    case "no-reader": return Commons.I18n.t("fingerprint.failNoReader")
    case "duplicate": return Commons.I18n.t("fingerprint.failDuplicate")
    case "full": return Commons.I18n.t("fingerprint.failFull")
    case "disconnected": return Commons.I18n.t("fingerprint.failDisconnected")
    case "enroll": return Commons.I18n.t("fingerprint.failEnroll")
    case "no-match": return Commons.I18n.t("fingerprint.failNoMatch")
    case "denied": return Commons.I18n.t("fingerprint.failDenied")
    }
    return Commons.I18n.t("fingerprint.failStopped")
  }

  readonly property string statusText: {
    var swipe = ctl.scanType === "swipe"
    switch (ctl.phase) {
    case "full": return Commons.I18n.t("fingerprint.allEnrolled")
    case "setup": return Commons.I18n.t("fingerprint.preparing")
    case "enroll":
      if (retryText !== "") return retryText
      if (swipe) return ctl.stage === 0 ? Commons.I18n.t("fingerprint.swipe") : Commons.I18n.t("fingerprint.swipeAgain")
      return ctl.stage === 0 ? Commons.I18n.t("fingerprint.touch") : Commons.I18n.t("fingerprint.touchAgain")
    case "verify":
      if (retryText !== "") return retryText
      return swipe ? Commons.I18n.t("fingerprint.verifySwipe") : Commons.I18n.t("fingerprint.verifyTouch")
    case "secure": return Commons.I18n.t("fingerprint.secure")
    case "done": return Commons.I18n.t("fingerprint.done")
    case "failed": return failureText
    }
    return ""
  }

  // The steps of a run, in order. The one going on says what to do.
  property int reached: 0
  readonly property var order: ["setup", "enroll", "verify", "secure", "done"]
  readonly property var steps: {
    var phase = ctl.phase
    if (phase === "full") return [["ok", statusText]]
    var done = [Commons.I18n.t("fingerprint.preparing"), Commons.I18n.t("panels.scanned"), Commons.I18n.t("panels.verified"), Commons.I18n.t("fingerprint.secure")]
    var list = []
    for (var i = 0; i < Math.min(reached, done.length); i++) list.push(["ok", done[i]])
    if (phase === "failed") list.push(["failed", failureText])
    else if (phase === "done") list.push(["ok", statusText])
    else if (statusText !== "") list.push(["busy", statusText])
    return list
  }

  signal signedOff()

  function transmit() {
    forceActiveFocus()
    settle()
  }

  function settle() {
    farewell.stop()
  }

  // Leaves the result up long enough to read before signing off.
  Timer {
    id: farewell
    interval: 1400
    onTriggered: view.signedOff()
  }

  Connections {
    target: view.ctl
    function onPhaseChanged() {
      // A failure keeps the steps that did work.
      var at = view.order.indexOf(view.ctl.phase)
      if (at >= 0) view.reached = at
      else if (view.ctl.phase !== "failed") view.reached = 0
      if (view.ctl.phase === "done") farewell.restart()
      else farewell.stop()
    }
  }

  focus: true
  Keys.onEscapePressed: view.closeRequested()
  // Enter tries again after a failure. A finished run signs off by itself.
  Keys.onReturnPressed: if (view.ctl.phase === "failed") view.ctl.begin()
  Keys.onEnterPressed: if (view.ctl.phase === "failed") view.ctl.begin()

  Scrap {
    shown: view.visible && view.ctl.phase !== "idle"
    floating: true
    padding: Hud.cw * 2
    width: Hud.cw * 56
    height: content.implicitHeight + padding * 2
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)

    // A click on the card must not close it.
    MouseArea { anchors.fill: parent; onClicked: {} }

    Column {
      id: content
      x: parent.padding
      y: parent.padding
      width: parent.width - parent.padding * 2
      spacing: Hud.ch / 2

      PanelHero {
        width: parent.width
        title: Commons.I18n.t("panels.fingerprint")
        metaLabel: true
        meta: view.ctl.phase === "enroll" && view.ctl.stages > 0 ? Commons.I18n.t("panels.touches").arg(Commons.I18n.formatNumber(view.ctl.stage)).arg(Commons.I18n.formatNumber(view.ctl.stages)) : Commons.I18n.t("panels.oneFinger")
        iconComponent: Text {
          textFormat: Text.PlainText
          text: "󰈷"
          color: Hud.text
          width: Hud.ch * 2
          horizontalAlignment: Text.AlignHCenter
          font.family: Style.font.family
          font.pixelSize: Hud.ch * 2
        }
      }

      PanelSeparator {}

      // Drawn small and blown up without smoothing: 4 px to each of its pixels.
      Item {
        id: whorl
        anchors.horizontalCenter: parent.horizontalCenter
        width: 192
        height: 192
        layer.enabled: true
        layer.smooth: false
        layer.textureSize: Qt.size(48, 48)

        // The print as five ridges on a 24-unit grid, core first, each one the
        // centre line of a ridge of the Material Design fingerprint icon (Apache
        // 2.0), drawn one unit wide, with its length in those units.
        readonly property var ridges: [
          { length: 8.82, path: "M11.94 14.66C11.94 16.25 12.75 17.7 14.1 18.63C14.9 19.17 15.85 19.44 16.92 19.44C17.2 19.44 17.6 19.4 18.05 19.33" },
          { length: 23.25, path: "M9.75 21.29C8.9 20.4 8.45 19.9 7.83 18.8C7.2 17.65 6.84 16.2 6.84 14.66C6.84 11.96 9.15 9.77 12 9.77C14.85 9.77 17.16 11.96 17.16 14.66" },
          { length: 52.72, path: "M14.91 21.5C13.4 21.08 12.4 20.5 11.4 19.5C10.1 18.2 9.39 16.5 9.39 14.66C9.39 13.3 10.55 12.22 11.97 12.22C13.39 12.22 14.55 13.3 14.55 14.66C14.55 16 15.7 17.1 17.13 17.1C18.56 17.1 19.71 16 19.71 14.66C19.71 10.6 16.25 7.33 12 7.33C8.95 7.33 6.2 9.03 4.94 11.65C4.5 12.55 4.3 13.55 4.3 14.66C4.3 15.5 4.4 16.8 5 18.4" },
          { length: 19.81, path: "M3.5 9.22C4.45 7.9 5.65 6.85 7.07 6.1C10.1 4.55 14 4.55 17 6.1C18.4 6.85 19.6 7.9 20.5 9.22" },
          { length: 12.11, path: "M6.2 3.97C7.9 3 9.9 2.5 12.01 2.5C14.1 2.5 15.9 2.95 17.81 3.97" }
        ]
        readonly property real ridgeTotal: {
          var total = 0
          for (var i = 0; i < ridges.length; i++) total += ridges[i].length
          return total
        }

        // How much of the print is lit, 0 to 1, drawn along the ridges from the
        // core outward. Every accepted touch lights the same length of ridge,
        // however many touches this reader asks for.
        readonly property real filled: view.ctl.phase === "failed" ? 1 : view.ctl.progress

        Repeater {
          model: whorl.ridges

          Shape {
            id: ridge
            required property var modelData
            required property int index
            // The length of ridge before this one, and how much of this one is lit.
            readonly property real before: {
              var sum = 0
              for (var i = 0; i < index; i++) sum += whorl.ridges[i].length
              return sum
            }
            readonly property real lit: Math.max(0, Math.min(modelData.length, whorl.filled * whorl.ridgeTotal - before))

            // Drawn on the 24-unit grid and scaled up, stroke and all.
            width: 24
            height: 24
            transform: Scale { xScale: whorl.width / 24; yScale: whorl.height / 24 }
            preferredRendererType: Shape.GeometryRenderer

            ShapePath {
              strokeWidth: 1
              strokeColor: Hud.faint
              fillColor: "transparent"
              capStyle: ShapePath.FlatCap
              PathSvg { path: ridge.modelData.path }
            }
            // The lit length, as the first dash of a pattern whose gap outruns
            // the ridge. Dashes are measured in stroke widths, here one unit.
            ShapePath {
              strokeWidth: 1
              strokeColor: ridge.lit > 0.01 ? (view.ctl.phase === "failed" ? Hud.hot : Hud.pale) : "transparent"
              fillColor: "transparent"
              capStyle: ShapePath.FlatCap
              strokeStyle: ShapePath.DashLine
              dashPattern: [Math.max(0.01, ridge.lit), 1000]
              PathSvg { path: ridge.modelData.path }
            }
          }
        }
      }

      Item {
        width: parent.width
        height: Hud.row
        Meter {
          anchors.centerIn: parent
          cells: 32
          value: view.ctl.progress
        }
      }

      PanelSeparator {}

      Column {
        width: parent.width

        Repeater {
          model: view.steps

          Row {
            required property var modelData
            width: parent.width
            spacing: Hud.cw
            Status { id: state; is: modelData[0] }
            Line {
              label: true
              width: parent.width - state.width - Hud.cw
              wrapMode: Text.Wrap
              elide: Text.ElideNone
              text: modelData[1]
              color: modelData[0] === "ok" ? Hud.dim : Hud.pale
              height: Math.max(Hud.ch + 4, implicitHeight)
            }
          }
        }
      }

      Item { width: 1; height: Hud.ch / 2 }

      Flow {
        width: parent.width
        spacing: Hud.cw * 2
        KeyCap { visible: view.ctl.phase === "failed"; key: "enter"; does: Commons.I18n.t("panels.again1"); onClicked: view.ctl.begin() }
        KeyCap { key: "esc"; does: Commons.I18n.t("panels.close"); onClicked: view.closeRequested() }
      }
    }
  }
}
