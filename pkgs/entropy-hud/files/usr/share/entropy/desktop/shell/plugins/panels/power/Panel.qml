import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Services.UPower
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Ui
import "Model.js" as Model

Panel {
  id: root
  moduleName: "entropy.power"
  ipcTarget: "entropy.power"
  // manageIpc: false so this panel can own the single IpcHandler the target
  // permits — needed for the togglePercentage method below.
  manageIpc: false
  property var batteryInfo: ({})
  property var profiles: []
  property string activeProfile: ""
  property int profileIndex: 0
  property string activeChargeLimit: ""
  property string focusRow: "profile"
  property string chargeLimitError: ""
  property bool cursorActive: false
  readonly property var batteryService: bar && bar.shell && typeof bar.shell.firstPartyServiceFor === "function"
    ? bar.shell.firstPartyServiceFor("entropy.battery") : null
  readonly property bool showPercentage: setting("showPercentage", false) === true
  // With the percentage shown the button paints a text block wider than an
  // icon, so the open-panel mark takes the painted width instead of the
  // icon-sized fraction of the slot the fallback assumes.
  readonly property real openPanelIndicatorWidth: showPercentage && !button.vertical ? button.paintedContentWidth : 0
  readonly property bool batteryPresent: {
    var device = UPower.displayDevice
    return !!(device && device.isPresent)
  }
  readonly property bool chargeLimitSupported: root.batteryInfo.limit_supported === "1"
  readonly property bool chargeLimitEnabled: root.activeChargeLimit === "on" || root.activeChargeLimit === "once"
  readonly property real chargeLimitFraction: Model.chargeLimitFraction(root.batteryInfo)
  readonly property string chargeLimitLabel: Model.chargeLimitLabel(root.batteryInfo, Commons.I18n.t, Commons.I18n.formatNumber)
  readonly property bool showTopUpButton: root.chargeLimitSupported && root.chargeLimitEnabled
  readonly property bool toppingUpOnce: root.chargeLimitSupported && root.activeChargeLimit === "once"
  readonly property string sleepShort: Model.formatSleepShort(root.batteryInfo, Commons.I18n.formatNumber)
  readonly property string sleepTooltip: Model.formatSleepTooltip(root.batteryInfo, Commons.I18n.formatNumber)
  readonly property bool sleepLowS0ix: Model.isLowS0ix(root.batteryInfo)

  function upowerStates() {
    return {
      Charging: UPowerDeviceState.Charging,
      Discharging: UPowerDeviceState.Discharging,
      FullyCharged: UPowerDeviceState.FullyCharged,
      PendingCharge: UPowerDeviceState.PendingCharge
    }
  }

  property int sessionIndex: 0
  property string armed: ""
  property bool canSuspend: false
  readonly property var sessionActions: [
    { id: "lock", label: Commons.I18n.t("panels.lock"), command: ["entropy-system-lock"] },
    { id: "suspend", label: Commons.I18n.t("panels.suspend"), command: ["systemctl", "suspend"] },
    { id: "reboot", label: Commons.I18n.t("panels.restart"), command: ["entropy-system", "reboot"], twice: true },
    { id: "shutdown", label: Commons.I18n.t("panels.shutDown"), command: ["entropy-system", "shutdown"], twice: true }
  ].filter(function(action) { return action.id !== "suspend" || root.canSuspend })

  function runSession(index) {
    var action = sessionActions[index]
    if (!action) return
    if (action.twice && armed !== action.id) {
      armed = action.id
      return
    }
    armed = ""
    root.close()
    Quickshell.execDetached(action.command)
  }

  Process {
    id: suspendProc
    command: ["bash", "-c", "! entropy-toggle-enabled suspend-off && ! entropy-sleep-disabled"]
    onExited: function(exitCode) { root.canSuspend = exitCode === 0 }
  }

  // Up and down walk every row; left and right walk the profiles and the session actions.
  function moveCursor(dx, dy) {
    armed = ""
    if (dy !== 0) {
      var rows = []
      if (chargeLimitSupported) rows.push(["limit", 0])
      if (showTopUpButton) rows.push(["topup", 0])
      for (var i = 0; i < profiles.length; i++) rows.push(["profile", i])
      rows.push(["session", 0])
      var at = -1
      for (var j = 0; j < rows.length; j++)
        if (rows[j][0] === focusRow && (focusRow !== "profile" || rows[j][1] === profileIndex)) at = j
      var next = rows[Math.max(0, Math.min(rows.length - 1, at + (dy > 0 ? 1 : -1)))]
      focusRow = next[0]
      if (next[0] === "profile") profileIndex = next[1]
      return
    }
    if (focusRow === "profile") profileIndex = Model.selectProfileIndex(profileIndex, dx, profiles)
    if (focusRow === "session") sessionIndex = Model.selectProfileIndex(sessionIndex, dx, sessionActions)
  }

  function activateCursor() {
    if (focusRow === "session") {
      runSession(sessionIndex)
      return
    }
    if (focusRow === "limit" && chargeLimitSupported) {
      toggleChargeLimit()
      return
    }
    if (focusRow === "topup" && showTopUpButton) {
      toggleTopUpOnce()
      return
    }
    if (profileIndex < 0 || profileIndex >= profiles.length) return
    setProfile(profiles[profileIndex])
  }

  function batteryIcon() {
    var device = UPower.displayDevice
    return Model.batteryIcon(device, root.discharging, upowerStates(), root.chargeRateFresh, root.activeChargeLimit)
  }

  function modeLabel() {
    var device = UPower.displayDevice
    return Model.modeLabel(device, root.discharging, upowerStates(), Commons.I18n.t, root.chargeRateFresh, root.activeChargeLimit)
  }

  function profileIcon(name) {
    return Model.profileIcon(name)
  }

  readonly property bool fullyCharged: {
    var device = UPower.displayDevice
    return device && device.isPresent && device.state === UPowerDeviceState.FullyCharged && !root.chargeThresholdActive
  }
  readonly property bool discharging: {
    var device = UPower.displayDevice
    return !!(device && device.isPresent && UPower.onBattery)
  }
  // False from the moment external power arrives until the battery has had
  // time to report a charge rate measured with it. Some batteries refresh
  // the rate only every half minute, and until then it reads 0 W.
  property bool chargeRateFresh: true
  onDischargingChanged: {
    chargeRateFresh = discharging
    if (discharging) chargeRateSettle.stop()
    else chargeRateSettle.restart()
  }
  Timer {
    id: chargeRateSettle
    interval: 90000
    onTriggered: root.chargeRateFresh = true
  }
  readonly property bool chargeThresholdActive: {
    var device = UPower.displayDevice
    return Model.chargeThresholdActive(device, root.discharging, upowerStates(), root.chargeRateFresh, root.activeChargeLimit)
  }
  readonly property bool batteryFull: fullyCharged || (!root.discharging && batteryFraction >= 1)
  readonly property bool batteryFlowIdle: batteryFull || chargeThresholdActive

  // 0..1 charge level, used by the visual progress bar.
  readonly property real batteryFraction: {
    var d = UPower.displayDevice
    return Model.batteryFraction(d)
  }

  readonly property bool charging: {
    var d = UPower.displayDevice
    return d && d.isPresent && !UPower.onBattery && !root.batteryFlowIdle
  }

  readonly property color batteryFillColor: {
    return root.bar ? root.bar.foreground : Commons.Color.foreground
  }

  // The battery script's readings in the current language's digits; the
  // time field already comes translated, so it is shown as it arrives.
  function reading(raw) {
    return Model.localizeReading(raw, Commons.I18n.formatNumber).replace(/(\d)(Wh?)$/, "$1 $2")
  }

  readonly property string heroStatusText: {
    if (chargeThresholdActive && batteryInfo.threshold)
      return Commons.I18n.t("power.holdingAt").arg(root.reading(batteryInfo.threshold))
    if (fullyCharged) return Commons.I18n.t("power.fullyCharged")
    return modeLabel()
  }

  // The battery history chart, rebuilt from the battery service's tallies
  // only while the panel is open.
  property var usage: Model.usageChart(null, 0)

  function usageDuration(seconds) {
    var minutes = Math.round(seconds / 60)
    var h = Commons.I18n.formatNumber(Math.floor(minutes / 60))
    var m = Commons.I18n.formatNumber(minutes % 60)
    if (minutes < 60) return Commons.I18n.t("power.durationMinutes").arg(m)
    if (minutes % 60 === 0) return Commons.I18n.t("power.durationHours").arg(h)
    return Commons.I18n.t("power.durationHoursMinutes").arg(h).arg(m)
  }

  function usageTime(seconds) {
    return Qt.locale(Commons.I18n.formatLocale).toString(new Date(seconds * 1000), "HH:mm")
  }

  function profileName(profile) {
    switch (profile) {
      case PowerProfile.PowerSaver: return "power-saver"
      case PowerProfile.Performance: return "performance"
      default: return "balanced"
    }
  }

  property string deferredProfile: ""

  function syncActiveProfile(name, force) {
    if (!name) return
    if (!force && actionProc.running) {
      deferredProfile = name
      return
    }
    activeProfile = name
    if (opened && !cursorActive) {
      var idx = profiles.indexOf(activeProfile)
      if (idx >= 0) profileIndex = idx
    }
  }

  property bool batteryRefreshPending: false

  function refreshBatteryInfo() {
    if (!batteryPresent) return
    if (batteryProc.running) {
      batteryRefreshPending = true
      return
    }
    batteryRefreshPending = false
    batteryProc.running = true
  }

  function refresh() {
    if (!batteryPresent) return

    refreshBatteryInfo()
    usage = Model.usageChart(batteryService ? batteryService.usage : null, Math.floor(Date.now() / 1000))
    if (profiles.length === 0 && !profilesProc.running) profilesProc.running = true
  }

  function updateBatteryInfo(raw) {
    var next = Model.parseKeyValue(raw)
    // Keep last known good data if a refresh briefly returns nothing — happens
    // around AC plug/unplug events. Avoids the section collapsing mid-transition.
    if (Object.keys(next).length === 0) return
    batteryInfo = next
    if (!limitProc.running && next.limit_state) {
      activeChargeLimit = next.limit_state
    }
    if (next.limit_supported !== "1" && focusRow !== "profile") {
      focusRow = "profile"
    } else if (focusRow === "topup" && !chargeLimitEnabled) {
      focusRow = "limit"
    }
  }

  function updateProfiles(raw) {
    var parsed = Model.parseProfiles(raw, profileIndex)
    // Same guard as battery: preserve the last known profile list across
    // transient empty payloads so the buttons don't blink out.
    if (parsed.profiles.length === 0) return
    profiles = parsed.profiles
    activeProfile = parsed.activeProfile
    profileIndex = parsed.profileIndex
    if (opened && !cursorActive) {
      var idx = profiles.indexOf(activeProfile)
      if (idx >= 0) profileIndex = idx
    }
  }

  function setProfile(profile) {
    if (!profile || actionProc.running) return
    // Reflect the chosen profile immediately; on failure or daemon change, the
    // exit/reactive handlers reconcile back to the true active profile.
    deferredProfile = ""
    activeProfile = profile
    var idx = profiles.indexOf(profile)
    if (idx >= 0) profileIndex = idx
    actionProc.command = ["entropy-powerprofiles-set", root.discharging ? "battery" : "ac", profile]
    actionProc.running = true
  }

  function setChargeLimit(mode) {
    if (!mode || limitProc.running || !chargeLimitSupported) return
    chargeLimitError = ""
    activeChargeLimit = mode
    if (mode === "off" && focusRow === "topup") focusRow = "limit"
    limitProc.command = ["entropy-battery-limit", mode]
    limitProc.running = true
  }

  function toggleChargeLimit() {
    setChargeLimit(chargeLimitEnabled ? "off" : "on")
  }

  function toggleTopUpOnce() {
    setChargeLimit(toppingUpOnce ? "on" : "once")
  }

  function togglePercentage() {
    root.settings = Object.assign({}, root.settings, { showPercentage: !root.showPercentage })
    if (root.bar && root.bar.shell) root.bar.shell.updateEntryInline(root.moduleName, root.settings)
  }

  ShellIpc {
    target: "entropy.power"

    function open() { root.open() }
    function close() { root.close() }
    function show() { root.open() }
    function hide() { root.close() }
    function toggle() { root.toggle() }
    function togglePercentage() { root.togglePercentage() }
  }

  onOpenedChanged: {
    armed = ""
    if (opened) {
      if (!batteryPresent) {
        // Deferred: closing here writes the very property whose change
        // is being notified, which QML reports as a binding loop for
        // Panel.opened on every open attempt without a battery.
        Qt.callLater(function() { root.close() })
        return
      }

      if (batteryService && batteryService.activePowerProfile)
        syncActiveProfile(batteryService.activePowerProfile)
      chargeLimitError = ""
      refresh()
      var idx = profiles.indexOf(activeProfile)
      profileIndex = idx >= 0 ? idx : 0
      focusRow = "profile"
      sessionIndex = 0
      cursorActive = false
      suspendProc.running = true
    }
  }

  onBatteryPresentChanged: if (!batteryPresent) close()

  visible: batteryPresent
  implicitWidth: batteryPresent ? button.implicitWidth : 0
  implicitHeight: batteryPresent ? button.implicitHeight : 0

  Connections {
    target: PowerProfiles
    function onProfileChanged() { root.syncActiveProfile(root.profileName(PowerProfiles.profile)) }
  }

  Connections {
    target: root.batteryService
    function onActivePowerProfileChanged() {
      if (root.batteryService) root.syncActiveProfile(root.batteryService.activePowerProfile)
    }
    function onChargeLimitSignalsChanged() {
      if (root.opened) root.refresh()
      else root.refreshBatteryInfo()
    }
  }

  Process {
    id: batteryProc
    command: ["entropy-battery-status", "--shell"]
    stdout: StdioCollector { waitForEnd: true; onStreamFinished: root.updateBatteryInfo(text) }
    onExited: {
      if (root.batteryRefreshPending) Qt.callLater(root.refreshBatteryInfo)
    }
  }

  Process {
    id: profilesProc
    command: ["entropy-powerprofiles-list", "--active-state"]
    stdout: StdioCollector { waitForEnd: true; onStreamFinished: root.updateProfiles(text) }
  }

  Process {
    id: actionProc
    onExited: function(exitCode) {
      var deferred = root.deferredProfile
      root.deferredProfile = ""
      if (exitCode !== 0) {
        if (root.batteryService && root.batteryService.activePowerProfile)
          root.syncActiveProfile(root.batteryService.activePowerProfile, true)
        if (!profilesProc.running) profilesProc.running = true
      } else {
        if (deferred !== "") root.syncActiveProfile(deferred, true)
        if (root.batteryService) root.batteryService.refreshPowerProfile()
        else if (!profilesProc.running) profilesProc.running = true
      }
    }
  }

  Process {
    id: limitProc
    onExited: function(exitCode) {
      if (exitCode !== 0) {
        root.chargeLimitError = Commons.I18n.t("power.chargeLimitFailed")
      } else {
        root.chargeLimitError = ""
      }
      root.refreshBatteryInfo()
    }
  }

  Timer { interval: 5000; running: root.opened; repeat: true; onTriggered: root.refresh() }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.batteryIcon()
    labelText: root.showPercentage && !vertical ? Commons.I18n.formatNumber(Math.round(root.batteryFraction * 100)) + "%" : ""
    tooltipText: ""
    onPressed: function(b) {
      if (!root.batteryPresent) return
      if (b === Qt.RightButton) root.togglePercentage()
      else root.toggle()
    }
  }

  KeyboardPanel {
    id: panel
    anchorItem: button
    owner: root
    bar: root.bar
    open: root.opened && root.batteryPresent
    focusTarget: panel.loadedContent
    contentWidth: panel.fittedContentWidth(Hud.cw * 52 + panel.padding * 2)
    contentHeight: panel.fittedContentHeight(panel.loadedContentHeight)

    content: PanelKeyCatcher {
      id: keyCatcher
      anchors.fill: parent
      implicitHeight: column.implicitHeight + foot.height
      onMoveRequested: function(dx, dy) {
        if (!root.cursorActive) { root.cursorActive = true; return }
        root.moveCursor(dx, dy)
      }
      onActivateRequested: if (root.cursorActive) root.activateCursor()
      onCloseRequested: root.close()
      onTabRequested: function(direction) { root.switchPanel(direction) }

      // On a low screen the panel scrolls with the cursor.
      Flickable {
        id: view
        width: parent.width
        anchors.top: parent.top
        anchors.bottom: foot.top
        clip: true
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height
        function reveal() {
          var item = root.focusRow === "session" ? sessionBlock : root.focusRow === "profile" ? profileBlock : saver
          var top = item.y, bottom = item.y + item.height
          if (top < contentY) contentY = top
          else if (bottom > contentY + height) contentY = bottom - height
        }
        Connections {
          target: root
          function onFocusRowChanged() { Qt.callLater(view.reveal) }
          function onOpenedChanged() { view.contentY = 0 }
        }

      Column {
        id: column
        width: parent.width
        spacing: Hud.ch / 2

        // ---------- Hero: battery icon · state · percentage ----------
        PanelHero {
          width: parent.width
          title: Commons.I18n.t("power.battery")
          metaLabel: true
          meta: root.heroStatusText

          iconComponent: Text {
            textFormat: Text.PlainText
            text: root.batteryIcon()
            color: Hud.text
            width: Hud.ch * 2
            horizontalAlignment: Text.AlignHCenter
            font.family: root.bar.fontFamily
            font.pixelSize: Style.font.display
          }

          trailingControl: Line {
            text: root.reading(root.batteryInfo.percentage)
              || (root.batteryPresent ? Commons.I18n.formatNumber(Math.round(root.batteryFraction * 100)) + "%" : "-")
            color: Hud.pale
            font.pixelSize: Style.font.display
          }
        }

        // The charge in letters; "|" is where the charge limit stops it.
        Item {
          width: parent.width
          height: Hud.row
          Meter {
            id: charge
            anchors.verticalCenter: parent.verticalCenter
            cells: Math.floor(parent.width / Hud.cw) - 2
            value: root.batteryFraction
            fill: root.discharging && root.batteryFraction <= 0.15 ? Hud.bad : Hud.pale
          }
          Line {
            visible: root.chargeLimitFraction > 0 && root.activeChargeLimit === "on"
            anchors.verticalCenter: parent.verticalCenter
            x: Hud.cw * (1 + Math.min(charge.cells - 1, Math.round(charge.cells * root.chargeLimitFraction)))
            text: "|"
            color: Hud.hot
          }
        }

        // ---------- Stats (+ optional shallow-sleep warning) ----------
        // Visibility is intentionally only gated by "we've ever loaded data" so
        // the section never collapses mid-transition.
        Column {
          visible: root.batteryInfo.percentage !== undefined
          width: parent.width

          Grid {
            width: parent.width
            columns: 2
            columnSpacing: Hud.cw * 4

            Column {
              width: (column.width - Hud.cw * 4) / 2
              Fact { width: parent.width; label: Commons.I18n.t("power.batterySize"); value: root.reading(root.batteryInfo.size) }
              Fact {
                width: parent.width
                visible: !!root.batteryInfo.health
                label: Commons.I18n.t("power.batteryHealth")
                value: root.reading(root.batteryInfo.health)
              }
              Item {
                visible: root.sleepShort !== ""
                width: parent.width
                height: sleepPair.implicitHeight

                Fact {
                  id: sleepPair
                  width: parent.width
                  label: Commons.I18n.t("power.lastSleep")
                  value: root.sleepShort
                  valueColor: root.sleepLowS0ix ? Hud.bad : Hud.pale
                }

                MouseArea {
                  id: sleepMouse
                  anchors.fill: parent
                  hoverEnabled: true
                }

                PanelToolTip {
                  visible: root.sleepTooltip !== "" && sleepMouse.containsMouse
                  text: root.sleepTooltip
                  fontFamily: root.bar.fontFamily
                }
              }
            }

            Column {
              width: (column.width - Hud.cw * 4) / 2
              Fact {
                width: parent.width
                label: root.chargeThresholdActive ? Commons.I18n.t("power.chargeLimit") : (root.discharging ? Commons.I18n.t("power.timeLeft") : Commons.I18n.t("power.timeToFull"))
                value: root.chargeThresholdActive ? (root.reading(root.batteryInfo.threshold) || "-") : (root.batteryFlowIdle ? "-" : (root.batteryInfo.time || "-"))
              }
              Fact {
                width: parent.width
                label: root.chargeThresholdActive ? Commons.I18n.t("power.batteryState") : (root.discharging ? Commons.I18n.t("power.discharging") : Commons.I18n.t("power.charging"))
                value: root.chargeThresholdActive ? Commons.I18n.t("power.holding") : (root.batteryFull ? "-" : root.reading(root.batteryInfo.rate))
              }
            }
          }

          Line {
            visible: root.sleepLowS0ix
            width: parent.width
            label: true
            color: Hud.bad
            text: "! " + Commons.I18n.t("power.shallowSleep").arg(root.reading(root.batteryInfo.sleep_s0ix))
          }
        }

        // ---------- Last 24 hours: level, external power, screen-on time ----------
        PanelSeparator {
          foreground: root.bar.foreground
        }

        Column {
          id: usageSection
          width: parent.width

          readonly property int hoveredIndex: chartMouse.containsMouse
            ? Math.max(0, Math.min(23, Math.floor(chartMouse.mouseX / usageChart.slot))) : -1
          readonly property var hovered: hoveredIndex >= 0 ? root.usage.columns[hoveredIndex] : null

          Item {
            width: parent.width
            height: Hud.row
            PanelSectionHeader {
              text: Commons.I18n.t("power.batteryHistory")
              foreground: root.bar.foreground
              fontFamily: root.bar.fontFamily
              anchors.verticalCenter: parent.verticalCenter
            }
          }

          // One column per hour, two cells wide, oldest first: the level as a
          // bar (faint where it is only the line between two readings) over a
          // strip for the part of the hour on external power.
          Item {
            id: usageChart
            x: Hud.cw * 2
            width: slot * 24
            implicitHeight: levelHeight + 4 + stripHeight

            readonly property int slot: Hud.cw * 2
            readonly property int levelHeight: Hud.ch * 3
            readonly property int stripHeight: 4

            Repeater {
              model: root.usage.columns

              Item {
                id: hourColumn
                required property var modelData
                required property int index

                x: index * usageChart.slot
                width: usageChart.slot - 4
                height: usageChart.implicitHeight

                Rectangle {
                  visible: usageSection.hoveredIndex === hourColumn.index
                  x: -2
                  width: usageChart.slot
                  height: parent.height
                  color: Hud.faint
                }

                Rectangle {
                  visible: hourColumn.modelData.level >= 0
                  width: parent.width
                  height: Math.max(2, Math.round(usageChart.levelHeight * hourColumn.modelData.level / 200) * 2)
                  y: usageChart.levelHeight - height
                  color: hourColumn.modelData.measured ? Hud.text : Hud.faint
                }

                Rectangle {
                  y: usageChart.implicitHeight - height
                  width: parent.width
                  height: usageChart.stripHeight
                  color: Hud.well

                  Rectangle {
                    width: Math.round(parent.width * hourColumn.modelData.plugged / 7200) * 2
                    height: parent.height
                    color: Hud.pale
                  }
                }
              }
            }

            MouseArea {
              id: chartMouse
              anchors.fill: parent
              hoverEnabled: true
            }

            // Follows the hovered hour: its time and the level's change over it.
            PanelToolTip {
              visible: usageSection.hovered !== null
              delay: 0
              fontFamily: root.bar.fontFamily
              x: Math.max(0, Math.min(usageChart.width - width, (usageSection.hoveredIndex + 0.5) * usageChart.slot - width / 2))
              y: -height - Hud.ch / 2
              text: {
                var hour = usageSection.hovered
                if (!hour) return ""
                var from = root.usageTime(hour.start)
                var to = root.usageTime(hour.start + 3600)
                // A single-digit change keeps a decimal, unless that decimal is zero.
                var change = Math.abs(hour.change) < 9.95 ? Math.round(hour.change * 10) / 10 : Math.round(hour.change)
                if (hour.level < 0 || change === 0) return Commons.I18n.t("power.usageHourEmpty").arg(from).arg(to)
                return (change > 0 ? Commons.I18n.t("power.usageHourGained") : Commons.I18n.t("power.usageHourUsed"))
                  .arg(from).arg(to).arg(Commons.I18n.formatNumber(Math.abs(change), change % 1 === 0 ? 0 : 1) + "%")
              }
            }
          }

          Item { width: 1; height: Hud.ch / 2 }

          Fact { width: parent.width; label: Commons.I18n.t("power.screenOn"); value: root.usageDuration(root.usage.screen) }
          Fact { width: parent.width; label: Commons.I18n.t("power.batteryUsed"); value: Commons.I18n.formatNumber(Math.round(root.usage.used)) + "%" }
        }

        // ---------- Battery saver: charge limit (+ one-time top-up) ----------
        Column {
          id: saver
          visible: root.chargeLimitSupported
          width: parent.width

          PanelSeparator { foreground: root.bar.foreground }

          Item {
            width: parent.width
            height: Hud.row + Hud.ch / 2
            PanelSectionHeader {
              text: Commons.I18n.t("power.batterySaver")
              foreground: root.bar.foreground
              fontFamily: root.bar.fontFamily
              anchors.verticalCenter: parent.verticalCenter
            }
          }

          Choice {
            text: root.chargeLimitLabel
            mark: root.chargeLimitEnabled
            value: limitProc.running ? "..." : ""
            lit: root.cursorActive && root.focusRow === "limit"
            onPointed: { root.cursorActive = true; root.focusRow = "limit" }
            onClicked: root.toggleChargeLimit()
          }

          Choice {
            visible: root.showTopUpButton
            text: Commons.I18n.t("power.topUpOnce")
            mark: root.toppingUpOnce
            lit: root.cursorActive && root.focusRow === "topup"
            onPointed: { root.cursorActive = true; root.focusRow = "topup" }
            onClicked: root.toggleTopUpOnce()
          }

          Line {
            visible: root.chargeLimitError !== ""
            x: Hud.cw * 2
            width: parent.width - x
            label: true
            color: Hud.bad
            text: root.chargeLimitError
          }
        }

        // ---------- Power profile ----------
        Column {
          id: profileBlock
          width: parent.width

          PanelSeparator { foreground: root.bar.foreground }

          Item {
            width: parent.width
            height: Hud.row + Hud.ch / 2
            PanelSectionHeader {
              text: Commons.I18n.t("power.powerProfile")
              foreground: root.bar.foreground
              fontFamily: root.bar.fontFamily
              anchors.verticalCenter: parent.verticalCenter
            }
          }

          Repeater {
            model: root.profiles
            Choice {
              required property var modelData
              required property int index
              text: Model.profileLabel(modelData, Commons.I18n.t)
              mark: root.activeProfile === modelData
              lit: root.cursorActive && root.focusRow === "profile" && root.profileIndex === index
              onPointed: { root.cursorActive = true; root.focusRow = "profile"; root.profileIndex = index }
              onClicked: root.setProfile(modelData)
            }
          }
        }

        // ---------- Session ----------
        Column {
          id: sessionBlock
          width: parent.width

          PanelSeparator { foreground: root.bar.foreground }

          Item {
            width: parent.width
            height: Hud.row + Hud.ch / 2
            PanelSectionHeader {
              text: Commons.I18n.t("panels.session")
              foreground: root.bar.foreground
              fontFamily: root.bar.fontFamily
              anchors.verticalCenter: parent.verticalCenter
            }
          }

          Flow {
            width: parent.width
            spacing: Hud.cw

            Repeater {
              model: root.sessionActions
              Button {
                required property var modelData
                required property int index
                text: root.armed === modelData.id ? Commons.I18n.t("panels.again").arg(modelData.label) : modelData.label
                bordered: true
                active: root.armed === modelData.id
                foreground: root.bar.foreground
                fontFamily: root.bar.fontFamily
                hasCursor: root.cursorActive && root.focusRow === "session" && root.sessionIndex === index
                onClicked: { root.sessionIndex = index; root.runSession(index) }
                onHovered: function(h) {
                  if (!h) return
                  if (root.sessionIndex !== index) root.armed = ""
                  root.cursorActive = true
                  root.focusRow = "session"
                  root.sessionIndex = index
                }
              }
            }
          }
        }
      }
      }

      Item {
        id: foot
        anchors.bottom: parent.bottom
        width: parent.width
        height: keys.height + Hud.ch

        Flow {
          id: keys
          anchors.bottom: parent.bottom
          width: parent.width
          spacing: Hud.cw * 2
          KeyCap { key: "enter"; does: Commons.I18n.t("panels.pick"); onClicked: if (root.cursorActive) root.activateCursor() }
          KeyCap { key: "esc"; does: Commons.I18n.t("panels.close"); onClicked: root.close() }
        }
      }
    }
  }
}
