import Quickshell
import Quickshell.Io
import Quickshell.Services.UPower
import Quickshell.Wayland
import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Ui

Item {
  id: root

  property var shell: null
  property bool suspended: false
  readonly property string home: Quickshell.env("HOME")
  readonly property string stateHome: home + "/.local/state"
  readonly property string currentBackgroundLink: stateHome + "/entropy/current/background"
  readonly property string currentThemeBackgrounds: stateHome + "/entropy/current/theme/backgrounds"

  property string currentBackground: ""
  property string displayedBackground: ""
  property string incomingBackground: ""
  property string oldBackground: ""
  // A theme switch names its next background before it has staged the rest of
  // the theme, so the incoming frame can decode while that work runs. A large
  // WebP takes ~130ms to decode at any sourceSize, which the reveal would
  // otherwise wait out after the transition arrives.
  property string preparedBackground: ""
  // The prepare and transition calls travel as separate IPC clients, so a
  // prepare can land after its transition. The path it names then must not be
  // decoded again.
  property string lastTransitionPath: ""
  // Native pixel size per wallpaper path, read from the file header before
  // the image loads. Decoding at screen size only saves memory for wallpapers
  // at least as large as the screen: with PreserveAspectCrop Qt scales the
  // decode up to cover sourceSize, so a smaller wallpaper would cost the
  // screen's worth of pixels instead of its own.
  property var nativeSizes: ({})
  property var seenPathSignatures: ({})
  property var sizeQueue: []
  property bool finishingTransition: false
  property int backgroundVersion: 0
  property int reloadVersion: 0
  property int revealStartedVersion: -1
  property int pendingThemeVersion: -1
  property string pendingColorsRaw: ""
  property string pendingShellRaw: ""
  property real revealProgress: 1
  property int tearStep: 4
  // The wallpaper the launcher named, taken without waiting to look it up.
  property string startupBackground: ""
  readonly property bool ready: {
    if (isVideo(displayedBackground)) return true
    if (backgrounds.instances.length === 0) return false
    for (var panel of backgrounds.instances) {
      if (!panel.backgroundReady) return false
    }
    return true
  }

  // Entropy's own wallpapers move (qs.Hud, Sky). The still picture stays under them and does everything it did: it is there
  // first, themes tear from one to the next, and a wallpaper that is not ours is only that. The file's name says which one it
  // is, the theme its colors. A theme writes its name before it changes the picture, so a choice waits until all is settled.
  property bool skyWanted: true
  property string skyName: ""
  property var skyRamp: []
  property bool gameRuns: false
  // They stop for a game, for the lock, on a battery, and with the animations.
  readonly property bool skyMoves: skyWanted && !suspended && !Hud.still && !(shell && shell.sessionLocked) && !gameRuns && !UPower.onBattery

  function pickSky() {
    if (incomingBackground) return
    var found = /\/backgrounds\/(?:0-)?[0-5]-([a-z-]+)\.png$/.exec(displayedBackground), ramp = []
    try { ramp = JSON.parse(skyRamps.text())[skyTheme.text().trim()] || [] } catch (e) {}
    if (!found || !skyWanted || Hud.still || displayedBackground.indexOf(currentThemeBackgrounds + "/") !== 0) ramp = []
    if (ramp.length !== 8) { skyName = ""; return }
    skyRamp = ramp
    skyName = found[1]
  }
  function dropSky() { if (!incomingBackground) skyName = ""; skySoon.restart() }
  Timer { id: skySoon; interval: 1500; onTriggered: root.pickSky() }
  onDisplayedBackgroundChanged: dropSky()
  onIncomingBackgroundChanged: dropSky()
  onSkyWantedChanged: skySoon.restart()
  Connections { target: Hud; function onStillChanged() { skySoon.restart() } }
  FileView { id: skyRamps; path: "/usr/share/entropy/sky/ramps.json"; onLoaded: skySoon.restart(); printErrors: false }
  FileView { id: skyTheme; path: root.stateHome + "/entropy/current/theme.name"; watchChanges: true; onFileChanged: reload(); onLoaded: skySoon.restart(); printErrors: false }
  FileView { id: skyOff; path: root.stateHome + "/entropy/toggles/still-wallpaper"; onLoaded: root.skyWanted = false; onLoadFailed: root.skyWanted = true; printErrors: false }
  FileView {
    path: Quickshell.env("XDG_RUNTIME_DIR") + "/entropy/gpu.json"
    watchChanges: true
    printErrors: false
    onFileChanged: reload()
    onLoaded: { try { root.gameRuns = JSON.parse(text()).game.running === true } catch (e) {} }
  }

  function isVideo(path) {
    return Util.isVideoPath(path)
  }

  function imageUrl(path) {
    return Util.fileUrl(path)
  }

  function panelForScreen(screen) {
    if (!screen) return null
    for (var panel of backgrounds.instances) {
      if (panel.screen && (panel.screen === screen || panel.screen.name === screen.name)) return panel
    }
    return null
  }

  // Returns the desktop background's QQuickPixmapCache descriptor for a still
  // wallpaper on screen once that panel's decoded image is ready, or null when
  // another renderer (video), an in-flight transition or decode, an unsized or
  // missing panel, or a newer on-disk file signature means the desktop cache
  // cannot satisfy the request yet.
  function stillCacheEntry(screen, path, signature) {
    if (!screen || !path || !signature || suspended || isVideo(path)) return null
    if (displayedBackground !== path) return null
    var meta = nativeSizes[path]
    if (!meta || !meta.signature || meta.signature !== signature) return null
    var panel = panelForScreen(screen)
    if (!panel || !panel.backgroundReady) return null
    var size = panel.decodeSize(path)
    if (size.width <= 0 || size.height <= 0) return null
    return {
      version: reloadVersion,
      width: size.width,
      height: size.height,
      ready: true
    }
  }

  // True while this screen's desktop panel is actively resolving, probing, or
  // decoding path on its own base image (not during an animated reveal of a
  // different wallpaper). Lets the unlocked lock-service preload wait for the
  // desktop's in-flight decode instead of firing a duplicate startup decode.
  function stillPending(screen, path, signature) {
    if (!screen || !path || suspended || isVideo(path)) return false
    if (displayedBackground !== "" && displayedBackground !== path) return false
    var panel = panelForScreen(screen)
    if (!panel) return false
    if (displayedBackground === "") return readlinkProc.running
    if (panel.backgroundReady || panel.backgroundFailed) return false
    var meta = nativeSizes[path]
    if (meta === undefined) return sizeProbe.running || sizeQueue.indexOf(path) !== -1
    if (signature && (!meta.signature || meta.signature !== signature)) return false
    var size = panel.decodeSize(path)
    return size.width > 0 && size.height > 0
  }

  function refreshBackground() {
    if (!readlinkProc.running) readlinkProc.running = true
  }

  // The desktop must never be left without a wallpaper. A path that stops
  // loading, say one that ran through a theme since replaced, is resolved
  // again from the background link, which a theme switch always repoints.
  // Only a different path is taken, so a file that is there but unreadable
  // cannot loop. Resolving runs out of process, so a background chosen in the
  // meantime wins over what it finds; if that one fails too, it is resolved
  // in turn once the running lookup is done.
  property string failedBackground: ""
  property int recoverVersion: -1

  function recoverBackground(failedPath) {
    if (!failedPath || failedPath !== displayedBackground) return
    failedBackground = failedPath
    if (recoverProc.running) return
    recoverVersion = backgroundVersion
    recoverProc.running = true
  }

  function finishRecovery(path) {
    path = String(path || "").trim()
    var failedPath = failedBackground
    failedBackground = ""
    if (recoverVersion !== backgroundVersion) {
      recoverBackground(failedPath)
      return
    }
    if (!path || path === failedPath) return
    setBackground(path, true)
  }

  function setBackground(path, instant) {
    if (instant) reloadVersion += 1
    transitionBackground("", path, path, instant, instant)
  }

  function transitionBackground(fromPath, path, finalPath, instant, force) {
    path = String(path || "").trim()
    finalPath = String(finalPath || path).trim()
    fromPath = String(fromPath || "").trim()
    if (!path || (!force && finalPath === currentBackground)) return
    if (path !== preparedBackground) preparedBackground = ""
    preparedBackgroundTimer.stop()
    lastTransitionPath = path
    // The incoming frame gates the reveal, so its size is read first.
    requestNativeSize(path)
    requestNativeSize(fromPath || displayedBackground)
    requestNativeSize(finalPath)
    currentBackground = finalPath
    backgroundVersion += 1
    failedBackground = ""
    revealStartedVersion = -1

    // OWE draws a video background and fades the last still into it. That
    // still stays on screen until OWE has the first frame and suspends this
    // layer, so the desktop does not show an empty background meanwhile. A
    // running reveal finishes on its incoming still, which OWE fades from.
    if (!instant && !root.suspended && displayedBackground && isVideo(path) && !isVideo(displayedBackground)) return

    tear.stop()
    revealGraceTimer.stop()
    finishingTransition = false

    // Video frames are not fed through the image-only reveal stack. Switching
    // instantly also avoids decoding two full videos during a transition.
    if (instant || !displayedBackground || isVideo(path) || isVideo(displayedBackground)) {
      oldBackground = ""
      incomingBackground = ""
      preparedBackground = ""
      displayedBackground = finalPath
      revealProgress = 1
      return
    }

    oldBackground = fromPath || displayedBackground
    incomingBackground = path
    revealProgress = 0
  }

  function setPendingTheme(colorsB64, shellB64) {
    pendingColorsRaw = Util.decodeBase64(colorsB64)
    pendingShellRaw = Util.decodeBase64(shellB64)
    pendingThemeVersion = backgroundVersion
    pendingThemeFallbackTimer.restart()
  }

  function applyPendingTheme() {
    // Background polling can advance backgroundVersion while a theme switch is
    // pending; the latest theme payload should still apply.
    if (pendingThemeVersion < 0) return
    pendingThemeFallbackTimer.stop()
    Commons.Color.loadColors(pendingColorsRaw)
    // Commons.Color.loadShell also refreshes Style so the type scale flips with the
    // background reveal instead of waiting for a separate reload path.
    Commons.Color.loadShell(pendingShellRaw)
    Style.scheduleRefresh()
    pendingThemeVersion = -1
    pendingColorsRaw = ""
    pendingShellRaw = ""
  }

  function transitionBackgroundWithTheme(fromPath, path, finalPath, colorsB64, shellB64) {
    transitionBackground(fromPath, path, finalPath, false, true)
    setPendingTheme(colorsB64, shellB64)
    if (!incomingBackground || revealProgress >= 1) applyPendingTheme()
  }

  // Every screen slides together, so the reveal waits until each one has
  // decoded its incoming frame. A screen that cannot decode in time, or at
  // all, does not hold the others past a short grace; it joins the running
  // reveal once its frame is ready.
  function startReveal(panel) {
    if (!incomingBackground) return
    if (revealStartedVersion === backgroundVersion) {
      panel.maskReady = true
      return
    }
    for (var other of backgrounds.instances) {
      if (!other.incomingReady()) {
        revealGraceTimer.start()
        return
      }
    }
    beginReveal()
  }

  function beginReveal() {
    if (!incomingBackground || revealStartedVersion === backgroundVersion) return
    revealGraceTimer.stop()
    revealStartedVersion = backgroundVersion
    for (var panel of backgrounds.instances) {
      if (panel.incomingReady()) panel.maskReady = true
    }
    applyPendingTheme()
    if (Hud.still) {
      finishReveal()
      return
    }
    tearStep = 0
    tear.restart()
  }

  function finishReveal() {
    if (incomingBackground) {
      // After a video was chosen during the reveal, the incoming still
      // stays until OWE takes the background.
      displayedBackground = currentBackground && !isVideo(currentBackground) ? currentBackground : incomingBackground
      finishingTransition = true
    }
    revealProgress = 1
    // A base already holding the new background stays ready, so no
    // change of ready would end the transition.
    Qt.callLater(maybeFinishTransition)
  }

  // The new picture is there at once and tears into place.
  Timer {
    id: tear
    interval: 36
    repeat: true
    onTriggered: {
      root.tearStep += 1
      if (root.tearStep < 4) return
      stop()
      root.finishReveal()
    }
  }

  // The incoming frame stays over the base until the base has drawn the new
  // background on every screen. Ending it when the first screen is ready
  // left a larger screen, still decoding, black for a moment.
  function maybeFinishTransition() {
    if (!finishingTransition || !ready) return
    incomingBackground = ""
    oldBackground = ""
    preparedBackground = ""
    finishingTransition = false
    pruneNativeSizes()
  }

  onReadyChanged: maybeFinishTransition()

  function prepareBackground(path) {
    path = String(path || "").trim()
    // Only a still that is not already on screen is worth decoding ahead.
    if (!path || isVideo(path) || path === lastTransitionPath || path === displayedBackground) return
    requestNativeSize(path)
    preparedBackground = path
    preparedBackgroundTimer.restart()
  }

  function requestNativeSize(path) {
    if (!path || String(path).charAt(0) !== "/" || isVideo(path) || nativeSizes[path] !== undefined || sizeQueue.indexOf(path) !== -1) return
    sizeQueue = sizeQueue.concat([path])
    probeNextSize()
  }

  function probeNextSize() {
    if (sizeProbe.running || sizeQueue.length === 0) return
    sizeProbe.path = sizeQueue[0]
    sizeProbe.command = [
      "bash", "-c",
      "dims=$(magick identify -ping -format '%w %h' -- \"$1\" 2>/dev/null) || dims=''; sig=$(stat -Lc '%y:%s:%i' -- \"$1\" 2>/dev/null) || sig=''; printf '%s\\n%s\\n' \"$dims\" \"$sig\"",
      "_", sizeProbe.path
    ]
    sizeProbe.running = true
  }

  // Each theme switch names fresh snapshot paths, so keep only the sizes of
  // the wallpapers still in play.
  function pruneNativeSizes() {
    var kept = {}
    var paths = [displayedBackground, incomingBackground, oldBackground, preparedBackground]
    for (var i = 0; i < paths.length; i++) {
      if (paths[i] && nativeSizes[paths[i]] !== undefined) kept[paths[i]] = nativeSizes[paths[i]]
    }
    nativeSizes = kept
  }

  function openSelector() {
    var payload = JSON.stringify({ source: "backgrounds" })

    // A cloned background may not summon the picker in-process, so it takes
    // the IPC route instead.
    if (!root.shell || !root.shell.summon("entropy.image-picker", payload))
      Util.execArgv(["entropy-shell", "shell", "summon", "entropy.image-picker", payload])
  }

  function openThemeSwitcher() {
    var payload = JSON.stringify({ source: "themes" })

    // A cloned background may not summon the picker in-process, so it takes
    // the IPC route instead.
    if (!root.shell || !root.shell.summon("entropy.image-picker", payload))
      Util.execArgv(["entropy-shell", "shell", "summon", "entropy.image-picker", payload])
  }

  Process {
    id: sizeProbe
    property string path: ""
    stdout: StdioCollector { id: sizeProbeOut }
    onExited: function(exitCode) {
      var lines = String(sizeProbeOut.text || "").split("\n")
      var parts = String(lines[0] || "").trim().split(/\s+/)
      var signature = String(lines[1] || "").trim()
      var width = exitCode === 0 ? parseInt(parts[0], 10) : 0
      var height = exitCode === 0 ? parseInt(parts[1], 10) : 0
      var known = Object.assign({}, root.nativeSizes)
      // An unreadable header records 0x0, which decodes at screen size.
      var probedSig = exitCode === 0 ? signature : ""
      if (probedSig && path.indexOf("/background-transitions/") === -1) {
        var prevSig = root.seenPathSignatures[path]
        if (prevSig !== undefined && prevSig !== probedSig) root.reloadVersion += 1
        root.seenPathSignatures[path] = probedSig
      }
      known[path] = {
        width: width > 0 ? width : 0,
        height: height > 0 ? height : 0,
        signature: probedSig
      }
      root.nativeSizes = known
      root.sizeQueue = root.sizeQueue.filter(function(queued) { return queued !== sizeProbe.path })
      root.probeNextSize()
    }
  }

  Process {
    id: readlinkProc
    command: ["readlink", "-f", root.currentBackgroundLink]
    stdout: StdioCollector {
      onStreamFinished: root.setBackground(String(text || "").trim(), false)
    }
  }

  // The link's target when it exists, or else the theme's first background,
  // so a link left dangling still finds a wallpaper.
  Process {
    id: recoverProc
    command: [
      "bash", "-c",
      'target=$(readlink -f "$1"); if [[ -e $target ]]; then echo "$target"; else ' +
      'find "$2" -maxdepth 1 -type f \\( -iname "*.jpg" -o -iname "*.jpeg" -o -iname "*.png" -o -iname "*.webp" \\) | sort | head -n 1; fi',
      "resolve", root.currentBackgroundLink, root.currentThemeBackgrounds
    ]
    stdout: StdioCollector {
      onStreamFinished: root.finishRecovery(text)
    }
  }

  ShellIpc {
    target: "background"

    function refresh(): void {
      root.refreshBackground()
    }

    function set(path: string): void {
      root.setBackground(path, false)
    }

    function setInstant(path: string): void {
      root.setBackground(path, true)
    }

    function setSuspended(value: string): void {
      root.suspended = value === "true"
    }

    function transition(fromPath: string, path: string): void {
      root.transitionBackground(fromPath, path, path, false, false)
    }

    function themeTransition(fromPath: string, path: string, finalPath: string, colorsB64: string, shellB64: string): void {
      root.transitionBackgroundWithTheme(fromPath, path, finalPath, colorsB64, shellB64)
    }

    function prepare(path: string): void {
      root.prepareBackground(path)
    }

    // Looks again whether the wallpaper may move (after `entropy-toggle still-wallpaper`) and says what it does.
    function sky(): string {
      skyOff.reload()
      if (!root.skyName) return "still"
      return root.skyName + backgrounds.instances.map(function(panel) {
        return " " + panel.modelData.name + (panel.moves.seen && !panel.moves.ready ? " cannot" : panel.moves.moving ? " moves" : " waits") + " at " + panel.moves.t.toFixed(1) + " s, " + Math.round(panel.moves.open * 100) + "% to see"
      }).join()
    }
  }

  // A prepared frame that no transition claims, say from a theme switch that
  // failed after naming it, must not hold its decoded texture indefinitely.
  Timer {
    id: preparedBackgroundTimer
    interval: 5000
    repeat: false
    onTriggered: root.preparedBackground = ""
  }

  Timer {
    id: revealGraceTimer
    interval: 250
    repeat: false
    onTriggered: root.beginReveal()
  }

  Timer {
    id: pendingThemeFallbackTimer
    interval: 300
    repeat: false
    onTriggered: root.applyPendingTheme()
  }

  Component.onCompleted: {
    var named = Quickshell.env("ENTROPY_STARTUP_BACKGROUND")
    if (named && !isVideo(named)) {
      startupBackground = named
      requestNativeSize(named)
      currentBackground = named
      displayedBackground = named
    }
    refreshBackground()
  }

  Variants {
    id: backgrounds
    model: Quickshell.screens

    PanelWindow {
      id: panel
      required property var modelData

      screen: modelData
      readonly property var moves: sky
      visible: !root.suspended
      anchors { top: true; bottom: true; left: true; right: true }

      color: "transparent"
      // Keep render updates enabled. The background layer has been observed to
      // lose its committed buffer while parked with updatesEnabled=false,
      // leaving a black desktop until entropy-shell is restarted. A still
      // wallpaper costs nothing to keep enabled. OWE manages video layers.
      updatesEnabled: true

      property bool maskReady: false
      // A function, not a binding: onStatusChanged can run before a binding
      // on the same status has caught up.
      function incomingReady() {
        return root.incomingBackground !== "" && incomingFrame.status === Image.Ready
      }
      property int readyFrames: 0
      readonly property bool backgroundReady: base.ready && readyFrames >= 2
      readonly property bool backgroundFailed: base.failed

      FrameAnimation {
        running: base.ready && panel.readyFrames < 2
        onTriggered: panel.readyFrames += 1
      }

      // Decode the wallpaper at the size this screen can show, not the size
      // it was shipped at. With PreserveAspectCrop Qt takes sourceSize as the
      // area to cover, so this is the smallest decode that still fills the
      // screen. Stock wallpapers go up to 10456x3455 (144 MB as RGBA); a
      // 1080p laptop paid all of that for the 8 MB it can display, and paid
      // it up to three times over during a transition. The images wait for
      // the window's size and the wallpaper's native size so nothing is ever
      // decoded at native size first, and a wallpaper smaller than the screen
      // is decoded at its own size rather than scaled up to cover the screen.
      readonly property bool sized: width > 0 && height > 0
      readonly property int decodeWidth: sized ? Math.ceil(width * screen.devicePixelRatio) : 0
      readonly property int decodeHeight: sized ? Math.ceil(height * screen.devicePixelRatio) : 0

      function decodeSize(path) {
        if (!sized || !path) return Qt.size(0, 0)
        var native = root.nativeSizes[path]
        // The first picture does not wait for its header to be read.
        if (native === undefined) return path === root.startupBackground ? Qt.size(decodeWidth, decodeHeight) : Qt.size(0, 0)
        if (native.width > 0 && (native.width < decodeWidth || native.height < decodeHeight)) return Qt.size(native.width, native.height)
        return Qt.size(decodeWidth, decodeHeight)
      }

      function maybeStartReveal() {
        if (!incomingReady() || root.revealProgress >= 1 || maskReady) return
        Qt.callLater(function() {
          if (!incomingReady() || root.revealProgress >= 1 || maskReady) return
          root.startReveal(panel)
        })
      }

      WlrLayershell.namespace: "entropy-background"
      WlrLayershell.layer: WlrLayer.Background
      WlrLayershell.keyboardFocus: WlrKeyboardFocus.None
      exclusionMode: ExclusionMode.Ignore

      // OWE owns video backgrounds. This layer draws stills, and stays empty
      // behind a video so OWE's own layer shows through.
      BackgroundMedia {
        id: base
        anchors.fill: parent
        path: root.displayedBackground
        version: root.reloadVersion
        cached: true
        constrainDecode: true
        decodeSize: panel.decodeSize(root.displayedBackground)
        onFailedChanged: if (failed) root.recoverBackground(path)
        onReadyChanged: panel.readyFrames = 0
      }

      Image {
        id: oldFrame
        anchors.fill: parent
        readonly property size decode: panel.decodeSize(root.oldBackground)
        source: decode.width > 0 ? root.imageUrl(root.oldBackground) : ""
        sourceSize.width: decode.width
        sourceSize.height: decode.height
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        cache: false
        smooth: true
        mipmap: true
        visible: root.oldBackground !== "" && root.revealProgress < 1
        onStatusChanged: panel.maybeStartReveal()
      }

      // Over the outgoing picture as well: a theme switch tears the new one over what was moving, not over its start.
      Uncovered { id: uncovered; screen: panel.modelData; asking: root.skyName !== "" && root.skyMoves }
      Sky {
        id: sky
        readonly property real open: uncovered.open
        // Its pictures are 14 MB until they are drawn once: under a window that covers the screen they are not read yet.
        readonly property bool shows: root.skyName !== "" && open > 0.05
        property bool seen: false
        onShowsChanged: if (shows) seen = true
        anchors.fill: parent
        name: seen ? root.skyName : ""
        ramp: root.skyRamp
        moving: root.skyMoves && open > 0.05
      }

      Item {
        id: incomingLayer
        anchors.fill: parent
        visible: root.incomingBackground !== "" && incomingFrame.status === Image.Ready && (root.revealProgress >= 1 || panel.maskReady)
        // Only the four steps of the tear draw this through a layer.
        layer.enabled: root.incomingBackground !== "" && panel.maskReady && root.tearStep < 4
        layer.effect: ShaderEffect {
          property vector2d size: Qt.vector2d(width, height)
          property real shift: [48, -28, 14, -6, 0][root.tearStep]
          property real amount: 0.5 - 0.11 * root.tearStep
          property real reach: 200 - 45 * root.tearStep
          property real roll: 13 + 97 * root.tearStep
          property real band: 20
          property color ghost: Hud.hot
          fragmentShader: Qt.resolvedUrl("../../Hud/shaders/tear.frag.qsb")
        }

        Image {
          id: incomingFrame
          anchors.fill: parent
          // The same URL and size as a prepared frame keeps its decoded
          // image, so a transition to it can reveal at once.
          readonly property string framePath: root.incomingBackground || root.preparedBackground
          readonly property size decode: panel.decodeSize(framePath)
          source: decode.width > 0 ? root.imageUrl(framePath) : ""
          sourceSize.width: decode.width
          sourceSize.height: decode.height
          fillMode: Image.PreserveAspectCrop
          asynchronous: true
          cache: false
          smooth: true
          mipmap: true
          onStatusChanged: panel.maybeStartReveal()
        }
      }

      Connections {
        target: root
        function onIncomingBackgroundChanged() {
          panel.maskReady = false
          panel.maybeStartReveal()
        }
      }

      DesktopClicks { service: root }
    }
  }

  // OWE's video layer takes no clicks, and this service's own layer is hidden
  // under it while a video plays. A clear layer above the video and below
  // every window keeps the desktop's double-clicks working meanwhile. The
  // desktop icons are such a layer themselves: a second one would cover them.
  Variants {
    model: Quickshell.screens

    PanelWindow {
      required property var modelData

      screen: modelData
      visible: root.suspended && !(modelData === Quickshell.screens[0] && !!root.shell
        && !!root.shell.services && !!root.shell.services["entropy.desktop"])
      color: "transparent"
      anchors { top: true; bottom: true; left: true; right: true }
      exclusionMode: ExclusionMode.Ignore
      WlrLayershell.namespace: "entropy-background"
      WlrLayershell.layer: WlrLayer.Bottom
      WlrLayershell.keyboardFocus: WlrKeyboardFocus.None

      DesktopClicks { service: root }
    }
  }

  // Inline components do not see this file's ids, so each one is handed the service.
  component DesktopClicks: MouseArea {
    required property var service
    anchors.fill: parent
    acceptedButtons: Qt.LeftButton | Qt.RightButton
    // One right click, as on a KDE desktop: the menu, which holds the themes too.
    onClicked: function(mouse) {
      if (mouse.button === Qt.RightButton) Util.execArgv(["entropy-menu"])
    }
    onDoubleClicked: function(mouse) {
      if (mouse.button === Qt.LeftButton) service.openSelector()
      mouse.accepted = true
    }
  }
}
