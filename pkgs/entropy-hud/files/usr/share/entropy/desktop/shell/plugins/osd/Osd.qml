import QtQuick
import Quickshell
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Ui
import "OsdModel.js" as OsdModel

// One line above the bar, "$ volume [############--------] 62", always of the same width, so that nothing jumps.

Item {
  id: root

  property bool opened: false
  property string icon: ""
  property string message: ""
  property string iconKey: ""
  property int value: 0
  property int maxValue: 100
  property bool hasProgress: true
  property int duration: 1200

  readonly property bool mediaOsd: iconKey.indexOf("media") === 0 || iconKey.indexOf("player") === 0

  // Our own word for what is shown. What has none is a message, shown as it came.
  readonly property var known: ({
    "brightness": ["brightness", ""], "display": ["brightness", ""], "keyboard": ["keyboard", ""],
    "microphone": ["mic", "on"], "mic": ["mic", "on"], "microphone-muted": ["mic", "off"], "mic-muted": ["mic", "off"],
    "microphone-off": ["mic", "none"], "mic-off": ["mic", "none"], "\u{f01da}": ["download", ""],
    "media": ["playing", ""], "media-play": ["playing", ""], "media-pause": ["paused", ""], "media-next": ["next", ""],
    "media-previous": ["previous", ""], "media-source": ["player", ""]
  })
  readonly property var said: known[iconKey.replace(/^player/, "media")] || (/^(volume|mute|[\u{f026}-\u{f028}\u{eee8}\u{f02cb}]$)/u.test(iconKey) || hasProgress && iconKey === "" ? [hasProgress ? "volume" : "output", ""] : null)
  readonly property bool muted: hasProgress && /mute/.test(iconKey) && value > 0
  // The system or a program on its way: the stars of the start-up log run until it is there.
  readonly property bool waiting: /^(reboot|restart|shutdown|power|poweroff|logout|sign-out|leave|\u{f14de})$/u.test(iconKey)
  readonly property string launching: Commons.I18n.t("appLibrary.launching").split("%1")[0]
  readonly property bool names: waiting && launching.length > 1 && message.indexOf(launching) === 0

  function iconFor(name, percent) {
    return OsdModel.iconFor(name, percent)
  }

  function show(iconName, rawMessage, rawValue, rawMax, rawProgressText, rawDuration, audioSink) {
    var port = audioSink ? PulseAudio.ports[audioSink] : PulseAudio.defaultPort
    var next = OsdModel.stateForShow(iconName, rawMessage, rawValue, rawMax, rawProgressText, rawDuration, Commons.I18n.formatNumber, port)
    // Update before opening so a fresh OSD starts at its new value; only
    // subsequent updates while it remains open animate the progress bar.
    iconKey = next.iconKey
    maxValue = next.maxValue
    hasProgress = next.hasProgress
    value = next.value
    message = next.message
    icon = next.icon
    duration = next.duration
    opened = true
    if (duration > 0) hideTimer.restart()
    else hideTimer.stop()
  }

  function open(payloadJson) {
    try {
      var p = JSON.parse(payloadJson || "{}")
      show(p.icon || "", p.message || "", p.value === undefined ? "" : String(p.value), p.max === undefined ? "100" : String(p.max), p.progressText || "", p.duration === undefined ? "1200" : String(p.duration), p.audioSink)
      return true
    } catch (e) {
      return false
    }
  }

  function close() { opened = false }

  Timer {
    id: hideTimer
    interval: root.duration
    onTriggered: root.opened = false
  }

  Commons.Translations { id: words; directory: Qt.resolvedUrl("i18n") }
  Loader { source: "Layout.qml"; onLoaded: item.switched.connect(function(name) { root.show("keyboard", name, "", "", "", "", "") }) }

  ShellIpc {
    target: "osd"
    function show(payloadJson: string): string {
      return root.open(payloadJson) ? "ok" : "invalid payload: " + payloadJson
    }
    function close(): string { root.close(); return "ok" }
    function state(): string { return root.opened ? "open" : "closed" }
    function ping(): string { return "ok" }
  }

  OverlayWindow {
    id: panel
    shown: root.opened
    shownKeyboardFocus: WlrKeyboardFocus.None
    WlrLayershell.namespace: "entropy-osd"
    // Visual-only surface: keep the layer-shell input region empty so the OSD
    // never blocks clicks to the desktop below it.
    mask: Region {}

    Scrap {
      id: card
      shown: root.opened && panel.contentRevealed
      restless: false
      floating: true
      seed: 5
      width: Hud.cw * 46
      height: Hud.row + Hud.cw * 2
      x: Math.round((parent.width - width) / 2)
      y: parent.height - height - Hud.ch * 4

      Item {
        id: line
        anchors.fill: parent
        anchors.leftMargin: Hud.cw * 2
        anchors.rightMargin: Hud.cw * 2

        Status { id: stars; visible: root.waiting && root.opened; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter }
        Line { id: sign; visible: !root.waiting; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; text: "$"; color: Hud.hot }
        Line {
          id: label
          visible: !!root.said || root.names
          anchors.left: root.waiting ? stars.right : sign.right
          anchors.leftMargin: Hud.cw
          anchors.verticalCenter: parent.verticalCenter
          label: true
          text: root.said ? words.t(root.said[0]) : root.names ? root.launching.trim() : ""
        }
        Meter {
          visible: root.hasProgress
          anchors.right: amount.left
          anchors.rightMargin: Hud.cw
          anchors.verticalCenter: parent.verticalCenter
          // Twenty cells, one for each press of a key; fewer where the words are long.
          cells: Math.min(20, Math.floor((line.width - Hud.cw * 4 - Math.max(label.implicitWidth, Hud.cw * 10) - amount.width) / Hud.cw) - 2)
          value: root.muted ? 0 : root.value / root.maxValue
        }
        Line {
          id: amount
          visible: root.hasProgress
          anchors.right: parent.right
          anchors.verticalCenter: parent.verticalCenter
          width: Math.max(muted.advanceWidth, Hud.cw * 5)
          horizontalAlignment: Text.AlignRight
          label: true
          color: Hud.pale
          text: root.muted ? words.t("muted") : root.message.replace(/\s*%$/, "")
          TextMetrics { id: muted; font: amount.font; text: words.t("muted") }
        }
        Line {
          visible: !root.hasProgress
          anchors.left: label.visible ? label.right : root.waiting ? stars.right : sign.right
          anchors.leftMargin: Hud.cw
          anchors.right: parent.right
          anchors.verticalCenter: parent.verticalCenter
          label: !root.names && (!root.said || root.said[1] !== "")
          color: Hud.pale
          text: root.names ? root.message.slice(root.launching.length) : root.said && root.said[1] !== "" ? words.t(root.said[1]) : root.message
        }
      }
    }
  }
}
