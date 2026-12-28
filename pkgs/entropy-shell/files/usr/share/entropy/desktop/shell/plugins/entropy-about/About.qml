import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Feed

// About: the system and the computer. The only screen that names the author.
Item {
  id: root

  property var shell: null
  property bool closingFromHost: false
  property var facts: ({})
  property bool copied: false

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  function open(payloadJson) {
    // Mapping it again brings a window that is behind others to the front.
    if (window.visible) { closingFromHost = true; window.visible = false; closingFromHost = false }
    copied = false
    window.visible = true
    probe.running = true
    Qt.callLater(function() { keys.forceActiveFocus() })
  }

  function close() {
    closingFromHost = true
    window.visible = false
    closingFromHost = false
  }

  function requestClose() {
    if (shell && typeof shell.hide === "function") shell.hide("entropy.about")
    else window.visible = false
  }

  readonly property var locale: Qt.locale(Commons.I18n.formatLocale)

  function parse(text) {
    var out = ({ graphics: [] })
    String(text).split("\n").forEach(function(line) {
      var at = line.indexOf("\t")
      if (at < 0) return
      var key = line.slice(0, at), value = line.slice(at + 1)
      if (key === "graphics") out.graphics.push(value)
      else out[key] = value
    })
    return out
  }

  function share(pair) {
    var n = String(pair || "").split(" ")
    return n.length === 2 && Number(n[1]) > 0 ? Number(n[0]) / Number(n[1]) : 0
  }

  // "3.1 of 15.5 GB", in terabytes from a thousand gigabytes up.
  function amount(pair) {
    var n = String(pair || "").split(" ")
    if (n.length !== 2) return ""
    var total = Number(n[1]) / 1073741824, unit = strings.t(total >= 1000 ? "tb" : "gb"), by = total >= 1000 ? 1024 : 1
    function num(v) { return Commons.I18n.formatNumber(v / by, v / by < 100 ? 1 : 0) }
    return strings.t("used").arg(num(Number(n[0]) / 1073741824)).arg(num(total)).arg(unit)
  }

  function when(seconds, short) {
    var s = Number(seconds)
    if (!(s > 0)) return ""
    var d = new Date(s * 1000)
    if (!short) return d.toLocaleDateString(locale, "d MMMM yyyy")
    var today = d.toDateString() === new Date().toDateString()
    return d.toLocaleString(locale, today ? "HH:mm" : "d MMMM, HH:mm")
  }

  // The rows in order; a meter row also has its share.
  readonly property var rows: {
    var f = facts, out = []
    function row(label, value, share) { out.push({ label: strings.t(label), value: value || "", share: share === undefined ? -1 : share }) }
    row("version", f.version)
    row("author", f.author)
    row("kernel", f.kernel)
    row("desktop", f.desktop)
    row("computer", f.computer)
    row("processor", f.processor)
    var cards = f.graphics && f.graphics.length ? f.graphics : [""]
    cards.slice(0, 3).forEach(function(card, i) { out.push({ label: i ? "" : strings.t("graphics"), value: card, share: -1 }) })
    row("memory", amount(f.memory), share(f.memory))
    row("disk", amount(f.disk), share(f.disk))
    row("up", when(f.up, true))
    row("installed", when(f.installed, false))
    out.push({ label: strings.t("licenses"), value: credits, share: -1, opens: true })
    return out
  }

  readonly property string credits: "/usr/share/licenses/entropy-core/CREDITS"
  function openCredits() { Commons.Util.execArgv(["entropy-launch-editor", credits]) }

  function copyText() {
    var pad = Math.max.apply(null, rows.map(function(r) { return r.label.length })) + 2
    var lines = ["entropy"].concat(rows.map(function(r) { return (r.label + " ".repeat(pad)).slice(0, pad) + r.value }))
    if (!Feed.copy(lines.join("\n"))) Quickshell.execDetached(["wl-copy", "--", lines.join("\n")])
    copied = true
  }

  Process {
    id: probe
    command: ["/usr/bin/entropy-files", "facts"]
    stdout: StdioCollector { id: told; onStreamFinished: root.facts = root.parse(text) }
    // It says nothing where it does not start: then the script that it came from (docs/files.md).
    onRunningChanged: if (!running && !told.text && command[0] !== "sh") Qt.callLater(function() {
      probe.command = ["sh", "/usr/lib/entropy/files/facts.sh"]
      probe.running = true
    })
  }

  FloatingWindow {
    id: window
    visible: false
    title: strings.t("title")
    color: Hud.box
    // A low screen (540 logical pixels on a doubled 1080p one) gets the same rows without the air between them.
    readonly property bool low: !!screen && screen.height < 640
    readonly property int gap: low ? 0 : Hud.ch

    // One size only, which also makes Hyprland float it.
    implicitWidth: Hud.cw * (low ? 92 : 100)
    implicitHeight: page.implicitHeight + (low ? Hud.ch : Hud.ch * 2)
    minimumSize: Qt.size(implicitWidth, implicitHeight)
    maximumSize: Qt.size(implicitWidth, implicitHeight)

    onVisibleChanged: {
      if (!visible && !root.closingFromHost && root.shell && typeof root.shell.hide === "function")
        root.shell.hide("entropy.about")
    }

    Scrap {
      anchors.fill: parent
      seed: 11
      shown: window.visible

      Item {
        id: keys
        anchors.fill: parent
        focus: true
        Keys.onPressed: function(event) {
          if (event.key === Qt.Key_Escape) root.requestClose()
          // 54 is the C key itself and 46 the L key, whatever letter the layout gives them.
          else if (event.key === Qt.Key_C || event.nativeScanCode === 54) root.copyText()
          else if (event.key === Qt.Key_L || event.nativeScanCode === 46) root.openCredits()
          else return
          event.accepted = true
        }

        Row {
          id: page
          x: Hud.cw * 2
          y: window.low ? Hud.ch / 2 : Hud.ch
          spacing: window.low ? Hud.cw * 2 : Hud.cw * 4

          Column {
            anchors.verticalCenter: parent.verticalCenter
            spacing: Hud.ch

            // 64 squares of 5 px (4 px on a low screen); the strip holds half a turn, after which a two-arm galaxy looks the same.
            Item {
              id: sky
              property int frame: 0
              width: window.low ? 256 : 320
              height: width
              clip: true
              Image {
                y: -sky.frame * sky.width
                width: sky.width
                height: sky.width * 48
                source: "galaxy.png"
                smooth: false
              }
              Timer {
                interval: 180
                repeat: true
                running: window.visible && !Hud.still
                onTriggered: sky.frame = (sky.frame + 1) % 48
              }
            }

            Line { width: sky.width; horizontalAlignment: Text.AlignHCenter; color: Hud.dim; label: true; text: String(root.facts.tagline || "") }
          }

          Column {
            id: info
            width: Hud.cw * 60

            Rectangle {
              width: name.implicitWidth + Hud.cw * 2
              height: window.low ? Hud.ch * 2 : Hud.ch * 4
              color: Hud.hot
              Text {
                id: name
                anchors.centerIn: parent
                text: "entropy"
                color: Hud.hotText
                font.family: Hud.family
                font.pixelSize: window.low ? Hud.ch * 2 : Hud.ch * 4
              }
            }

            Item { width: 1; height: window.gap }

            Repeater {
              model: root.rows
              delegate: Item {
                id: row
                required property var modelData
                width: info.width
                height: Hud.ch
                Line { width: Hud.cw * 17; label: true; color: Hud.dim; text: row.modelData.label }
                Meter { id: meter; x: Hud.cw * 17; visible: row.modelData.share >= 0; value: Math.max(0, row.modelData.share); cells: 20 }
                Line {
                  x: meter.visible ? meter.x + meter.width + Hud.cw : meter.x
                  width: row.width - x
                  color: Hud.pale
                  text: row.modelData.value
                }
                MouseArea { anchors.fill: parent; enabled: !!row.modelData.opens; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: root.openCredits() }
              }
            }

            Item { width: 1; height: window.gap }

            Row {
              spacing: Hud.cw * 3
              KeyCap { key: "esc"; does: strings.t("close"); onClicked: root.requestClose() }
              KeyCap { key: "c"; does: strings.t(root.copied ? "copied" : "copy"); color: root.copied ? Hud.pale : Hud.dim; onClicked: root.copyText() }
              KeyCap { key: "l"; does: strings.t("licenses"); onClicked: root.openCredits() }
            }
          }
        }
      }
    }
  }
}
