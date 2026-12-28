import QtQuick
import QtQuick.Controls
import Quickshell
import Quickshell.Io
import qs.Ui
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import "Model.js" as Model

Panel {
  id: root
  moduleName: "entropy.monitor"
  ipcTarget: "entropy.monitor"
  manageIpc: false

  // manageIpc: false so this panel can own the single IpcHandler the target
  // permits — needed for the brightness + state methods below.
  // brightnessPercent and brightnessAvailable are the focused display's, which
  // the bar icon's wheel follows; each display's own level lives in
  // brightnessLevels.
  property int brightnessPercent: 0
  property bool brightnessAvailable: false
  property var brightnessLevels: ({})
  property string pendingBrightnessMonitor: ""
  property int pendingBrightnessPercent: 0
  property bool brightnessSetQueued: false
  // Sets that have ended, and how many had when the running state read
  // started. A read from before the last one still has the level it replaced.
  property int setsDone: 0
  property int readAfterSets: 0
  property string internalMonitor: ""
  property string externalMonitor: ""
  property string focusedMonitor: ""
  property bool internalEnabled: false
  // Entropy's mirror toggle is on, so Extend can turn it back off.
  property bool mirrorManaged: false
  property string monitorScale: ""
  property string displaysJson: ""
  property var displays: []

  // The display the panel is showing. Each open starts on the focused one.
  property string selectedName: ""

  // Carry sub-notch touchpad deltas between wheel events.
  property real wheelAccumulator: 0

  // Cursor model shared by keyboard and mouse. Sections, top to bottom:
  //   "displays"   - the display picker in the hero; h/l shows the next one.
  //                  Only present with more than one display.
  //   "brightness" - the shown display's brightness slider, selectedIndex = -1
  //                  sentinel (mirrors Audio's slider rows); only present when
  //                  its brightness can be controlled.
  //   "textsize"   - single slider row, the same -1 sentinel; one size for
  //                  every display.
  //   "scale"      - the shown display's scale presets.
  //   "resolution" - the resolutions it advertises, when it has more than one
  //                  to offer.
  //   "refresh"    - the refresh rates its resolution offers, when one is
  //                  faster than 60Hz.
  //   "mirror"     - Mirror or Extend, when there's a built-in display and an
  //                  external one to mirror it on.
  //   "layout"     - the arrangement of the displays; ctrl+h/j/k/l places
  //                  the shown one left of, below, above or right of the rest.
  // Every section is one row: j/k steps between them, h/l moves a slider or
  // walks a row of pills, identical to bluetooth's header. r opens the shown
  // display's rotate menu from anywhere, which j/k and Enter then walk.
  // Mouse hover on a target updates root state via the components' `hovered`
  // signal so keyboard cursor and pointer share one highlight.
  readonly property var scalePresets: ["1", "1.25", "1.6", "2", "3", "4"]
  // One entry per display that's on, in Hyprland's order, with the scales its
  // mode can reach and the resolutions it offers. Brightness stays out of it,
  // in brightnessLevels, so a slider moving doesn't rebuild the picker.
  readonly property var segments: {
    var list = []
    for (var i = 0; i < displays.length; i++) {
      var display = displays[i]
      if (!display || !display.name || !display.enabled || !(display.width > 0)) continue
      // Matched here, on the plain arrays: once they're handed through a QML
      // property they're no longer ones Array.isArray accepts.
      var scales = Model.availableScales(scalePresets, display.width, display.height)
      var resolutions = Model.resolutionOptions(display.availableModes, display.width, display.height)
      list.push({
        name: display.name,
        title: Model.displayTitle(display, Commons.I18n.t("monitor.builtInDisplay")),
        builtIn: /^(eDP|LVDS|DSI)-/.test(display.name),
        focused: !!display.focused,
        width: display.width,
        height: display.height,
        current: display.width + "x" + display.height,
        scales: scales,
        scaleIndex: Model.matchingScaleIndex(scales, display.scale, display.width, display.height),
        resolutions: resolutions.length > 1 ? resolutions : [],
        refreshes: Model.refreshOptions(display.availableModes, display.width, display.height),
        refreshRate: Number(display.refreshRate) || 0,
        specs: Model.displaySpecs(display, Commons.I18n.formatNumber)
      })
    }
    return list
  }

  // The shown display: the one picked, else the focused one, else the first.
  readonly property var current: {
    var fallback = null
    for (var i = 0; i < segments.length; i++) {
      if (segments[i].name === selectedName) return segments[i]
      if (segments[i].focused && !fallback) fallback = segments[i]
    }
    return fallback || (segments.length > 0 ? segments[0] : null)
  }
  readonly property int currentIndex: segments.indexOf(current)
  readonly property int currentBrightness: current ? brightnessOf(current.name) : -1

  // The displays that are on and not mirroring another, where they sit.
  // Switching to Mirror reloads Hyprland, and a read can come back from
  // before it lands, so the map shows the stack as soon as Mirror is clicked:
  // every external display mirroring the built-in one, as
  // entropy-hyprland-monitor-internal-mirror sets it up. "on" or "off" while
  // a switch is on its way; Extend keeps the stack until the real layout,
  // with the external back in its own place, comes in.
  property string pendingMirror: ""
  readonly property var layoutDisplays: {
    if (pendingMirror !== "on") return displays
    var internal = ""
    for (var i = 0; i < displays.length; i++) {
      var display = displays[i]
      if (display && display.enabled && /^(eDP|LVDS|DSI)-/.test(display.name)) { internal = display.name; break }
    }
    if (!internal) return displays
    var list = []
    for (var j = 0; j < displays.length; j++) {
      var entry = displays[j]
      if (entry && entry.enabled && !/^(eDP|LVDS|DSI)-/.test(entry.name)) {
        var copy = {}
        for (var key in entry) copy[key] = entry[key]
        copy.mirrorOf = internal
        entry = copy
      }
      list.push(entry)
    }
    return list
  }

  readonly property var layoutRects: {
    var list = []
    for (var i = 0; i < layoutDisplays.length; i++) {
      var display = layoutDisplays[i]
      if (!display || !display.enabled || !(display.width > 0)) continue
      if (display.mirrorOf && display.mirrorOf !== "none") continue
      list.push(Model.logicalRect(display))
    }
    return list
  }

  // The displays showing each layout rect's picture, keyed by the rect's name.
  // With one box in the map, a lone display or a mirrored stack, there's
  // nothing to move it against: no dragging, hover or keyboard stop, and no
  // accent marking the shown display. Right-clicking it still rotates it.
  readonly property bool layoutMovable: layoutRects.length > 1
  // The section shows when there's something to arrange or to mirror onto,
  // not for a lone display; r still rotates that one.
  readonly property bool layoutShown: layoutMovable || mirrorAvailable

  readonly property var mirroredBy: {
    var map = {}
    for (var i = 0; i < layoutDisplays.length; i++) {
      var display = layoutDisplays[i]
      if (!display || !display.enabled || !display.mirrorOf || display.mirrorOf === "none") continue
      if (!map[display.mirrorOf]) map[display.mirrorOf] = []
      map[display.mirrorOf].push(display.name)
    }
    return map
  }

  // Some display is showing another's picture, or is about to.
  readonly property bool mirroredNow: {
    for (var i = 0; i < displays.length; i++) {
      var display = displays[i]
      if (display && display.enabled && display.mirrorOf && display.mirrorOf !== "none") return true
    }
    return false
  }
  readonly property bool mirrorEnabled: pendingMirror !== "" ? pendingMirror === "on" : mirroredNow
  // entropy-hyprland-monitor-internal-mirror puts the built-in display's
  // picture on every external one, so it needs the built-in display on, not
  // shut in clamshell, and an external one. A mirror set up in
  // the user's own monitors.lua is theirs to undo, so Extend isn't offered.
  readonly property bool mirrorAvailable: internalEnabled && externalMonitor !== "" && (!mirrorEnabled || mirrorManaged || pendingMirror !== "")
  readonly property var mirrorModes: ["mirror", "extend"]

  function displayGlyph(entry) {
    return entry && entry.builtIn ? "󰌢" : "󰍹"
  }

  // A lone slider, held at the -1 sentinel.
  function isSliderSection(section) {
    return section === "textsize" || section === "brightness"
  }

  // A display's brightness percent, or -1 when it can't be controlled.
  function brightnessOf(name) {
    var level = brightnessLevels[name]
    return level === undefined || level === null ? -1 : level
  }

  function pointAt(section, index) {
    if (root.reflowingText) return
    root.cursorActive = true
    root.focusSection = section
    root.selectedIndex = index
  }

  function selectDisplay(name) {
    root.selectedName = name
  }

  property string focusSection: ""
  property int selectedIndex: 0
  property bool cursorActive: false

  // Text size slider — curated macOS-style notches (px). The panel snaps to
  // these stops; the CLI (entropy-display-text-size) accepts any integer in range.
  readonly property var textSizeStops: [9, 10, 11, 12, 14, 16, 20]
  // While a change is in flight, the chosen stop index overrides the live
  // base-size so the knob doesn't snap back during the file round-trip. -1 =
  // no pending change; follow Style.font.baseSize.
  property int textSizePreviewIndex: -1

  // A text-size change reflows the whole panel (both font and spacing scale),
  // which slides rows under a stationary pointer and fires synthetic hover.
  // While true, hover is not allowed to hijack the keyboard focus section —
  // otherwise h/l on the text-size slider can jump focus to another row.
  property bool reflowingText: false
  function markReflowing() {
    root.reflowingText = true
    reflowSettle.restart()
  }

  readonly property var visibleSections: {
    var list = []
    if (segments.length > 1) list.push("displays")
    if (currentBrightness >= 0) list.push("brightness")
    list.push("textsize")
    if (current && current.scales.length > 0) list.push("scale")
    if (current && current.resolutions.length > 0) list.push("resolution")
    if (current && current.refreshes.length > 0) list.push("refresh")
    if (mirrorAvailable) list.push("mirror")
    if (layoutMovable) list.push("layout")
    return list
  }

  function sectionCount(section) {
    if (section === "displays") return segments.length
    if (section === "scale") return current ? current.scales.length : 0
    if (section === "resolution") return current ? current.resolutions.length : 0
    if (section === "refresh") return current ? current.refreshes.length : 0
    if (section === "mirror") return mirrorModes.length
    if (section === "layout") return 1
    return 0  // sliders: only the sentinel at -1
  }

  function sectionFirstIndex(section) {
    if (isSliderSection(section)) return -1
    if (section === "displays") return Math.max(0, currentIndex)
    // The other choice, so arriving shows as it turns bold, and Enter switches.
    if (section === "mirror") return mirrorEnabled ? 1 : 0
    return 0
  }

  // Where the keyboard lands on open: the shown display's brightness, else its
  // scale, else the first row there is.
  function landingSection() {
    var sections = visibleSections
    var preferred = ["brightness", "scale"]
    for (var i = 0; i < preferred.length; i++)
      if (sections.indexOf(preferred[i]) >= 0) return preferred[i]
    return sections.length > 0 ? sections[0] : ""
  }

  function moveCursor(delta) {
    var sections = visibleSections
    if (!sections || sections.length === 0) return
    var sIdx = sections.indexOf(focusSection)
    var next = sIdx < 0 ? 0 : Math.max(0, Math.min(sections.length - 1, sIdx + delta))
    if (next === sIdx) return
    focusSection = sections[next]
    selectedIndex = sectionFirstIndex(focusSection)
  }

  // h/l: a slider moves, the picker shows the next display and a row of pills
  // walks its pills. The layout takes ctrl+h/l instead, like ctrl+j/k.
  function moveCursorH(delta) {
    if (focusSection === "brightness") {
      if (current) adjustBrightness(current.name, delta * 5)
    } else if (focusSection === "textsize") {
      adjustTextSize(delta)
    } else if (focusSection === "displays") {
      var next = Math.max(0, Math.min(segments.length - 1, currentIndex + delta))
      selectDisplay(segments[next].name)
      selectedIndex = next
    } else if (isDropSection(focusSection)) {
      openDrop(focusSection)
    } else if (focusSection === "mirror") {
      selectedIndex = Math.max(0, Math.min(sectionCount(focusSection) - 1, selectedIndex + delta))
    }
  }

  function activateCursor() {
    if (focusSection === "mirror" && selectedIndex >= 0 && selectedIndex < mirrorModes.length) {
      setMirror(mirrorModes[selectedIndex] === "mirror")
      return
    }
    if (isDropSection(focusSection)) openDrop(focusSection)
    // The picker, sliders and layout: moving is the action.
  }

  function isDropSection(section) {
    return section === "scale" || section === "resolution" || section === "refresh"
  }

  function openDrop(section) {
    if (panel.loadedContent) panel.loadedContent.openDrop(section)
  }

  function clampCursor() {
    var sections = visibleSections
    if (!sections || !sections.length) return
    if (sections.indexOf(focusSection) < 0) {
      focusSection = sections[0]
      selectedIndex = sectionFirstIndex(focusSection)
      return
    }
    // Sliders use the -1 sentinel; everything else clamps into its row.
    var count = sectionCount(focusSection)
    if (isSliderSection(focusSection)) selectedIndex = -1
    else if (selectedIndex < 0 || selectedIndex >= count) selectedIndex = 0
  }

  // Keep the keyboard-focused row inside the viewport when the panel grows
  // taller than its allotted height. Mirrors audio's ensureCursorVisible helper.
  function ensureCursorVisible(item) {
    var scrollArea = panel.loadedContent ? panel.loadedContent.scrollArea : null
    if (!item || !scrollArea) return
    var flick = scrollArea.contentItem
    if (!flick || flick.contentY === undefined) return
    var pt = item.mapToItem(flick.contentItem || flick, 0, 0)
    var top = pt.y
    var bottom = top + (item.height || 0)
    var viewTop = flick.contentY
    var viewBottom = viewTop + flick.height
    var margin = 6
    // Never past either end: the last row sits flush with the bottom when the
    // panel fits, and a margin there would push the hero off the top.
    var maxY = Math.max(0, flick.contentHeight - flick.height)
    if (top < viewTop + margin) flick.contentY = Math.max(0, top - margin)
    else if (bottom > viewBottom - margin)
      flick.contentY = Math.min(maxY, bottom + margin - flick.height)
  }

  function brightnessIpc(percent) {
    var value = Number(percent)
    root.setBrightness(value)
    return "got " + root.pendingBrightnessPercent
  }

  function stateIpc() {
    return JSON.stringify({
      brightness: root.brightnessPercent,
      brightnessAvailable: root.brightnessAvailable,
      focusedMonitor: root.focusedMonitor,
      scale: root.monitorScale,
      displays: root.displays
    })
  }

  ShellIpc {
    target: "entropy.monitor"

    function brightness(percent: string): string { return root.brightnessIpc(percent) }
    function state(): string { return root.stateIpc() }
    function open() { root.open() }
    function close() { root.close() }
    function toggle() { root.toggle() }
    function show() { root.open() }
    function hide() { root.close() }
  }

  function refresh() {
    if (!stateProc.running) stateProc.running = true
  }

  // A screen on a cable takes its time to say how bright it is. It is asked
  // beside everything else, once when the panel opens: its own knob may have
  // turned. Every other read takes what it said last.
  function askScreens() {
    if (!askProc.running) askProc.running = true
  }

  // The focused display's brightness, for the bar icon's wheel and IPC.
  function setBrightness(value) {
    setDisplayBrightness(root.focusedMonitor, value)
  }

  // Show a level right away, before the set behind it lands.
  function showBrightness(name, percent) {
    var levels = {}
    for (var key in brightnessLevels) levels[key] = brightnessLevels[key]
    levels[name] = percent
    root.brightnessLevels = levels
    if (name === root.focusedMonitor) root.brightnessPercent = percent
  }

  function setDisplayBrightness(name, value) {
    var percent = Model.clampBrightness(value)
    showBrightness(name, percent)
    root.pendingBrightnessMonitor = name
    root.pendingBrightnessPercent = percent

    if (setBrightnessProc.running) {
      root.brightnessSetQueued = true
      return
    }

    root.brightnessSetQueued = false
    setBrightnessProc.command = ["entropy-brightness-display", "--no-osd", "--monitor", name, percent + "%"]
    setBrightnessProc.running = true
  }

  // Does the level shown count more than what the state read has? While one is being set, and after a read that began before that.
  function levelIsOurs() {
    return setBrightnessProc.running || brightnessSetQueued || brightnessPace.running || readAfterSets !== setsDone
  }

  function previewBrightness(name, value) {
    var percent = Model.clampBrightness(value)
    showBrightness(name, percent)
    root.pendingBrightnessMonitor = name
    root.pendingBrightnessPercent = percent
    if (!brightnessPace.running) brightnessPace.start()
  }

  function adjustBrightness(name, delta) {
    var level = brightnessOf(name)
    if (level < 0) return
    setDisplayBrightness(name, level + delta)
  }

  function showBrightnessOsd(percent) {
    if (!bar || !bar.shell) return
    bar.shell.summon("entropy.osd", JSON.stringify({
      icon: "brightness",
      value: percent
    }))
  }

  function normalizeScale(scale) {
    return Model.normalizeScale(scale)
  }

  // Playful mood-name for a given brightness percent. Bands intentionally
  // span ~10–20 points so casual tweaks change the label, while small
  // nudges within one band don't.

  // Brightness is taken from every poll, so a level set elsewhere replaces one
  // shown here. The list itself is only taken when something besides
  // brightness changed: a new one rebuilds the picker and the layout, which
  // would drop a hover or a drag in progress on each poll.
  function updateDisplays(displaysJson) {
    var parsed = Model.parseDisplays(displaysJson)
    var levels = {}
    var shown = root.brightnessLevels, mine = root.levelIsOurs() ? root.pendingBrightnessMonitor : ""
    for (var i = 0; i < parsed.displays.length; i++) {
      var display = parsed.displays[i]
      if (display && display.enabled && typeof display.brightness === "number")
        levels[display.name] = display.name === mine && shown[mine] !== undefined ? shown[mine] : display.brightness
    }
    root.brightnessLevels = levels

    var shape = JSON.stringify(parsed.displays, function(key, value) { return key === "brightness" ? undefined : value })
    if (shape === root.displaysJson) return
    root.displaysJson = shape
    root.displays = parsed.displays
  }

  // One display command at a time, in the order asked: a second key press or
  // drop while the first is still applying waits its turn instead of being
  // lost, as starting a running Process again would lose it. A queued move
  // waits as the work to place it, not as positions: a scale or rotation
  // ahead of it changes the sizes it has to fit around, so it's worked out
  // from a state read that started after everything before it landed.
  property var queuedActions: []
  property bool awaitingFreshState: false
  readonly property bool actionBusy: actionProc.running || queuedActions.length > 0 || awaitingFreshState
  // Finished commands, and how many had finished when the running state read
  // started, so a read already under way when a command ended isn't fresh.
  property int actionsDone: 0
  property int readAfterActions: 0
  property bool rereadState: false

  function runAction(command) {
    if (actionBusy) {
      queuedActions = queuedActions.concat([{ command: command }])
      return
    }
    actionProc.command = command
    actionProc.running = true
  }

  function runNextAction() {
    if (actionProc.running || awaitingFreshState) return
    if (queuedActions.length === 0) {
      // A read already under way started before this command landed.
      if (stateProc.running) rereadState = true
      else refresh()
      return
    }
    var next = queuedActions[0]
    if (next.layout) {
      // Placed by the state read once a fresh one lands; see stateProc.
      awaitingFreshState = true
      if (stateProc.running) rereadState = true
      else refresh()
      return
    }
    queuedActions = queuedActions.slice(1)
    actionProc.command = next.command
    actionProc.running = true
  }

  // The queued move at the front, worked out now the state is fresh.
  function placeQueuedLayout() {
    awaitingFreshState = false
    var next = queuedActions[0]
    queuedActions = queuedActions.slice(1)
    var rects = next.layout()
    if (rects && !Model.sameLayout(rects, Model.normalizeLayout(Model.copyRects(layoutRects)))) {
      pendingRects = rects
      actionProc.command = layoutCommand(rects)
      actionProc.running = true
    } else {
      runNextAction()
    }
  }

  function setScale(name, scale) {
    runAction(["entropy-hyprland-monitor-scaling", "--monitor", name, scale])
  }

  function setResolution(name, resolution) {
    runAction(["entropy-hyprland-monitor-resolution", "--monitor", name, resolution])
  }

  function setMirror(enabled) {
    if (enabled === mirrorEnabled) return
    pendingMirror = enabled ? "on" : "off"
    mirrorSettle.restart()
    runAction(["entropy-hyprland-monitor-internal-mirror", enabled ? "on" : "off"])
  }

  function setRotation(name, degrees) {
    runAction(["entropy-hyprland-monitor-rotate", "--monitor", name, String(degrees)])
  }

  // The layout map's right-click menu: the display it's for, where it opened
  // within the panel, and that display's quarter turn now.
  property string rotateMenuName: ""
  // The keyboard's row in the rotate menu, a quarter turn each.
  property int rotateMenuIndex: 0
  property real rotateMenuX: 0
  property real rotateMenuY: 0
  readonly property int rotateMenuTransform: {
    for (var i = 0; i < displays.length; i++)
      if (displays[i] && displays[i].name === rotateMenuName) return Number(displays[i].transform) || 0
    return 0
  }

  // Opens where `item` was clicked, at (x, y) within it, in panel coordinates.
  function openRotateMenu(name, item, x, y) {
    var spot = item.mapToItem(panel.loadedContent, x, y)
    rotateMenuName = name
    rotateMenuX = spot.x
    rotateMenuY = spot.y
    rotateMenuIndex = rotateMenuTransform % 4
  }

  // r: the shown display's rotate menu, opened over the middle of the map.
  function openRotateMenuForShown() {
    var content = panel.loadedContent
    if (!current || !content) return
    var map = content.layoutMap
    // A lone display has no map, so the menu opens near the top instead.
    if (map && map.visible) openRotateMenu(current.name, map, map.width / 2, map.height / 2)
    else openRotateMenu(current.name, content, content.width / 2, Style.space(60))
  }

  function applyRotateMenu() {
    setRotation(rotateMenuName, rotateMenuIndex * 90)
    closeRotateMenu()
  }

  // ctrl+h/j/k/l on the layout: the shown display to that side of the rest.
  function placeShown(side) {
    if (!current || !layoutMovable) return
    var name = current.name
    applyLayout(function() { return Model.placeDisplay(layoutRects, name, side) })
  }

  function closeRotateMenu() {
    rotateMenuName = ""
  }

  // A moved display stays where it was put in the map until the state read
  // after the move catches up, instead of snapping back for a moment.
  property var pendingRects: null
  readonly property var shownRects: pendingRects || layoutRects

  // Apply the arrangement `place` works out from layoutRects, unless it
  // leaves everything where it was. Behind another command it waits its turn
  // and is worked out again then, from the sizes that command left.
  function applyLayout(place) {
    var rects = place()
    if (!rects || Model.sameLayout(rects, Model.normalizeLayout(Model.copyRects(layoutRects)))) return
    pendingRects = rects
    if (actionBusy) queuedActions = queuedActions.concat([{ layout: place }])
    else runAction(layoutCommand(rects))
  }

  function layoutCommand(rects) {
    var args = ["entropy-hyprland-monitor-layout"]
    for (var i = 0; i < rects.length; i++)
      args.push(rects[i].name + "=" + rects[i].x + "x" + rects[i].y)
    return args
  }

  // ---- Text size (shell base font + GTK text-scaling, via one CLI) ----
  // One size for the whole session: the shell font, GTK and the terminals each
  // take a single value, so unlike the rows around it it isn't per display.
  function nearestTextStop(px) {
    var best = 0
    var bestDist = 1e9
    for (var i = 0; i < textSizeStops.length; i++) {
      var d = Math.abs(textSizeStops[i] - px)
      if (d < bestDist) { bestDist = d; best = i }
    }
    return best
  }

  // Effective stop index: the pending choice while a change is in flight,
  // otherwise whatever Style's live base-size rounds to.
  function currentTextIndex() {
    return textSizePreviewIndex >= 0 ? textSizePreviewIndex : nearestTextStop(Style.font.baseSize)
  }

  // px shown in the header: the pending stop if any, else the true base-size
  // (which may be an off-notch value set from the CLI).
  function displayedTextPx() {
    return textSizePreviewIndex >= 0 ? textSizeStops[textSizePreviewIndex] : Style.font.baseSize
  }

  property int pendingTextSize: -1

  function setTextSize(px) {
    if (textScaleProc.running) {
      pendingTextSize = px
      return
    }
    pendingTextSize = -1
    textScaleProc.command = ["entropy-display-text-size", String(px)]
    textScaleProc.running = true
  }

  function applyTextSizeStop(idx) {
    idx = Math.max(0, Math.min(textSizeStops.length - 1, Math.round(idx)))
    markReflowing()
    textSizePreviewIndex = idx
    setTextSize(textSizeStops[idx])
  }

  function adjustTextSize(deltaSteps) {
    applyTextSizeStop(currentTextIndex() + deltaSteps)
  }

  implicitWidth: shownInBar ? button.implicitWidth : 0
  implicitHeight: shownInBar ? button.implicitHeight : 0

  Component.onCompleted: {
    refresh()
    askScreens()
  }

  // KeyboardPanel primes focus at open-time, so SUPER-bound IPC summons land
  // with j/k ready to navigate. Keep a default landing point, but don't paint
  // the cursor until hover or the first navigation key.
  onOpenedChanged: {
    closeRotateMenu()
    if (opened) {
      refresh()
      askScreens()
      selectedName = ""
      focusSection = landingSection()
      selectedIndex = sectionFirstIndex(focusSection)
      cursorActive = false
    } else if (!textScaleProc.running) {
      textSizePreviewIndex = -1
    }
  }

  onDisplaysChanged: clampCursor()
  onVisibleSectionsChanged: clampCursor()

  // Only poll while the panel is open; the bar glyph tracks monitor count via
  // Quickshell.screens, and open-time refresh + Component.onCompleted cover the
  // rest. External brightness changes are reflected whenever the panel is open.
  Timer {
    interval: 5000
    running: root.opened
    repeat: true
    onTriggered: root.refresh()
  }

  Process {
    id: stateProc
    command: ["entropy-monitor-state", "--panel"]
    onRunningChanged: {
      if (running) {
        root.readAfterActions = root.actionsDone
        root.readAfterSets = root.setsDone
      } else if (root.rereadState) {
        root.rereadState = false
        Qt.callLater(root.refresh)
      }
    }
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        var lines = String(text || "").split("\n")
        var brightness = String(lines[0] || "").trim()
        if (!root.levelIsOurs() || String(lines[5] || "").trim() !== root.pendingBrightnessMonitor) {
          root.brightnessAvailable = brightness !== "unavailable" && brightness !== ""
          root.brightnessPercent = root.brightnessAvailable ? Math.max(0, Math.min(100, parseInt(brightness, 10))) : 0
        }
        root.internalMonitor = String(lines[1] || "").trim()
        root.externalMonitor = String(lines[2] || "").trim()
        root.internalEnabled = String(lines[3] || "").trim() !== ""
        root.focusedMonitor = String(lines[5] || "").trim()
        root.monitorScale = root.normalizeScale(String(lines[6] || "").trim())
        root.updateDisplays(String(lines[7] || "[]").trim())
        // A queued move waits for a read that started after the last command;
        // an older one reads again once this process has stopped.
        if (root.awaitingFreshState) {
          if (root.readAfterActions === root.actionsDone) root.placeQueuedLayout()
          else root.rereadState = true
        }
        // A mirror switch has landed once a read shows it; until then, look
        // again shortly instead of waiting for the next regular read.
        if (root.pendingMirror !== "" && !root.actionBusy) {
          if (root.mirroredNow === (root.pendingMirror === "on")) root.pendingMirror = ""
          else mirrorRecheck.restart()
        }
        // The move has landed once a read after it comes back.
        if (!root.actionBusy) root.pendingRects = null
        root.mirrorManaged = String(lines[8] || "").trim() === "on"
      }
    }
  }

  Process {
    id: askProc
    command: ["entropy-monitor-state", "--ask"]
    stdout: StdioCollector { waitForEnd: true }
    onRunningChanged: {
      if (running) return
      // A read under way may have looked before the answers were in.
      if (stateProc.running) root.rereadState = true
      else root.refresh()
    }
  }

  Timer {
    id: brightnessPace
    interval: 40
    repeat: false
    onTriggered: root.setDisplayBrightness(root.pendingBrightnessMonitor, root.pendingBrightnessPercent)
  }

  Process {
    id: setBrightnessProc
    stdout: StdioCollector { waitForEnd: true }
    // Do NOT call refresh() after a brightness set completes. The local
    // level we just wrote is authoritative; re-reading via
    // `entropy-brightness-display` races the hardware/driver and can
    // return an empty string, which the parser then coerces to 0 —
    // visible as a "bounce to zero" after h/l keypresses. External
    // brightness changes are still picked up by the 5s periodic refresh,
    // the open-time refresh, and Component.onCompleted.
    onRunningChanged: {
      if (running) return
      root.setsDone++
      if (root.brightnessSetQueued) {
        root.setDisplayBrightness(root.pendingBrightnessMonitor, root.pendingBrightnessPercent)
      }
    }
  }

  Timer {
    id: mirrorRecheck
    interval: 400
    onTriggered: root.refresh()
  }

  // Never hold a mirror switch that didn't happen.
  Timer {
    id: mirrorSettle
    interval: 6000
    onTriggered: root.pendingMirror = ""
  }

  Process {
    id: actionProc
    stdout: StdioCollector { waitForEnd: true }
    // The next one starts a turn later, not from inside this change.
    onRunningChanged: {
      if (running) return
      root.actionsDone++
      Qt.callLater(root.runNextAction)
    }
  }

  // Applies text size via the CLI, which rewrites the shell override file;
  // Style picks the new base-size up through its own file watch, so there's
  // nothing to refresh here.
  Process {
    id: textScaleProc
    stdout: StdioCollector { waitForEnd: true }
    onExited: function(exitCode) {
      if (exitCode !== 0 && root.pendingTextSize < 0) root.textSizePreviewIndex = -1
    }
    onRunningChanged: {
      if (running) return
      if (root.pendingTextSize >= 0) {
        var next = root.pendingTextSize
        root.pendingTextSize = -1
        root.setTextSize(next)
      } else if (root.textSizePreviewIndex >= 0
          && root.nearestTextStop(Style.font.baseSize) === root.textSizePreviewIndex) {
        root.textSizePreviewIndex = -1
      }
    }
  }

  // Clears the hover-suppression flag once the reflow triggered by a text-size
  // change has settled.
  Timer {
    id: reflowSettle
    interval: 300
    repeat: false
    onTriggered: root.reflowingText = false
  }

  // Once Style's base-size catches up to the pending choice, drop the preview
  // so the slider tracks the live value again. The change itself reflows the
  // panel, so suppress hover for a beat while it lands.
  Connections {
    target: Style
    function onFontBaseSizeChanged() {
      root.markReflowing()
      if (root.textSizePreviewIndex >= 0
          && root.nearestTextStop(Style.font.baseSize) === root.textSizePreviewIndex)
        root.textSizePreviewIndex = -1
    }
  }

  // The icon is there when the wheel over it can change the brightness. "icon" in shell.json shows it always (true) or never (false).
  readonly property bool shownInBar: root.settings.icon === undefined ? root.brightnessAvailable : root.settings.icon !== false
  visible: shownInBar

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: Quickshell.screens.length > 1 ? "󰍺" : "󰍹"
    onPressed: function(b) { root.toggle() }
    onWheelMoved: function(delta) {
      if (!root.brightnessAvailable) return
      var wheel = Util.wheelSteps(root.wheelAccumulator, delta)
      root.wheelAccumulator = wheel.remainder
      if (wheel.steps === 0) return
      root.setBrightness(root.brightnessPercent + wheel.steps * 5)
      root.showBrightnessOsd(root.brightnessPercent)
    }
  }

  KeyboardPanel {
    id: panel
    anchorItem: button
    owner: root
    bar: root.bar
    open: root.opened
    focusTarget: panel.loadedContent
    contentWidth: panel.fittedContentWidth(Hud.cw * 52 + panel.padding * 2)
    contentHeight: panel.fittedContentHeight(panel.loadedContentHeight)

    content: PanelKeyCatcher {
      id: keyCatcher
      property alias scrollArea: scrollArea
      property alias layoutMap: layoutMap
      function closeDrops() { scaleRow.close(); resolutionRow.close(); refreshRow.close() }
      Connections {
        target: root
        function onOpenedChanged() { if (!root.opened) keyCatcher.closeDrops() }
      }
      function openDrop(section) {
        var drop = section === "scale" ? scaleRow : section === "resolution" ? resolutionRow : refreshRow
        drop.open()
      }
      // An open dropdown takes the keys until it closes.
      readonly property bool dropOpen: scaleRow.popupOpen || resolutionRow.popupOpen || refreshRow.popupOpen
      onDropOpenChanged: if (!dropOpen) Qt.callLater(function() { keyCatcher.forceActiveFocus() })
      blocked: dropOpen
      reorderable: root.rotateMenuName === "" && root.cursorActive && root.focusSection === "layout"
      reorderableSideways: reorderable
      onReorderRequested: function(dy) { root.placeShown(dy < 0 ? "above" : "below") }
      onReorderSidewaysRequested: function(dx) { root.placeShown(dx < 0 ? "left" : "right") }
      onTextKey: function(t) {
        if ((t === "r" || t === "R") && root.rotateMenuName === "") root.openRotateMenuForShown()
      }
      implicitHeight: panelColumn.implicitHeight + foot.height
      anchors.fill: parent
      onMoveRequested: function(dx, dy) {
        // An open rotate menu takes j/k.
        if (root.rotateMenuName !== "") {
          if (dy !== 0) root.rotateMenuIndex = Math.max(0, Math.min(3, root.rotateMenuIndex + dy))
          return
        }
        if (!root.cursorActive) { root.cursorActive = true; return }
        if (dy !== 0) root.moveCursor(dy)
        else if (dx !== 0) root.moveCursorH(dx)
      }
      onActivateRequested: {
        if (root.rotateMenuName !== "") root.applyRotateMenu()
        else if (root.cursorActive) root.activateCursor()
      }
      // Esc closes the rotate menu first, then the panel.
      onCloseRequested: {
        if (root.rotateMenuName !== "") root.closeRotateMenu()
        else root.close()
      }
      onTabRequested: function(direction) { root.switchPanel(direction) }

      ScrollView {
        id: scrollArea
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: foot.top
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ScrollBar.vertical.policy: ScrollBar.AlwaysOff
        Binding {
          target: scrollArea.contentItem
          property: "interactive"
          value: panelColumn.implicitHeight > scrollArea.height
        }
        Binding {
          target: scrollArea.contentItem
          property: "boundsBehavior"
          value: Flickable.StopAtBounds
        }

        Column {
          id: panelColumn
          width: scrollArea.availableWidth
          spacing: Hud.ch / 2

          // ---------- Hero: the shown display, and the picker ----------
          PanelHero {
            width: parent.width
            title: Commons.I18n.t("monitor.display")
            meta: root.current ? root.current.title : ""
            metaLabel: false

            iconComponent: Text {
              textFormat: Text.PlainText
              text: root.displayGlyph(root.current)
              color: Hud.text
              width: Hud.ch * 2
              horizontalAlignment: Text.AlignHCenter
              font.family: root.bar.fontFamily
              font.pixelSize: Style.font.display
            }

            // One button per display, named in its tooltip; the shown one is red.
            trailingControl: Row {
              visible: root.segments.length > 1
              spacing: Hud.cw / 2

              Repeater {
                model: root.segments

                Button {
                  id: pick
                  required property var modelData
                  required property int index

                  iconText: root.displayGlyph(modelData)
                  bordered: true
                  active: root.currentIndex === index
                  foreground: root.bar.foreground
                  fontFamily: root.bar.fontFamily
                  hasCursor: root.cursorActive && root.focusSection === "displays" && root.selectedIndex === index
                  onHasCursorChanged: if (hasCursor) root.ensureCursorVisible(pick)
                  onClicked: root.selectDisplay(modelData.name)
                  onHovered: function(h) { if (h) root.pointAt("displays", pick.index) }

                  PanelToolTip {
                    visible: pickHover.hovered
                    text: pick.modelData.title + " · " + pick.modelData.name
                  }
                  HoverHandler { id: pickHover }
                }
              }
            }
          }

          // The shown display's resolution, rate and pixel density.
          Line {
            visible: text !== ""
            x: Hud.cw * 6.5
            width: parent.width - x
            text: root.current ? root.current.specs : ""
            color: Hud.dim
          }

          // ---------- Brightness ----------
          Column {
            visible: root.currentBrightness >= 0
            width: parent.width

            PanelSeparator { foreground: root.bar.foreground }

            Item {
              width: parent.width
              height: Hud.row + Hud.ch / 2
              PanelSectionHeader {
                text: Commons.I18n.t("monitor.brightness")
                foreground: root.bar.foreground
                fontFamily: root.bar.fontFamily
                anchors.verticalCenter: parent.verticalCenter
              }
            }

            SliderRow {
              id: brightnessRow
              lit: root.cursorActive && root.focusSection === "brightness" && root.selectedIndex === -1
              reading: Commons.I18n.formatNumber(Math.round(brightnessSlider.dragging ? brightnessSlider.liveValue : root.currentBrightness)) + "%"
              onPointed: root.pointAt("brightness", -1)

              PanelSlider {
                id: brightnessSlider
                bar: root.bar
                anchors.fill: parent
                minimum: 1
                maximum: 100
                step: 1
                value: Math.max(1, root.currentBrightness)
                integer: true
                onMoved: function(v) { if (root.current) root.previewBrightness(root.current.name, v) }
                onReleased: function(v) {
                  brightnessPace.stop()
                  if (root.current) root.setDisplayBrightness(root.current.name, v)
                }
              }
            }
          }

          // ---------- Text size ----------
          Column {
            width: parent.width

            PanelSeparator { foreground: root.bar.foreground }

            Item {
              width: parent.width
              height: Hud.row + Hud.ch / 2
              PanelSectionHeader {
                text: Commons.I18n.t("monitor.textSize")
                foreground: root.bar.foreground
                fontFamily: root.bar.fontFamily
                anchors.verticalCenter: parent.verticalCenter
              }
            }

            SliderRow {
              id: textSizeRow
              lit: root.cursorActive && root.focusSection === "textsize" && root.selectedIndex === -1
              reading: Commons.I18n.formatNumber(textSizeSlider.dragging
                         ? root.textSizeStops[Math.round(textSizeSlider.liveValue)]
                         : root.displayedTextPx()) + "px"
              onPointed: root.pointAt("textsize", -1)

              PanelSlider {
                id: textSizeSlider
                bar: root.bar
                anchors.fill: parent
                minimum: 0
                maximum: root.textSizeStops.length - 1
                step: 1
                integer: true
                tickCount: root.textSizeStops.length
                value: root.currentTextIndex()
                onReleased: function(v) { root.applyTextSizeStop(v) }
              }
            }
          }

          // ---------- The mode: scale, resolution, refresh rate ----------
          Column {
            width: parent.width
            spacing: Hud.ch / 5

            PanelSeparator { foreground: root.bar.foreground }

            DropRow {
              id: scaleRow
              section: "scale"
              visible: root.current !== null && root.current.scales.length > 0
              label: Commons.I18n.t("monitor.scale")
              options: root.current ? root.current.scales.map(function(scale) {
                return { value: scale, label: Commons.I18n.formatNumber(Model.cleanScale(scale, root.current.width, root.current.height)) + "x" }
              }) : []
              current: root.current && root.current.scaleIndex >= 0 ? String(root.current.scales[root.current.scaleIndex]) : ""
              onPicked: function(v) { if (root.current) root.setScale(root.current.name, v) }
            }

            DropRow {
              id: resolutionRow
              section: "resolution"
              visible: root.current !== null && root.current.resolutions.length > 0
              label: Commons.I18n.t("monitor.resolution")
              options: root.current ? root.current.resolutions.map(function(mode) {
                return { value: mode, label: mode.replace("x", "×") + "  " + Model.resolutionLabel(mode) }
              }) : []
              current: root.current ? root.current.current : ""
              onPicked: function(v) { if (root.current) root.setResolution(root.current.name, v) }
            }

            DropRow {
              id: refreshRow
              section: "refresh"
              visible: root.current !== null && root.current.refreshes.length > 0
              label: Commons.I18n.t("monitor.refreshRate")
              options: root.current ? root.current.refreshes.map(function(option) {
                return { value: option.rate, label: Commons.I18n.formatNumber(Number(option.label)) + " Hz" }
              }) : []
              current: {
                var list = root.current ? root.current.refreshes : []
                for (var i = 0; i < list.length; i++)
                  if (Math.round(root.current.refreshRate) === Number(list[i].label)) return String(list[i].rate)
                return ""
              }
              onPicked: function(v) { if (root.current) root.setResolution(root.current.name, root.current.current + "@" + v) }
            }
          }

          // ---------- Layout ----------
          Column {
            visible: root.layoutShown
            width: parent.width
            spacing: Hud.ch / 2

            PanelSeparator { foreground: root.bar.foreground }

            Item {
              width: parent.width
              height: Hud.row + Hud.ch / 2

              PanelSectionHeader {
                text: Commons.I18n.t("monitor.layout")
                foreground: root.bar.foreground
                fontFamily: root.bar.fontFamily
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
              }

              Row {
                visible: root.mirrorAvailable
                spacing: Hud.cw
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter

                MirrorLink { mode: "mirror"; modeIndex: 0 }
                MirrorLink { mode: "extend"; modeIndex: 1 }
              }
            }

            // No row box: the keyboard cursor shows on the shown display instead.
            Item {
              id: layoutRow
              readonly property bool hasCursor: root.layoutMovable && root.cursorActive && root.focusSection === "layout"
              width: parent.width
              height: layoutMap.implicitHeight
              onHasCursorChanged: if (hasCursor) root.ensureCursorVisible(layoutRow)

              LayoutMap {
                id: layoutMap
                width: parent.width
                height: implicitHeight
                hasCursor: layoutRow.hasCursor
              }

              // The pointer on the map takes the shared cursor, as every row does,
              // so h/l afterwards moves the shown display instead of the last row.
              HoverHandler {
                enabled: root.layoutMovable
                onHoveredChanged: if (hovered) root.pointAt("layout", 0)
              }

              HoverHandler { id: layoutHover }
            }

            // The keys the map takes, while it's hovered or the keyboard is on
            // it. Its room stays reserved, so nothing shifts.
            Line {
              readonly property bool shown: layoutHover.hovered || (root.cursorActive &&
                (root.focusSection === "layout" || (!root.layoutMovable && root.focusSection === "mirror")))
              width: parent.width
              horizontalAlignment: Text.AlignHCenter
              wrapMode: Text.WordWrap
              label: true
              text: root.layoutMovable ? Commons.I18n.t("monitor.layoutHint") : Commons.I18n.t("monitor.rotateHint")
              color: Hud.dim
              opacity: shown ? 1 : 0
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
          KeyCap { key: "r"; does: Commons.I18n.t("panels.rotate"); onClicked: root.openRotateMenuForShown() }
          KeyCap { key: "esc"; does: Commons.I18n.t("panels.close"); onClicked: root.close() }
        }
      }

      // The layout map's right-click menu sits over the scrolling content, so
      // the panel's edge doesn't clip it near the bottom. A click anywhere
      // else closes it.
      MouseArea {
        anchors.fill: parent
        visible: root.rotateMenuName !== ""
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onPressed: root.closeRotateMenu()
      }

      Rectangle {
        id: rotateMenu
        visible: root.rotateMenuName !== ""
        width: Hud.cw * 20
        height: rotateColumn.implicitHeight + 4
        x: Math.round(Math.max(0, Math.min(root.rotateMenuX, parent.width - width)) / 2) * 2
        y: Math.round(Math.max(0, Math.min(root.rotateMenuY, parent.height - height)) / 2) * 2
        color: Hud.box
        border.width: 2
        border.color: Hud.dim

        Column {
          id: rotateColumn
          x: 2
          y: 2
          width: parent.width - 4

          Repeater {
            model: [
              [0, Commons.I18n.t("monitor.rotateNormal")],
              [90, Commons.I18n.t("monitor.rotate90")],
              [180, Commons.I18n.t("monitor.rotate180")],
              [270, Commons.I18n.t("monitor.rotate270")]
            ]

            delegate: Choice {
              required property var modelData
              required property int index

              text: modelData[1]
              mark: root.rotateMenuTransform === modelData[0] / 90
              // Hover and the keyboard share one lit row.
              lit: root.rotateMenuIndex === index
              onPointed: root.rotateMenuIndex = index
              onClicked: {
                root.setRotation(root.rotateMenuName, modelData[0])
                root.closeRotateMenu()
              }
            }
          }
        }
      }
    }
  }

  // A letter meter and its reading; the pale box under them is the cursor.
  component SliderRow: Item {
    id: sliderRow
    property bool lit: false
    property string reading: ""
    default property alias slider: slot.data
    signal pointed()
    width: parent.width
    height: Hud.row
    onLitChanged: if (lit) root.ensureCursorVisible(sliderRow)

    Line { visible: sliderRow.lit; x: Hud.cw / 2; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: Hud.hot }
    Item {
      id: slot
      x: Hud.cw * 2
      width: parent.width - x - Hud.cw * 7
      height: parent.height
    }
    Line {
      anchors.right: parent.right
      anchors.rightMargin: Hud.cw
      anchors.verticalCenter: parent.verticalCenter
      text: sliderRow.reading
      color: Hud.pale
    }
    HoverHandler { onHoveredChanged: if (hovered) sliderRow.pointed() }
  }

  // "label        [value v]": opens a list of what this display offers.
  component DropRow: Item {
    id: dropRow
    property string section: ""
    property string label: ""
    property string current: ""
    property alias options: drop.options
    readonly property alias popupOpen: drop.popupOpen
    readonly property bool lit: root.cursorActive && root.focusSection === section
    signal picked(string value)
    function open() { drop.open() }
    function close() { drop.close() }
    width: parent.width
    height: Hud.row
    onLitChanged: if (lit) root.ensureCursorVisible(dropRow)
    onCurrentChanged: drop.value = current

    Line { visible: dropRow.lit; x: Hud.cw / 2; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: Hud.hot }
    Line {
      x: Hud.cw * 2
      width: drop.x - x - Hud.cw
      anchors.verticalCenter: parent.verticalCenter
      label: true
      text: dropRow.label
      color: dropRow.lit ? Hud.pale : Hud.dim
    }
    Dropdown {
      id: drop
      x: Hud.cw * 22
      width: parent.width - x - Hud.cw
      height: Hud.row
      showLabel: false
      rowHeight: Hud.row
      popupRowHeight: Hud.row
      foreground: root.bar.foreground
      fontFamily: root.bar.fontFamily
      hasCursor: dropRow.lit
      Component.onCompleted: value = dropRow.current
      onChanged: function(v) { dropRow.picked(v) }
      onHovered: function(h) { if (h) root.pointAt(dropRow.section, 0) }
    }
  }

  // Extend puts each display beside the others; Mirror shows the built-in
  // display's picture on the external one too.
  component MirrorLink: Button {
    id: mirrorLink
    property string mode: ""
    property int modeIndex: 0
    text: mode === "mirror" ? Commons.I18n.t("monitor.mirror") : Commons.I18n.t("monitor.extend")
    bordered: true
    active: root.mirrorEnabled === (mode === "mirror")
    foreground: root.bar.foreground
    fontFamily: root.bar.fontFamily
    hasCursor: root.cursorActive && root.focusSection === "mirror" && root.selectedIndex === modeIndex
    onHasCursorChanged: if (hasCursor) root.ensureCursorVisible(mirrorLink)
    onClicked: root.setMirror(mode === "mirror")
    onHovered: function(h) { if (h) root.pointAt("mirror", mirrorLink.modeIndex) }
  }

  // The displays drawn where they sit, at their relative sizes. Drag one
  // against another's side to move it there; it lines up with that display's
  // start, center or end when dropped near one. Clicking one shows it above.
  component LayoutMap: Item {
    id: map
    // The keyboard is on the map: ctrl+h/j/k/l moves the shown display.
    property bool hasCursor: false

    readonly property var bounds: {
      var rects = root.shownRects
      var b = { x: 0, y: 0, w: 1, h: 1 }
      if (rects.length === 0) return b
      var right = -Infinity
      var bottom = -Infinity
      b.x = Infinity
      b.y = Infinity
      for (var i = 0; i < rects.length; i++) {
        b.x = Math.min(b.x, rects[i].x)
        b.y = Math.min(b.y, rects[i].y)
        right = Math.max(right, rects[i].x + rects[i].w)
        bottom = Math.max(bottom, rects[i].y + rects[i].h)
      }
      b.w = Math.max(1, right - b.x)
      b.h = Math.max(1, bottom - b.y)
      return b
    }
    // Room either side for a display dragged past the arrangement's edge, and
    // no taller than a slider row or two.
    readonly property real ratio: Math.min(width * 0.8 / bounds.w, Hud.ch * 8 / bounds.h)
    // A display that others mirror is drawn as a stack: one card behind it,
    // up and to the right, per display showing the same picture.
    readonly property real stackStep: 8
    readonly property int stackDepth: {
      var depth = 0
      for (var i = 0; i < root.shownRects.length; i++)
        depth = Math.max(depth, (root.mirroredBy[root.shownRects[i].name] || []).length)
      return depth
    }
    implicitHeight: bounds.h * ratio + stackDepth * stackStep
    readonly property real offsetX: (width - bounds.w * ratio - stackDepth * stackStep) / 2
    readonly property real offsetY: (height - bounds.h * ratio + stackDepth * stackStep) / 2

    Repeater {
      model: root.shownRects

      Rectangle {
        id: screenRect
        required property var modelData

        readonly property bool isCurrent: root.layoutMovable && root.current !== null && root.current.name === modelData.name
        property real dragX: 0
        property real dragY: 0
        property real pressX: 0
        property real pressY: 0
        readonly property bool dragging: dragX !== 0 || dragY !== 0

        x: Math.round((map.offsetX + (modelData.x - map.bounds.x) * map.ratio + dragX) / 2) * 2
        y: Math.round((map.offsetY + (modelData.y - map.bounds.y) * map.ratio + dragY) / 2) * 2
        width: Math.max(4, Math.round(modelData.w * map.ratio / 2) * 2 - 4)
        height: Math.max(4, Math.round(modelData.h * map.ratio / 2) * 2 - 4)
        z: dragging ? 1 : 0
        color: Hud.well
        border.width: isCurrent && map.hasCursor ? 4 : 2
        border.color: isCurrent && map.hasCursor ? Hud.focus : isCurrent ? Hud.hot : Hud.dim

        // The displays mirroring this one, stacked behind it.
        Repeater {
          model: root.mirroredBy[screenRect.modelData.name] || []

          Rectangle {
            required property int index
            x: (index + 1) * map.stackStep
            y: -(index + 1) * map.stackStep
            z: -2 - index
            width: screenRect.width
            height: screenRect.height
            color: Hud.box
            border.width: 2
            border.color: Hud.faint
          }
        }

        Rectangle {
          id: tag
          anchors.centerIn: parent
          width: Math.min(name.implicitWidth + Hud.cw, parent.width - 8)
          height: Hud.ch + 4
          color: screenRect.isCurrent ? Hud.hot : Hud.box

          Line {
            id: name
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width)
            text: [screenRect.modelData.name].concat(root.mirroredBy[screenRect.modelData.name] || []).join(" + ")
            color: screenRect.isCurrent ? Hud.hotText : Hud.text
          }
        }

        Line {
          visible: screenRect.height > Hud.ch * 4
          anchors.top: tag.bottom
          anchors.horizontalCenter: parent.horizontalCenter
          text: screenRect.modelData.w + "×" + screenRect.modelData.h
          color: Hud.dim
        }

        MouseArea {
          // A lone display, or a mirrored stack, has nothing to move against.
          readonly property bool canDrag: root.layoutMovable && !root.pendingRects
          anchors.fill: parent
          hoverEnabled: true
          cursorShape: !canDrag ? Qt.ArrowCursor : (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor)
          preventStealing: true
          acceptedButtons: Qt.LeftButton | Qt.RightButton
          onPressed: function(mouse) {
            // A right click opens the rotate menu where it was made, within the panel.
            if (mouse.button === Qt.RightButton) {
              root.openRotateMenu(screenRect.modelData.name, screenRect, mouse.x, mouse.y)
              return
            }
            var point = mapToItem(map, mouse.x, mouse.y)
            screenRect.pressX = point.x
            screenRect.pressY = point.y
          }
          onPositionChanged: function(mouse) {
            if (!canDrag || !(pressedButtons & Qt.LeftButton)) return
            var point = mapToItem(map, mouse.x, mouse.y)
            screenRect.dragX = point.x - screenRect.pressX
            screenRect.dragY = point.y - screenRect.pressY
          }
          onReleased: function(mouse) {
            if (mouse.button === Qt.RightButton) return
            var name = screenRect.modelData.name
            var moved = Math.abs(screenRect.dragX) + Math.abs(screenRect.dragY) > 3
            // Back into layout space; snap within about 8 map pixels.
            var x = map.bounds.x + (screenRect.x - map.offsetX) / map.ratio
            var y = map.bounds.y + (screenRect.y - map.offsetY) / map.ratio
            // Reset first: applying the move redraws the map, this box included.
            screenRect.dragX = 0
            screenRect.dragY = 0
            var snap = Style.space(8) / map.ratio
            if (moved) root.applyLayout(function() { return Model.dropDisplay(root.layoutRects, name, x, y, snap) })
            else root.selectDisplay(name)
          }
          onCanceled: {
            screenRect.dragX = 0
            screenRect.dragY = 0
          }
        }
      }
    }
  }
}
