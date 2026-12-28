import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Services.Polkit
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Ui
import "PolkitModel.js" as PolkitModel

// The desktop goes dark under a faint dump, and a scrap asks for the password: who wants what, the account, the prompt.
// What is asked, answered and kept secret is as it was.
Item {
  id: root

  // Set immediately on polkit auth success or cancel so the overlay drops its
  // exclusive keyboard focus and pointer grab without waiting for polkitd to
  // finish tearing down the D-Bus flow.
  property bool dismissed: false
  property bool submitted: false
  property string currentMessage: ""
  // What a command asked its next prompt to say, as it knows what it's for
  // and pkexec names only the program: one prompt, for that program, within
  // a minute. Taken by the prompt it fits, which keeps it as currentLabel.
  property var expected: null
  property string currentLabel: ""
  // The coding agent a prompt comes from ({ mark, name, light }), whose icon
  // in the agents plugin takes the padlock's place. Looked up per prompt, and
  // the padlock waits for the answer so it doesn't flash before the mark.
  property var currentAgent: null
  property bool requesterPending: false
  property int requestSerial: 0
  readonly property url agentMarkSource: {
    if (!currentAgent) return ""
    var suffix = currentAgent.light && Util.luminance(Hud.box) >= 0.5 ? "-light.svg" : ".svg"
    return Qt.resolvedUrl("../agents/assets/" + currentAgent.mark + suffix)
  }
  property string currentPrompt: ""
  property string currentSupplementary: ""
  property bool responseRequired: false
  property bool responseVisible: false
  property bool failed: false
  property bool errorFlash: false
  // pam_fprintd appears in the polkit PAM stack (a sensor is enrolled).
  property bool fingerprintConfigured: false
  // Lid shut right now — the reader is physically unreachable, so we fall back
  // to the password even when a sensor is enrolled. Refreshed per request.
  property bool laptopClosed: false
  // Wrong answers to this request so far.
  property int tries: 0
  // The encrypted drive being asked for (entropy-drive-unlock), not polkit:
  // the card unlocks it with the password itself, so a wrong one is asked again.
  property string driveDevice: ""
  property string driveLabel: ""
  // Drives waiting their turn, as { device, label }: one card at a time.
  property var driveQueue: []

  readonly property bool dialogVisible: (polkitAgent.isActive && !dismissed) || driveDevice !== ""

  // We show one method at a time. Fingerprint owns the dialog while PAM is
  // waiting on the reader (lid open, sensor enrolled); the moment PAM asks for
  // a password — including immediately when the lid is shut and the clamshell
  // gate skips pam_fprintd — we switch to the password field instead.
  readonly property bool fingerprintMode: fingerprintConfigured && !laptopClosed && dialogVisible && !responseRequired && !submitted && !errorFlash

  // A pkexec prompt always shows what it runs on a dimmer second line under
  // either the caller's reason or the default authorization heading.
  function authorizationLabel(message) {
    var label = PolkitModel.singleLine(currentLabel)
    if (label !== "") return label
    var text = message ? PolkitModel.authorizationLabel(message, I18n.t, currentAgent ? currentAgent.name : "") : ""
    return text !== "" ? text : I18n.t("polkit.authenticationNeeded")
  }

  // The command a pkexec prompt runs, shown on the second line under the heading.
  readonly property string labelProgram: PolkitModel.singleLine(PolkitModel.promptProgram(currentMessage))

  // The same heading as one line of the log: who wants what, as whom. A label the command brought itself stays.
  readonly property bool plainCommand: labelProgram !== "" && PolkitModel.singleLine(currentLabel) === ""
  readonly property string heading: {
    if (driveDevice !== "") return words.t("unlockDrive").replace("%1", function() { return PolkitModel.singleLine(driveLabel) || driveDevice })
    if (!plainCommand) return authorizationLabel(currentMessage)
    var user = currentMessage.match(/ as user ([^\s'`]+)[^'`]*$/i)
    var as = user ? user[1] : "root"
    return currentAgent ? words.t("agentRuns").replace("%1", function() { return currentAgent.name }).replace("%2", function() { return as })
                        : words.t("runs").replace("%1", function() { return as })
  }
  // Under it the command, the drive, or the name of the action.
  readonly property string subject: driveDevice !== "" ? driveDevice : labelProgram !== "" ? labelProgram : String(polkitAgent.flow ? polkitAgent.flow.actionId || "" : "")
  readonly property string account: {
    var who = driveDevice === "" && polkitAgent.flow ? polkitAgent.flow.selectedIdentity : null
    return who ? String(who.string || who.displayName || "") : ""
  }
  // PAM may ask for something else, a code or a PIN, and says so.
  readonly property string asked: {
    var prompt = PolkitModel.singleLine(currentPrompt).replace(/\s*:$/, "")
    return driveDevice !== "" || prompt === "" || /^password\b/i.test(prompt) ? words.t("password") : prompt
  }
  Commons.Translations { id: words; directory: Qt.resolvedUrl("i18n") }

  ShellIpc {
    target: "entropy.polkit"
    function expect(program: string, label: string): string {
      root.expected = { program: program, label: label, until: Date.now() + 60000 }
      return "ok"
    }
    function unlockDrive(device: string, label: string): string {
      root.queueDrive(device, label)
      return "ok"
    }
  }

  function loadPamConfig(raw) {
    fingerprintConfigured = PolkitModel.fingerprintConfiguredFromPamConfig(raw)
  }

  function refreshLidState() {
    if (!laptopClosedProc.running) laptopClosedProc.running = true
  }

  function clearRequester() {
    currentAgent = null
    requesterPending = false
    requesterTimeout.stop()
    // A lookup still running is for a prompt that's gone, not for what comes
    // next, a drive's card included.
    requestSerial++
  }

  function resetSnapshot() {
    currentMessage = ""
    currentLabel = ""
    clearRequester()
    currentPrompt = ""
    currentSupplementary = ""
    responseRequired = false
    responseVisible = false
    failed = false
    errorFlash = false
    tries = 0
    submitted = false
    passwordInput.text = ""
  }

  function syncFromFlow() {
    var flow = polkitAgent.flow
    if (!flow) return

    currentMessage = String(flow.message || "")
    currentPrompt = String(flow.inputPrompt || "")
    currentSupplementary = String(flow.supplementaryMessage || "")
    responseRequired = !!flow.isResponseRequired
    responseVisible = !!flow.responseVisible
    failed = !!flow.failed

    if (responseRequired) submitted = false
  }

  function queueDrive(device, label) {
    if (device === driveDevice || driveQueue.some(function(d) { return d.device === device })) return
    driveQueue = driveQueue.concat([{ device: device, label: label }])
    nextDrive()
  }

  function nextDrive() {
    if (driveDevice !== "" || (polkitAgent.isActive && !dismissed) || driveQueue.length === 0) return
    var next = driveQueue[0]
    driveQueue = driveQueue.slice(1)
    beginDrive(next.device, next.label)
  }

  function beginDrive(device, label) {
    resetSnapshot()
    driveDevice = device
    driveLabel = label
    currentLabel = I18n.t("polkit.unlockDrive").replace("%1", label)
    responseRequired = true
    Qt.callLater(refocus)
  }

  function driveChecked(device, exitCode, error) {
    if (exitCode === 0) driveQueue = driveQueue.filter(function(d) { return d.device !== device })
    // An answer for a drive no longer asked for (cancelled, or set aside for polkit).
    if (device !== driveDevice) return
    if (exitCode !== 0 && /Incorrect passphrase|No passphrase/.test(error)) {
      triggerFailureFeedback()
      return
    }
    if (exitCode !== 0) console.warn("entropy drive unlock failed: " + error.trim())
    driveDevice = ""
    resetSnapshot()
    nextDrive()
  }

  function beginFlow() {
    // Polkit's own request takes the card; a drive being asked for waits first in line.
    if (driveDevice !== "") {
      driveQueue = [{ device: driveDevice, label: driveLabel }].concat(driveQueue)
      driveDevice = ""
    }
    // A new request starts fresh even if the previous flow is still tearing down.
    dismissed = false
    submitted = false
    passwordInput.text = ""
    refreshLidState()
    syncFromFlow()
    // Each request takes the label it was expected with, or none, so one
    // arriving while the last dialog closes doesn't keep the last label. It is
    // taken here and not in syncFromFlow, which runs first: Quickshell sets the
    // flow, and with it isActive, before it says the request started.
    currentLabel = PolkitModel.expectedLabel(currentMessage, expected, Date.now())
    if (currentLabel !== "") expected = null
    findRequester()
    Qt.callLater(refocus)
  }

  // Only a pkexec prompt names the command line its process can be found by.
  // A lookup that hangs gives the padlock back after a second.
  function findRequester() {
    clearRequester()
    requesterPending = PolkitModel.promptProgram(currentMessage) !== ""
    if (!requesterPending) return
    requesterTimeout.restart()
    lookUpRequester()
  }

  // One lookup runs at a time: a prompt that starts while the last one's
  // still runs gets its own when that ends.
  function lookUpRequester() {
    if (requesterProc.running) return
    requesterProc.forSerial = requestSerial
    requesterProc.command = ["python3", Quickshell.env("ENTROPY_PATH") + "/shell/plugins/polkit/requester.py", PolkitModel.promptProgram(currentMessage)]
    requesterProc.running = true
  }

  function dismissPolkit() {
    dismissed = true
    // A queued drive may already have taken the card if cancelRequest() ran first.
    if (driveDevice === "") {
      resetSnapshot()
      nextDrive()
    }
  }

  function refocus() {
    if (!dialogVisible) return
    // In fingerprint mode there is no field to type into — park focus on the
    // key catcher so Escape still cancels; otherwise focus the password field.
    if (fingerprintMode) keyCatcher.forceActiveFocus()
    else passwordInput.forceActiveFocus()
  }

  function submitResponse() {
    if (driveDevice !== "") {
      if (submitted) return
      submitted = true
      errorFlash = false
      driveUnlock.secret = passwordInput.text
      driveUnlock.device = driveDevice
      driveUnlock.command = ["udisksctl", "unlock", "--no-user-interaction", "--block-device", driveDevice, "--key-file", "/dev/stdin"]
      driveUnlock.stdinEnabled = true
      driveUnlock.running = true
      passwordInput.text = ""
      keyCatcher.forceActiveFocus()
      return
    }
    var flow = polkitAgent.flow
    if (!flow || !flow.isResponseRequired) return
    submitted = true
    errorFlash = false
    flow.submit(passwordInput.text)
    passwordInput.text = ""
    keyCatcher.forceActiveFocus()
  }

  function cancelRequest() {
    var flow = polkitAgent.flow
    var hadDrive = driveDevice !== ""
    driveDevice = ""
    if (!hadDrive && polkitAgent.isActive) dismissed = true
    resetSnapshot()
    if (!hadDrive && flow) flow.cancelAuthenticationRequest()
    nextDrive()
  }

  function triggerFailureFeedback() {
    submitted = false
    errorFlash = true
    tries++
    passwordInput.text = ""
    errorTimer.restart()
    card.slip(true)
    if (dump.item) dump.item.slip(4)
    Qt.callLater(refocus)
  }

  Timer {
    id: errorTimer
    interval: 1200
    repeat: false
    onTriggered: root.errorFlash = false
  }

  FileView {
    path: "/etc/pam.d/polkit-1"
    watchChanges: true
    printErrors: false
    onLoaded: root.loadPamConfig(text())
    onLoadFailed: root.fingerprintConfigured = false
    onFileChanged: reload()
  }

  Process {
    id: requesterProc
    property int forSerial: 0
    stdout: StdioCollector { id: requesterOut; waitForEnd: true }
    onExited: {
      if (forSerial === root.requestSerial) {
        requesterTimeout.stop()
        if (root.dialogVisible) root.currentAgent = PolkitModel.parseRequester(requesterOut.text)
        root.requesterPending = false
      } else if (root.requesterPending) {
        Qt.callLater(root.lookUpRequester)
      }
    }
  }

  Timer {
    id: requesterTimeout
    interval: 1000
    repeat: false
    onTriggered: {
      root.requestSerial++
      root.requesterPending = false
    }
  }

  Process {
    id: laptopClosedProc
    command: ["bash", "-c", "entropy-hw-laptop-closed && echo closed || echo open"]
    stdout: StdioCollector { id: laptopClosedOut; waitForEnd: true }
    onExited: root.laptopClosed = String(laptopClosedOut.text || "").trim() === "closed"
  }

  // The password goes over stdin, never argv, and closing stdin ends it.
  Process {
    id: driveUnlock
    property string secret: ""
    property string device: ""
    stderr: StdioCollector { id: driveUnlockError; waitForEnd: true }
    onStarted: {
      write(secret)
      secret = ""
      stdinEnabled = false
    }
    onExited: function(exitCode) { root.driveChecked(device, exitCode, String(driveUnlockError.text || "")) }
  }

  PolkitAgent {
    id: polkitAgent
    path: "/org/entropy/PolkitAgent"

    onAuthenticationRequestStarted: root.beginFlow()
    onIsActiveChanged: {
      if (isActive) root.syncFromFlow()
      else {
        root.dismissed = false
        if (root.driveDevice === "") {
          root.resetSnapshot()
          root.nextDrive()
        }
      }
    }
    onIsRegisteredChanged: {
      if (isRegistered) console.log("entropy polkit agent registered")
      else console.warn("entropy polkit agent is not registered; another agent may be running")
    }
  }

  Connections {
    target: polkitAgent.flow

    function onIsResponseRequiredChanged() {
      root.syncFromFlow()
      if (!polkitAgent.flow || !polkitAgent.flow.isResponseRequired) passwordInput.text = ""
      Qt.callLater(root.refocus)
    }

    function onInputPromptChanged() { root.syncFromFlow() }
    function onResponseVisibleChanged() { root.syncFromFlow() }
    function onSupplementaryMessageChanged() { root.syncFromFlow() }
    function onFailedChanged() { root.syncFromFlow() }

    function onAuthenticationFailed() {
      root.syncFromFlow()
      root.triggerFailureFeedback()
    }

    function onAuthenticationSucceeded() {
      root.dismissPolkit()
    }

    function onAuthenticationRequestCancelled() {
      root.dismissPolkit()
    }
  }

  PanelWindow {
    id: panel
    // Right-to-left languages read this window mirrored.
    Binding { target: panel.contentItem; property: "LayoutMirroring.enabled"; value: Commons.I18n.rightToLeft }
    Binding { target: panel.contentItem; property: "LayoutMirroring.childrenInherit"; value: true }

    visible: root.dialogVisible
    anchors { top: true; bottom: true; left: true; right: true }
    color: "transparent"
    WlrLayershell.namespace: "entropy-polkit"
    WlrLayershell.layer: WlrLayer.Overlay
    WlrLayershell.keyboardFocus: WlrKeyboardFocus.Exclusive
    exclusionMode: ExclusionMode.Ignore

    // Made for as long as somebody is asked.
    Loader {
      id: dump
      anchors.fill: parent
      active: root.dialogVisible
      sourceComponent: Dump { light: 0.5; shade: 0.86 }
    }

    MouseArea {
      anchors.fill: parent
      onClicked: root.refocus()
    }

    Scrap {
      id: card
      readonly property int inset: Hud.cw * 2
      // On the grid of the dump, so that its edges cut no byte in half.
      readonly property int step: Hud.cw * 3
      shown: root.dialogVisible
      seed: 13
      width: step * Math.min(24, Math.floor((panel.width - inset) / step))
      height: Hud.ch * Math.ceil((rows.y + rows.height) / Hud.ch + 1)
      x: step * Math.round((panel.width - width) / 2 / step)
      y: Hud.ch * Math.round((panel.height - height) / 2 / Hud.ch)

      MouseArea { anchors.fill: parent; onClicked: root.refocus() }

      Item {
        id: keyCatcher
        anchors.fill: parent
        focus: true

        Keys.priority: Keys.BeforeItem
        Keys.onPressed: function(event) {
          if (event.key === Qt.Key_Escape) {
            root.cancelRequest()
            event.accepted = true
          } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            if (root.responseRequired) root.submitResponse()
            event.accepted = true
          }
        }
      }

      Column {
        id: rows
        x: card.inset
        y: Hud.ch * 2
        width: parent.width - card.inset * 2

        Item {
          width: parent.width
          height: Math.max(Hud.ch * 2, heading.implicitHeight + (subject.visible ? subject.implicitHeight : 0))
          Line {
            id: heading
            // Waits for the agent with the mark when its line names it, unless a
            // label is already known.
            visible: !root.requesterPending || !root.plainCommand
            width: parent.width - (agentMark.visible ? agentMark.width + Hud.cw : 0)
            text: root.heading
            color: Hud.pale
            wrapMode: Text.Wrap
            maximumLineCount: 3
          }
          Line {
            id: subject
            visible: text !== ""
            y: heading.implicitHeight
            width: heading.width
            text: root.subject
            color: Hud.dim
            wrapMode: Text.WrapAnywhere
            maximumLineCount: 4
          }
          // The coding agent the prompt comes from.
          MonoIcon {
            id: agentMark
            visible: source != "" && status === Image.Ready
            anchors.right: parent.right
            y: (Hud.ch * 2 - height) / 2
            size: Hud.ch * 2 + 8
            source: root.agentMarkSource
          }
        }

        Item { width: 1; height: Hud.cw }
        Dashes { width: parent.width; seed: 21; keep: 0.7 }
        Item { width: 1; height: Hud.cw }

        Item {
          visible: root.account !== ""
          width: parent.width
          height: Hud.row
          Line { id: userLabel; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; label: true; text: words.t("user") }
          Line { id: userMark; anchors.left: parent.left; anchors.leftMargin: prompt.label; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: Hud.dim }
          Line { anchors.left: userMark.right; anchors.leftMargin: Hud.cw; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: root.account; color: Hud.pale }
        }

        // One method at a time: the reader has the line to itself until PAM asks for the password.
        Row {
          visible: root.fingerprintMode
          height: Hud.row
          spacing: Hud.cw
          Status { is: "busy"; anchors.verticalCenter: parent.verticalCenter }
          Line { label: true; color: Hud.pale; anchors.verticalCenter: parent.verticalCenter; text: words.t("touch") }
        }
        Item {
          id: prompt
          readonly property int label: Math.max(userLabel.implicitWidth, passwordLabel.implicitWidth) + Hud.cw
          visible: !root.fingerprintMode
          width: parent.width
          height: Hud.row
          Line { id: passwordLabel; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; label: true; text: root.asked }
          Line { id: passwordMark; anchors.left: parent.left; anchors.leftMargin: prompt.label; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: Hud.hot }

          TextInput {
            id: passwordInput
            anchors.left: passwordMark.right
            anchors.leftMargin: Hud.cw
            anchors.right: marks.left
            anchors.rightMargin: Hud.cw
            height: parent.height
            verticalAlignment: TextInput.AlignVCenter
            activeFocusOnPress: true
            selectByMouse: true
            clip: true
            selectionColor: Hud.focus
            selectedTextColor: Hud.focusText
            font.family: Hud.family
            font.pixelSize: Hud.ch
            echoMode: root.responseVisible ? TextInput.Normal : TextInput.Password
            passwordCharacter: "*"
            color: Hud.pale
            readOnly: root.submitted
            enabled: root.dialogVisible
            cursorDelegate: Caret {
              id: caret
              visible: passwordInput.activeFocus && !root.submitted
              Connections { target: passwordInput; function onTextChanged() { caret.solid() } }
            }
            onAccepted: root.submitResponse()
            Keys.onPressed: function(event) {
              if (event.key === Qt.Key_Escape) {
                root.cancelRequest()
                event.accepted = true
              }
              if (event.key === Qt.Key_CapsLock) capsSoon.restart()
            }

            HoverHandler {
              enabled: !passwordInput.readOnly
              cursorShape: Qt.IBeamCursor
            }
          }

          Loader {
            id: marks
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            active: root.dialogVisible
            source: "Marks.qml"
            onLoaded: item.capsLock = words.t("capsLock")
          }
          // Hyprland says nothing when Caps Lock goes on or off, so ask it once the key has been handled.
          Timer { id: capsSoon; interval: 60; onTriggered: if (marks.item) marks.item.look() }
        }

        // Always there, so that an answer moves nothing.
        Row {
          readonly property bool wrong: !root.submitted && root.tries > 0 && passwordInput.text === ""
          height: Hud.row
          spacing: Hud.cw
          Status { is: root.submitted ? "busy" : parent.wrong ? "failed" : ""; anchors.verticalCenter: parent.verticalCenter }
          Line {
            anchors.verticalCenter: parent.verticalCenter
            width: rows.width - Hud.cw * 9
            label: root.submitted || root.currentSupplementary === ""
            color: Hud.pale
            // What PAM has to say, a locked account for example, says more than our own line.
            text: root.submitted ? words.t("checking") : !parent.wrong ? ""
                : root.currentSupplementary !== "" ? PolkitModel.singleLine(root.currentSupplementary)
                : words.tn("wrong", root.tries).arg(I18n.formatNumber(root.tries))
          }
        }
        Item { width: 1; height: Hud.cw }
        Row {
          spacing: Hud.cw * 2
          KeyCap { live: true; visible: !root.fingerprintMode; key: "Enter"; does: words.t(root.driveDevice !== "" ? "unlock" : "allow"); onClicked: if (root.responseRequired) root.submitResponse() }
          KeyCap { live: true; key: "Esc"; does: words.t(root.driveDevice !== "" ? "cancel" : "refuse"); onClicked: root.cancelRequest() }
        }
      }
    }

    // Beside the scrap and not in it: it stays whole while the scrap tears.
    TitleBox {
      x: card.x + card.inset
      y: card.y - Hud.ch
      times: 2
      text: words.t(root.fingerprintMode ? "fingerprint" : "password")
    }
  }
}
