import QtQuick
import Quickshell
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Ui
import "Since.js" as Since

// The game's death screen: the wallpaper goes dark, bytes spread over it from the middle, and in front stand a red box, the
// time and a scrap of the log with the prompt. Only what is drawn is new here; what makes it a lock is as it was.

Item {
  id: root

  property string backgroundPath: ""
  property string videoPosterPath: ""
  property int backgroundVersion: 0
  property string backgroundVersionPrefix: "v"
  property size wallpaperDecodeSize: Qt.size(0, 0)
  property bool fingerprintConfigured: false
  property bool fingerprintUnavailable: false
  property bool authenticatingPassword: false
  property string failureMessage: ""
  property int failedAttempts: 0
  property bool inputEnabled: true
  property bool loadBackground: true
  property string passwordText: ""
  property bool syncingPasswordText: false
  property bool viewReady: false

  readonly property bool errorState: failureMessage.length > 0
  // Somebody is at the screen. The service turns the display off after five quiet seconds; nothing here moves after that.
  property bool awake: true
  property real since: 0
  readonly property var locale: Qt.locale(Commons.I18n.formatLocale)

  // A video wallpaper shows its still poster: nothing plays behind the lock.
  readonly property bool video: Util.isVideoPath(root.backgroundPath)

  signal submitPassword(string password)
  signal passwordTextEdited(string password)
  signal clearFailureRequested()
  signal wakeRequested()

  function forcePasswordFocus() {
    passwordInput.forceActiveFocus()
  }

  function clearPassword() {
    passwordTextEdited("")
  }

  // Waking a DPMS-blanked display can stall the compositor for seconds while
  // the monitor modesets, so the wake key's release arrives late and client-side
  // key repeat floods the field with that character. A held key has no business
  // typing a password; only holding Backspace/Delete to clear stays useful.
  function dropsAutoRepeat(key) {
    return key !== Qt.Key_Backspace && key !== Qt.Key_Delete
  }

  function syncPasswordText() {
    if (passwordInput.text === passwordText) return
    syncingPasswordText = true
    passwordInput.text = passwordText
    syncingPasswordText = false
  }

  // The field loses focus while a password is checked (it is disabled then),
  // and forcing focus onto it would not stick until the check ends.
  function restorePasswordFocus() {
    if (inputEnabled && passwordInput.enabled && !passwordInput.activeFocus) forcePasswordFocus()
  }

  onPasswordTextChanged: syncPasswordText()
  // Tear on a wrong password, not on initial construction or reset to 0.
  onFailedAttemptsChanged: {
    if (!viewReady || failedAttempts <= 0) return
    band.slip(true)
    log.slip(true)
    dump.slip(5)
  }
  onInputEnabledChanged: {
    if (inputEnabled) Qt.callLater(forcePasswordFocus)
    else Since.since = 0
  }

  // A VT switch, which the NVIDIA driver forces around every suspend, takes the
  // keyboard away and Qt drops the field's focus with it. Nothing gives it back
  // when the keyboard returns, so typing went nowhere until the field was clicked.
  Window.onActiveFocusItemChanged: Qt.callLater(restorePasswordFocus)
  Component.onCompleted: {
    viewReady = true
    if (inputEnabled && Since.since === 0) Since.since = Date.now()
    since = inputEnabled ? Since.since : Date.now()
    syncPasswordText()
    if (inputEnabled) Qt.callLater(forcePasswordFocus)
  }

  onWakeRequested: { awake = true; quiet.restart() }
  Timer { id: quiet; interval: 8000; running: root.visible; onTriggered: root.awake = false }
  SystemClock { id: clock; precision: SystemClock.Minutes; enabled: root.visible }
  Commons.Translations { id: words; directory: Qt.resolvedUrl("i18n") }
  Loader { id: around; active: root.visible; asynchronous: true; source: "Around.qml" }
  readonly property var facts: around.status === Loader.Ready ? around.item : null

  Rectangle {
    anchors.fill: parent
    color: Hud.box

    BackgroundMedia {
      id: wallpaper
      objectName: "lockWallpaper"
      anchors.fill: parent
      path: root.loadBackground ? (root.video ? root.videoPosterPath : root.backgroundPath) : ""
      version: root.backgroundVersion
      versionPrefix: root.backgroundVersionPrefix
      // Decode only once sized, at the lock's own size: an unsized first
      // request decoded the file at its native resolution, then again once
      // sized. That size is what the lock service keeps decoded ahead of the
      // lock, so the first frame has the wallpaper.
      cached: true
      constrainDecode: true
      decodeSize: root.wallpaperDecodeSize.width > 0 && root.wallpaperDecodeSize.height > 0
        ? root.wallpaperDecodeSize
        : Qt.size(width, height)
    }

    Dump { id: dump; anchors.fill: parent; shade: 0.76; restless: root.awake }

    MouseArea {
      anchors.fill: parent
      hoverEnabled: true
      onClicked: { root.wakeRequested(); root.forcePasswordFocus() }
      onPositionChanged: root.wakeRequested()
    }

    Item {
      id: face
      readonly property int inset: Hud.cw * 2
      width: Hud.cw * 3 * Math.max(28, Math.ceil((title.width + time.width + date.width + inset * 4) / (Hud.cw * 3)))
      height: band.height + Hud.ch + log.height
      // On the grid of the dump, so that its edges cut no byte in half.
      x: Hud.cw * 3 * Math.round((parent.width - width) / 2 / (Hud.cw * 3))
      y: Hud.ch * Math.round((parent.height / Hud.ch - 21) / 2)

      Scrap {
        id: band
        width: parent.width
        height: Hud.ch * 6
        restless: root.awake
        seed: 3

        TitleBox {
          id: title
          anchors.left: parent.left
          width: Math.max(implicitWidth + Hud.cw * 4, Hud.cw * 44)
          height: parent.height
          times: 4
          text: words.t("locked")
        }
        Line {
          id: time
          anchors.left: title.right
          anchors.leftMargin: face.inset + Hud.cw
          y: Hud.ch
          font.pixelSize: Hud.ch * 4
          color: Hud.pale
          text: Qt.formatDateTime(clock.date, "HH:mm")
        }
        Column {
          id: date
          anchors.left: time.right
          anchors.leftMargin: face.inset
          y: Hud.ch * 2
          Line { label: true; text: clock.date.toLocaleDateString(root.locale, "dddd") }
          Line { label: true; text: clock.date.toLocaleDateString(root.locale, "d MMMM") }
        }
      }

      Scrap {
        id: log
        y: band.height + Hud.ch
        width: parent.width
        height: Hud.ch * Math.ceil(rows.height / Hud.ch + 2)
        restless: root.awake
        seed: 8

        component Entry: Row {
          property alias is: state.is
          property alias text: what.text
          property alias label: what.label
          property alias color: what.color
          height: Hud.row
          spacing: Hud.cw
          Status { id: state; anchors.verticalCenter: parent.verticalCenter }
          Line { id: what; label: true; anchors.verticalCenter: parent.verticalCenter; width: Math.min(implicitWidth, rows.width - Hud.cw * 9) }
        }

        Column {
          id: rows
          x: face.inset
          y: Hud.ch
          width: parent.width - face.inset * 2

          Entry { is: "ok"; text: words.t("lockedAt").arg(Qt.formatDateTime(new Date(root.since), "HH:mm")) }
          Entry {
            objectName: "fingerprintIndicator"
            visible: root.fingerprintConfigured && !root.fingerprintUnavailable
            is: "ok"
            text: words.t("finger")
          }
          Entry {
            objectName: "fingerprintUnavailableNotice"
            visible: root.fingerprintConfigured && root.fingerprintUnavailable
            is: "skip"
            text: Commons.I18n.t("lock.fingerprintUnavailable")
          }
          Entry {
            visible: !!root.facts && root.facts.battery
            is: "ok"
            text: visible ? words.t(root.facts.charging ? "charging" : "battery").arg(Commons.I18n.formatNumber(Math.round(root.facts.charge * 100)) + "%") : ""
          }
          Entry {
            visible: !!root.facts && root.facts.media !== ""
            is: "ok"
            label: false
            text: visible ? words.t("playing").arg(root.facts.media) : ""
          }

          Item { width: 1; height: Hud.cw }
          Dashes { width: parent.width; seed: 21; keep: 0.7 }
          Item { width: 1; height: Hud.cw }

          Item {
            width: parent.width
            height: Hud.row
            Line { id: userLabel; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; label: true; text: words.t("user") }
            Line { id: userMark; anchors.left: parent.left; anchors.leftMargin: prompt.label; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: Hud.dim }
            Line { anchors.left: userMark.right; anchors.leftMargin: Hud.cw; anchors.verticalCenter: parent.verticalCenter; text: Quickshell.env("USER") || ""; color: Hud.pale }
          }
          Item {
            id: prompt
            readonly property int label: Math.max(userLabel.implicitWidth, passwordLabel.implicitWidth) + Hud.cw
            width: parent.width
            height: Hud.row
            Line { id: passwordLabel; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; label: true; text: words.t("password") }
            Line { id: passwordMark; anchors.left: parent.left; anchors.leftMargin: prompt.label; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: Hud.hot }

            TextInput {
              id: passwordInput
              anchors.left: passwordMark.right
              anchors.leftMargin: Hud.cw
              anchors.right: marks.left
              anchors.rightMargin: Hud.cw
              height: parent.height
              verticalAlignment: TextInput.AlignVCenter
              horizontalAlignment: TextInput.AlignLeft
              activeFocusOnPress: true
              clip: true
              enabled: root.inputEnabled && !root.authenticatingPassword
              readOnly: root.authenticatingPassword
              echoMode: TextInput.Password
              passwordCharacter: "*"
              passwordMaskDelay: 0
              color: Hud.pale
              selectionColor: Hud.focus
              selectedTextColor: Hud.focusText
              font.family: Hud.family
              font.pixelSize: Hud.ch
              cursorDelegate: Caret {
                id: caret
                visible: passwordInput.activeFocus && !root.authenticatingPassword
                blinking: visible && root.awake
                Connections { target: passwordInput; function onTextChanged() { caret.solid() } }
              }

              onTextChanged: {
                if (!root.syncingPasswordText) root.passwordTextEdited(text)
                if (text.length > 0) {
                  root.wakeRequested()
                }
                if (text.length > 0 && root.failureMessage.length > 0) root.clearFailureRequested()
              }

              onAccepted: {
                var submitted = root.passwordText
                root.passwordTextEdited("")
                if (submitted.length > 0) root.submitPassword(submitted)
              }

              Keys.onPressed: function(event) {
                root.wakeRequested()
                if (event.isAutoRepeat && root.dropsAutoRepeat(event.key)) {
                  event.accepted = true
                  return
                }
                if (event.key === Qt.Key_Escape || (event.modifiers & Qt.ControlModifier && event.key === Qt.Key_U)) {
                  root.passwordTextEdited("")
                  event.accepted = true
                }
                if (event.key === Qt.Key_CapsLock) capsSoon.restart()
              }
            }

            Row {
              id: marks
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              spacing: Hud.cw
              TitleBox { visible: !!root.facts && root.facts.caps; text: words.t("capsLock") }
              Line { visible: !!root.facts && root.facts.layout !== "" && root.facts.firstLayout; text: visible ? root.facts.layout : ""; color: Hud.dim }
              TitleBox { visible: !!root.facts && root.facts.layout !== "" && !root.facts.firstLayout; text: visible ? root.facts.layout : "" }
            }
          }

          // Always there, so that an answer moves nothing.
          Entry {
            is: root.authenticatingPassword ? "busy" : root.errorState ? "failed" : ""
            color: Hud.pale
            text: root.authenticatingPassword ? words.t("checking")
              : !root.errorState ? ""
              : root.failedAttempts > 0 ? words.tn("wrong", root.failedAttempts).arg(Commons.I18n.formatNumber(root.failedAttempts)) : root.failureMessage
          }
          Item { width: 1; height: Hud.cw }
          Row {
            spacing: Hud.cw * 2
            KeyCap { key: "Enter"; does: words.t("unlock") }
            KeyCap { key: "Esc"; does: words.t("clear") }
          }
        }
      }
    }
  }

  // Hyprland says nothing when Caps Lock goes on or off, so ask it once the key has been handled.
  Timer { id: capsSoon; interval: 60; onTriggered: if (root.facts) root.facts.look() }
}
