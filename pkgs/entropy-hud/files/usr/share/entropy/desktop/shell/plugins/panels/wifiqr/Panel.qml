import QtQuick
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import Quickshell.Wayland
import qs.Commons
import qs.Ui
import qs.Hud
import "Model.js" as Model

// Centered Wi-Fi share overlay: the QR code on a card over a heavy scrim.
// Esc or the scrim dismiss it, Enter shows the password.
//
// Standalone panel plugin: each summon regenerates the code via
// entropy-network-qr, which emits the interface, security, and SSID it
// shared ahead of the module matrix — so a bare summon self-detects the
// connection. The payload may pin the interface and pre-title the card:
// {"iface": "wlan0", "ssid": "MyWifi"}.
Item {
  id: root

  property string entropyPath: Quickshell.env("ENTROPY_PATH")
  property var shell: null
  property var manifest: null

  property bool opened: false
  property string iface: ""
  property string ssid: ""
  property bool secured: false

  property var qrRows: []
  property int qrSize: 0
  property string error: ""
  property bool loading: false
  property bool expectedStop: false
  property bool pendingShow: false
  property string pendingIface: ""
  property string password: ""
  property bool passwordVisible: false
  property string passwordError: ""
  property bool pwExpectedStop: false

  readonly property bool showingQr: qrSize > 0 && !loading && error === ""

  readonly property string fontFamily: Style.font.family

  function open(payloadJson) {
    var payload = {}
    try { payload = JSON.parse(payloadJson || "{}") || {} } catch (e) {}
    // The payload SSID titles the card during generation; the meta line the
    // generator emits is authoritative and overwrites it. A payload without
    // one clears the title: a re-summon may be sharing a different
    // connection, so the previous card's name must not label this one.
    root.ssid = payload.ssid !== undefined ? String(payload.ssid) : ""
    generate(String(payload.iface || ""))
    root.opened = true
    // The window is instantiated hidden, so the content's `focus: true` is
    // evaluated before the surface is mapped and Escape would land nowhere.
    // Re-acquire after mapping.
    Qt.callLater(function() {
      if (root.opened) keyCatcher.forceActiveFocus()
    })
  }

  function safeIface(value) {
    var name = String(value || "").trim()
    return /^[A-Za-z0-9][A-Za-z0-9_.:-]*$/.test(name) ? name : ""
  }

  function close() {
    root.opened = false
    root.pendingShow = false
    if (qrProc.running) {
      root.expectedStop = true
      qrProc.running = false
    }
    if (pwProc.running) {
      root.pwExpectedStop = true
      pwProc.running = false
    }
    root.qrSize = 0
    root.qrRows = []
    root.error = ""
    root.loading = false
    root.iface = ""
    root.ssid = ""
    root.secured = false
    // The Wi-Fi password only enters shell memory while the card is up.
    root.password = ""
    root.passwordVisible = false
    root.passwordError = ""
  }

  function dismiss() {
    if (root.shell && typeof root.shell.hide === "function")
      root.shell.hide((root.manifest && root.manifest.id) || "entropy.wifiqr")
    else close()
  }

  function generate(requestedIface) {
    if (qrProc.running) {
      // Whether the run in flight is a dismissal's SIGTERM still landing or
      // a live generation for an earlier summon, the latest request wins:
      // queue it for onExited and stop the old process.
      pendingShow = true
      pendingIface = requestedIface
      if (!expectedStop) {
        expectedStop = true
        qrProc.running = false
      }
      return
    }
    qrSize = 0
    qrRows = []
    error = ""
    loading = true
    expectedStop = false
    // A re-summon while the card is still loaded reaches here without a
    // close() in between, and may be sharing a different connection now:
    // neither the previous reveal's password nor a reveal still in flight
    // may survive onto the new card.
    iface = ""
    secured = false
    password = ""
    passwordVisible = false
    passwordError = ""
    if (pwProc.running) {
      pwExpectedStop = true
      pwProc.running = false
    }
    var rawIface = String(requestedIface || "").trim()
    var validIface = safeIface(rawIface)
    if (rawIface !== "" && validIface === "") {
      loading = false
      error = I18n.t("wifiqr.generateFailed")
      return
    }
    qrProc.command = validIface
      ? ["entropy-network-qr", "--meta", validIface]
      : ["entropy-network-qr", "--meta"]
    qrProc.running = true
  }

  function updateQr(raw) {
    var parsed = Model.parseQrOutput(raw)
    qrRows = parsed.matrix.rows
    qrSize = parsed.matrix.size
    if (parsed.meta.ssid !== "") ssid = parsed.meta.ssid
    if (parsed.meta.iface !== "") iface = safeIface(parsed.meta.iface)
    secured = parsed.meta.security !== "" && parsed.meta.security !== "nopass"
    // Good output settles the run: a canceled predecessor's stderr may have
    // landed after this generation started, and must not shadow its result.
    if (qrSize > 0) error = ""
  }

  function togglePassword() {
    if (passwordVisible) { passwordVisible = false; return }
    if (password !== "") { passwordVisible = true; return }
    var validIface = safeIface(iface)
    if (pwProc.running || !validIface) return
    passwordError = ""
    // Only a deliberate new lookup lowers the canceled-fetch guard, right as
    // it launches -- see the pwProc comment.
    pwExpectedStop = false
    pwProc.command = ["entropy-network-password", validIface]
    pwProc.running = true
  }

  Process {
    id: qrProc
    // Both collectors check expectedStop: a dismissal mid-generation kills
    // the process, but buffered output still arrives afterwards and would
    // repopulate qrSize -- reopening the card the user just closed. The flag
    // stays set through onExited (generate resets it) because the exit and
    // stream-finished signals have no guaranteed order.
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: if (!root.expectedStop) root.updateQr(text)
    }
    stderr: StdioCollector {
      waitForEnd: true
      onStreamFinished: if (!root.expectedStop) root.error = String(text || "").trim()
    }
    onExited: function(exitCode) {
      root.loading = false
      if (root.pendingShow) {
        root.pendingShow = false
        // expectedStop stays set until generate() launches the replacement:
        // the canceled run's collectors may fire between here and then, and
        // must keep being dropped.
        Qt.callLater(function() { root.generate(root.pendingIface) })
        return
      }
      if (root.expectedStop) return
      if (exitCode !== 0 || root.qrSize === 0) {
        root.qrSize = 0
        root.qrRows = []
        if (root.error === "") root.error = I18n.t("wifiqr.generateFailed")
      }
    }
  }

  // The Wi-Fi password only enters shell memory when the user clicks to
  // reveal it, and close() drops it again. Both handlers bail when the card
  // is gone so a fetch that was in flight during dismissal can't stash the
  // secret into a closed panel's state, and check pwExpectedStop so a fetch
  // that a regeneration killed can't reveal the previous network's password
  // under the new card. The exit and stream-finished signals have no
  // guaranteed order, so the flag survives onExited; only togglePassword
  // lowers it, as it launches the next deliberate lookup.
  Process {
    id: pwProc
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: if (root.opened && !root.pwExpectedStop) root.password = String(text || "").trim()
    }
    onExited: function(exitCode) {
      if (root.pwExpectedStop) return
      if (!root.opened) return
      if (exitCode === 0 && root.password !== "") root.passwordVisible = true
      else root.passwordError = I18n.t("wifiqr.passwordFailed")
    }
  }

  OverlayWindow {
    shown: root.opened
    WlrLayershell.namespace: "entropy-network-qr"

    // Deep scrim: the card needs the backdrop to carry the contrast on any wallpaper.
    Rectangle {
      anchors.fill: parent
      color: Qt.rgba(0, 0, 0, 0.78)

      MouseArea {
        anchors.fill: parent
        onClicked: root.dismiss()
      }
    }

    Item {
      id: keyCatcher
      anchors.fill: parent
      focus: true

      Keys.onEscapePressed: root.dismiss()
      Keys.onReturnPressed: if (root.showingQr && root.secured) root.togglePassword()
      Keys.onEnterPressed: if (root.showingQr && root.secured) root.togglePassword()

      Scrap {
        shown: root.opened
        floating: true
        padding: Hud.cw * 2
        width: Hud.cw * 40
        height: content.implicitHeight + padding * 2
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)

        // Swallow clicks so only the scrim outside the card dismisses.
        MouseArea { anchors.fill: parent; onClicked: {} }

        Column {
          id: content
          x: parent.padding
          y: parent.padding
          width: parent.width - parent.padding * 2
          spacing: Hud.ch / 2

          PanelHero {
            width: parent.width
            title: I18n.t("panels.shareWifi")
            meta: root.ssid || "Wi-Fi"
            metaLabel: false
            iconComponent: Text {
              textFormat: Text.PlainText
              text: "󰤨"
              color: Hud.text
              width: Hud.ch * 2
              horizontalAlignment: Text.AlignHCenter
              font.family: root.fontFamily
              font.pixelSize: Hud.ch * 2
            }
          }

          PanelSeparator {}

          // Every module is a whole-pixel square, black on pale so that phones
          // read it; the quiet zone is baked into the matrix.
          Rectangle {
            id: qrCanvas
            readonly property int moduleSize: root.qrSize > 0 ? Math.max(4, Math.floor(content.width / root.qrSize)) : 0

            visible: root.showingQr
            width: root.qrSize * moduleSize
            height: width
            color: Hud.pale
            anchors.horizontalCenter: parent.horizontalCenter

            Grid {
              anchors.fill: parent
              columns: root.qrSize
              // A mirrored QR code does not scan: modules stay left to right
              // in right-to-left languages too.
              LayoutMirroring.enabled: false

              Repeater {
                model: root.qrSize * root.qrSize

                Rectangle {
                  required property int index
                  readonly property int matrixRow: Math.floor(index / root.qrSize)
                  readonly property int matrixColumn: index % root.qrSize

                  width: qrCanvas.moduleSize
                  height: qrCanvas.moduleSize
                  color: (root.qrRows[matrixRow] || "").charAt(matrixColumn) === "1" ? "#000000" : "transparent"
                }
              }
            }
          }

          Row {
            visible: root.loading
            spacing: Hud.cw
            Status { is: "busy" }
            Line { label: true; text: I18n.t("wifiqr.generating") }
          }

          Line {
            visible: root.error !== ""
            width: parent.width
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            text: root.error
            color: Hud.bad
          }

          Line {
            visible: root.showingQr
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            label: true
            text: I18n.t("wifiqr.scanToJoin")
            color: Hud.dim
          }

          Line {
            visible: root.showingQr && root.passwordVisible
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WrapAnywhere
            elide: Text.ElideNone
            text: root.password
            color: Hud.pale
          }

          Line {
            visible: root.passwordError !== ""
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            label: true
            text: root.passwordError
            color: Hud.bad
          }

          Item { width: 1; height: Hud.ch / 2 }

          Flow {
            width: parent.width
            spacing: Hud.cw * 2
            KeyCap {
              visible: root.showingQr && root.secured
              key: "enter"
              does: I18n.t(root.passwordVisible ? "panels.hidePassword" : "wifiqr.showPassword")
              onClicked: root.togglePassword()
            }
            KeyCap { key: "esc"; does: I18n.t("panels.close"); onClicked: root.dismiss() }
          }
        }
      }
    }
  }
}
