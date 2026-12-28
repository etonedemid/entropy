import QtQuick
import Qt.labs.folderlistmodel
import Quickshell
import Quickshell.Hyprland
import Quickshell.Io
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Ui
import "../entropy-tasks"
import "Places.js" as Places

// The desktop folder over the wallpaper, under every window. Click picks, double click opens, a drag moves an icon or takes
// the file elsewhere. entropy-files does everything that touches a file. Nothing here runs while nobody does anything.
Item {
  id: root

  property var shell: null
  // docs/files.md. Where it does not start, the script that it came from.
  property string helper: "/usr/bin/entropy-files"
  readonly property string older: "/usr/lib/entropy/files/files.py"
  function fallBack() { if (helper !== older) { helper = older; Qt.callLater(rescan) } }
  readonly property string statePath: Quickshell.env("HOME") + "/.local/state/entropy/desktop.json"

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }
  Programs { id: programs }

  // ---------------------------------------------------------- the folder

  property string folder: ""
  property string stamp: ""              // which folder this is, "" while there is none: a new one of the same name is watched anew
  property var items: []
  property bool again: false
  property var afterThis: []
  property var afterNext: []

  // `then` waits for a listing that began after it was asked for: one that is under way may not know the change yet.
  function rescan(then) {
    if (scan.running) {
      again = true
      if (then) afterNext = afterNext.concat([then])
    } else {
      if (then) afterThis = afterThis.concat([then])
      scan.running = true
    }
  }

  Process {
    id: scan
    property bool began: false
    command: [root.helper, "list"]
    stdout: StdioCollector { id: found }
    onStarted: began = true
    // One that could not start says nothing but that it does not run.
    onRunningChanged: if (!running) { if (!began) root.fallBack(); began = false }
    onExited: function(code) {
      try {
        var listed = JSON.parse(found.text)
        root.folder = listed.folder
        if (listed.stamp !== root.stamp) {
          root.stamp = "-"
          Qt.callLater(function() { root.stamp = listed.stamp })
        }
        if (listed.growing) growing.restart()
        if (JSON.stringify(listed.items) !== JSON.stringify(root.items)) root.items = listed.items
      } catch (e) { console.warn("entropy.desktop: cannot list the desktop folder:", e); root.fallBack() }
      var then = root.afterThis
      root.afterThis = root.afterNext
      root.afterNext = []
      if (root.again) { root.again = false; Qt.callLater(root.rescan) }
      then.forEach(function(f) { f() })
    }
  }

  // They only say that something changed: in the folder, and above it, where it can go away and come back.
  FolderListModel {
    id: watch
    folder: root.folder && root.stamp && root.stamp !== "-" ? Util.fileUrl(root.folder) : ""
    showDirs: true
    showDotAndDotDot: false
  }
  FolderListModel {
    id: above
    folder: root.folder ? Util.fileUrl(root.folder.replace(/\/[^\/]*$/, "") || "/") : ""
    showFiles: false
    showHidden: true
    showDotAndDotDot: false
  }
  component Told: Connections {
    function onModelReset() { settle.restart() }
    function onRowsInserted() { settle.restart() }
    function onRowsRemoved() { settle.restart() }
    function onDataChanged() { settle.restart() }
  }
  Told { target: root.folder ? watch : null }
  Told { target: root.folder ? above : null }
  Timer { id: settle; interval: 150; onTriggered: root.rescan() }
  // A picture that is still being written: nobody says when it is done.
  Timer { id: growing; interval: 2500; onTriggered: root.rescan() }

  Component.onCompleted: rescan()

  function itemOf(name) {
    for (var i = 0; i < items.length; i++) if (items[i].name === name) return items[i]
    return null
  }

  // An icon by its name. What was found once is not looked for again: every new listing asks for all of them.
  readonly property var known: Places.map()
  function icon(name) { return known[name] || (known[name] = Quickshell.iconPath(name, true)) }

  function artOf(item) {
    if (item.kind === "launcher") return programs.iconOf(item, item.id)
    for (var i = 0; i < item.icons.length; i++) {
      var path = item.icons[i].charAt(0) === "/" ? Util.fileUrl(item.icons[i]) : icon(item.icons[i])
      if (path) return path
    }
    return icon("text-x-generic")
  }

  // One run of the helper. `then` gets what it printed, once the folder has been read again. `input` is for lists of any length.
  property int jobs: 0
  Component {
    id: job
    Process {
      id: process
      property var then: null
      property string input: ""
      property bool over: false
      property bool began: false
      // One that could not start says nothing but that it does not run.
      property Timer late: Timer { interval: 300; onTriggered: process.finish(0) }
      function finish(code) {
        if (over) return
        over = true
        root.jobs--
        // Nor could one that lacks a library (127). It has done nothing yet, so the script may do it.
        if ((!began || code === 127) && command[0] !== root.older) {
          root.fallBack()
          root.run(command.slice(1), then, input)
          destroy()
          return
        }
        var got = null, next = then
        // It may have failed with one file and done the others.
        try { if (said.text !== "") got = JSON.parse(said.text) } catch (e) { console.warn("entropy.desktop: " + command[1] + ": " + e) }
        root.rescan(got && next ? function() { next(got) } : null)
        destroy()
      }
      stdout: StdioCollector { id: said }
      stdinEnabled: input !== ""
      onStarted: { began = true; if (input !== "") { write(input); stdinEnabled = false } }
      onExited: function(code) { finish(code) }
      onRunningChanged: if (!running) late.start()
    }
  }
  function run(args, then, input) {
    jobs++
    job.createObject(root, { command: [helper].concat(args), then: then || null, input: input || "", running: true })
  }

  // What starts here must not live and die with the shell.
  function open(list) {
    if (list.length === 0) return
    var programsOnly = list.filter(function(item) { return item.kind === "launcher" && !item.off })
    if (programsOnly.length && shell && shell.appLibrary) shell.appLibrary.beginLaunchFeedback(programsOnly[0].label)
    Util.execArgv(["uwsm-app", "--", helper, "open"].concat(list.map(function(item) { return item.path })))
  }

  // ---------------------------------------------------------- what stays

  property var saved: Places.map()
  property bool shown: true

  FileView {
    id: state
    path: root.statePath
    blockLoading: true
    printErrors: false
    atomicWrites: true
    onLoaded: {
      try {
        var was = JSON.parse(text())
        root.saved = Places.map(Util.isPlainObject(was.places) ? was.places : null)
        root.shown = was.shown !== false
      } catch (e) { console.warn("entropy.desktop: " + root.statePath + " cannot be read, starting over") }
    }
  }
  function keep(places) {
    var names = Object.keys(places)
    // A name that is gone keeps its place for a while: many programs save a file by replacing it.
    if (names.length > 400) names.forEach(function(name) { if (!itemOf(name)) delete places[name] })
    saved = places
    state.setText(JSON.stringify({ version: 1, shown: shown, places: saved }, null, 1) + "\n")
  }
  function show(yes) { shown = yes; keep(Places.map(saved)) }

  ShellIpc {
    target: "desktop"
    function toggle(): void { root.show(!root.shown) }
    function arrange(): void { root.keep(Places.map()) }
    function refresh(): void { root.rescan() }
  }

  // ---------------------------------------------------------- the surface

  Variants {
    model: Quickshell.screens.length > 0 ? [Quickshell.screens[0]] : []

    PanelWindow {
      id: panel
      required property var modelData

      screen: modelData
      anchors { top: true; bottom: true; left: true; right: true }
      color: "transparent"
      WlrLayershell.namespace: "entropy-desktop"
      WlrLayershell.layer: WlrLayer.Bottom
      // Only once somebody clicks here, so that a starting shell takes no window's keyboard.
      // Hyprland gives a layer that may have the keyboard all of it as soon as the pointer is over it. So the desktop asks for it
      // on a click, holds it loosely then, and may not have it any more once something else took it. The window from before is
      // told first: Hyprland would count it as active still, and a click on it would not give the keyboard back.
      property int hold: WlrKeyboardFocus.None
      WlrLayershell.keyboardFocus: hold
      function wake() {
        if (keys.here || waking.running) return
        Hyprland.dispatch("function() if hl.plugin.entropy_windows then hl.plugin.entropy_windows.unfocus() end end")
        waking.wait(Hyprland.activeToplevel ? 100 : 0)
      }
      Timer {
        id: waking
        function wait(ms) { interval = ms; restart() }
        onTriggered: {
          if (panel.hold === WlrKeyboardFocus.None) {
            panel.hold = WlrKeyboardFocus.Exclusive
            wait(400)
          } else keys.settled()
        }
      }
      // It gives no keyboard to a window that opens meanwhile, either.
      Connections {
        target: keys.here || waking.running ? Hyprland : null
        function onRawEvent(event) {
          if (event.name === "activewindow" && waking.running && panel.hold === WlrKeyboardFocus.None) waking.wait(0)
          if (event.name !== "openwindow" || !keys.here) return
          var opened = event.parse(4), space = Hyprland.focusedWorkspace       // address, workspace, class, title
          // Not one that opens out of sight, nor KDE's progress window, which 20-windows.lua keeps from the keyboard.
          if (space && opened[1] !== space.name || /^(Copying|Moving|Deleting|Trashing) — /.test(opened[3])) return
          menu.left = false
          panel.hold = WlrKeyboardFocus.None
          Hyprland.dispatch("hl.dsp.focus({ window = \"address:0x" + opened[0] + "\" })")
        }
      }

      readonly property int cellW: Hud.cw * 14
      readonly property int cellH: Hud.ch * 6
      readonly property int edge: Hud.cw
      readonly property int cols: Math.max(1, Math.floor((width - 2 * edge) / cellW))
      readonly property int rows: Math.max(1, Math.floor((height - 2 * edge) / cellH))
      readonly property bool measured: width > cellW && height > cellH

      // More than fits: the last cell says how many, and opens the folder. Its name is "", which no file has. Who has a place
      // already keeps it.
      readonly property var names: {
        if (!root.shown || !measured) return []
        var all = root.items.map(function(item) { return item.name }), room = cols * rows
        if (all.length <= room) return all
        var seated = Places.map()
        all.filter(function(name) { return root.saved[name] !== undefined })
          .concat(all.filter(function(name) { return root.saved[name] === undefined }))
          .slice(0, room - 1).forEach(function(name) { seated[name] = true })
        return all.filter(function(name) { return seated[name] === true }).concat([""])
      }
      readonly property var at: Places.place(names, root.saved, cols, rows)
      // A place once given stays, so that what comes and goes moves nobody else.
      onAtChanged: remember.restart()
      Timer {
        id: remember
        interval: 800
        onTriggered: {
          var fresh = Places.map()
          for (var name in panel.at) if (name !== "" && root.saved[name] === undefined) fresh[name] = panel.at[name]
          if (Object.keys(fresh).length) panel.put(fresh)
        }
      }

      function put(next) {
        root.keep(Places.give(root.saved, next, function(name) { return root.itemOf(name) !== null }))
      }
      function cellAt(x, y) {
        return { c: Math.max(0, Math.min(cols - 1, Math.floor((x - edge) / cellW))), r: Math.max(0, Math.min(rows - 1, Math.floor((y - edge) / cellH))) }
      }
      // New things go where the hand was, or next to it.
      function settleAt(list, cell) {
        var taken = Places.map(), next = Places.map()
        for (var name in at) if (list.indexOf(name) < 0) taken[Places.key(at[name].c, at[name].r)] = true
        // While the icons are off nobody stands anywhere, but they come back.
        if (!root.shown) root.items.forEach(function(item) { if (list.indexOf(item.name) < 0 && root.saved[item.name]) taken[root.saved[item.name]] = true })
        list.forEach(function(name) {
          var free = Places.nearest(cell, taken, panel.cols, panel.rows)
          if (!free) return
          next[name] = free
          taken[Places.key(free.c, free.r)] = true
        })
        put(next)
      }

      // ---- what is picked

      property var picked: Places.map()
      property int hand: 0                              // counts what the person picks; a job that ends later leaves that alone
      property string current: ""
      property string hover: "\n"                       // no file is called that, and "" is the last cell
      property string editing: ""
      readonly property var pickedItems: root.items.filter(function(item) { return panel.picked[item.name] === true })
      onNamesChanged: {
        var left = Places.map()
        names.forEach(function(name) { if (picked[name]) left[name] = true })
        picked = left
        if (names.indexOf(current) < 0) current = ""
        if (names.indexOf(editing) < 0) editing = ""
        hover = "\n"
      }
      function pick(list) {
        var next = Places.map()
        list = list.filter(function(name) { return names.indexOf(name) >= 0 })        // never one that nobody sees
        list.forEach(function(name) { next[name] = true })
        picked = next
        current = list.length ? list[list.length - 1] : ""
        hand++
      }
      function pickNew(list, was) { if (hand === was) pick(list) }
      function flip(name) {
        var next = Places.map(picked)
        if (next[name]) delete next[name]
        else next[name] = true
        picked = next
        current = name
        hand++
      }
      function nameAt(x, y) {
        for (var i = tiles.count - 1; i >= 0; i--) {
          var tile = tiles.itemAt(i)
          if (tile && tile.holds(x - tile.x, y - tile.y)) return tile.modelData
        }
        return null
      }
      function tileOf(name) {
        for (var i = 0; i < tiles.count; i++) if (tiles.itemAt(i) && tiles.itemAt(i).modelData === name) return tiles.itemAt(i)
        return null
      }
      function openPicked() {
        if (picked[""]) root.open([{ path: root.folder, kind: "folder" }])
        root.open(pickedItems)
      }
      function paths(items) { return items.map(function(item) { return item.path }) }
      function trash(items) { if (items.length) root.run(["trash"].concat(paths(items))) }
      function copy(items) { if (items.length) root.run(["copy"].concat(paths(items))) }
      function edit(name) { if (names.indexOf(name) >= 0 && root.itemOf(name)) { pick([name]); editing = name } }
      function endEdit(save) {
        var tile = tileOf(editing), item = root.itemOf(editing), typed = tile ? tile.typed : ""
        editing = ""
        keys.forceActiveFocus()
        if (!save || !item || typed.trim() === "" || typed === item.label) return
        var place = at[item.name], was = hand
        // The new name at once; the next listing says what became of it.
        root.items = root.items.map(function(was) { return was === item ? Object.assign({}, was, { label: typed }) : was })
        root.run(["rename", item.path, typed], function(names) {
          if (names[0] !== item.name && place) panel.settleAt(names, place)
          panel.pickNew(names, was)
        })
      }
      function newFolder(cell) {
        var was = hand
        root.run(["folder", strings.t("newFolderName")], function(names) {
          panel.settleAt(names, cell)
          Qt.callLater(function() { if (panel.hand === was) panel.edit(names[0]) })
        })
      }
      function paste(cell) {
        var was = hand
        if (root.folder) root.run(["paste", root.folder], function(names) { panel.settleAt(names, cell); panel.pickNew(names, was) })
      }

      Repeater {
        id: tiles
        // Keeps the tiles that stay, and with them a name that is being typed.
        model: ScriptModel { values: panel.names }
        Tile {
          required property string modelData
          readonly property var item: root.itemOf(modelData)
          readonly property var cell: panel.at[modelData] || null
          visible: cell !== null
          x: cell ? panel.edge + cell.c * panel.cellW : 0
          y: cell ? panel.edge + cell.r * panel.cellH : 0
          z: picked ? 1 : 0
          width: panel.cellW
          height: panel.cellH
          label: item ? item.label : strings.t("more").arg(root.items.length - panel.names.length + 1)
          art: item ? root.artOf(item) : root.icon("folder")
          picture: item ? item.picture : ""
          written: item ? item.written : ""
          off: !!item && item.off
          lit: panel.hover === modelData && area.containsMouse
          picked: panel.picked[modelData] === true
          taking: drops.into === modelData
          editing: panel.editing !== "" && panel.editing === modelData
          onNamed: panel.endEdit(true)
          onGaveUp: panel.endEdit(false)
        }
      }

      Rectangle {
        id: band
        property point from: Qt.point(0, 0)
        property var before: Places.map()
        property bool on: false
        visible: on
        color: "transparent"
        border.width: Hud.px
        border.color: Hud.text
        function stretch(x, y) {
          band.x = Math.min(from.x, x); band.y = Math.min(from.y, y)
          band.width = Math.abs(x - from.x); band.height = Math.abs(y - from.y)
          var next = Places.map(before)
          for (var i = 0; i < tiles.count; i++) {
            var tile = tiles.itemAt(i)
            if (tile.meets({ x: band.x - tile.x, y: band.y - tile.y, width: band.width, height: band.height })) next[tile.modelData] = true
          }
          if (Object.keys(next).sort().join("/") !== Object.keys(panel.picked).sort().join("/")) { panel.picked = next; panel.hand++ }
        }
      }

      // ---- the pointer

      MouseArea {
        id: area
        anchors.fill: parent
        z: -1
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        property string held: ""
        property bool holding: false
        property bool wasPicked: false
        property point from: Qt.point(0, 0)

        onPressed: function(mouse) {
          menu.open = false
          if (panel.editing !== "") panel.endEdit(true)
          panel.hand++
          keys.forceActiveFocus()
          var name = panel.nameAt(mouse.x, mouse.y), more = (mouse.modifiers & Qt.ControlModifier) !== 0
          from = Qt.point(mouse.x, mouse.y)
          holding = false
          if (name === null) {
            if (!more) panel.pick([])
            if (mouse.button !== Qt.LeftButton) return
            band.before = Places.map(panel.picked)
            band.from = from
            band.width = band.height = 0
            band.on = true
            return
          }
          wasPicked = panel.picked[name] === true
          if (mouse.button === Qt.RightButton) { if (!wasPicked) panel.pick([name]); return }
          if (more) { panel.flip(name); return }
          if (!wasPicked) panel.pick([name])
          panel.current = name
          held = name
          holding = true
          var tile = panel.tileOf(name)
          ghost.Drag.imageSource = ""
          tile.grabToImage(function(got) { ghost.Drag.imageSource = got.url })
          ghost.Drag.hotSpot = Qt.point(mouse.x - tile.x, mouse.y - tile.y)
        }
        onPositionChanged: function(mouse) {
          var name = panel.nameAt(mouse.x, mouse.y)
          panel.hover = name === null ? "\n" : name
          if (band.on) { band.stretch(mouse.x, mouse.y); return }
          if (!holding || held === "" || Math.abs(mouse.x - from.x) + Math.abs(mouse.y - from.y) < 10) return
          holding = false
          ghost.lead = held
          ghost.names = Object.keys(panel.picked).filter(function(n) { return n !== "" })
          ghost.Drag.mimeData = { "text/uri-list": panel.paths(panel.pickedItems).map(function(p) { return p.indexOf("file://") === 0 ? p : Util.fileUrl(p) }).join("\r\n") }
          ghost.Drag.active = true
        }
        onReleased: function(mouse) {
          band.on = false
          panel.wake()                                   // not at the press: that would end a drag before it began
          if (holding && wasPicked && mouse.button === Qt.LeftButton) panel.pick([held])
          holding = false
        }
        onCanceled: { band.on = false; holding = false }
        onExited: panel.hover = "\n"
        onClicked: function(mouse) {
          if (mouse.button !== Qt.RightButton) return
          var name = panel.nameAt(mouse.x, mouse.y)
          if (name === null) { menu.forDesktop(mouse.x, mouse.y); return }
          if (!panel.picked[name]) panel.pick([name])
          menu.forPicked(mouse.x, mouse.y)
        }
        onDoubleClicked: function(mouse) {
          if (mouse.button !== Qt.LeftButton || mouse.modifiers & Qt.ControlModifier) return
          holding = false
          if (panel.nameAt(mouse.x, mouse.y) !== null) panel.openPicked()
          else root.chooseBackground()
        }
      }

      Item {
        id: ghost
        property string lead: ""
        property var names: []
        Drag.dragType: Drag.Automatic
        Drag.supportedActions: Qt.CopyAction | Qt.MoveAction | Qt.LinkAction
        Drag.proposedAction: Qt.MoveAction
        Drag.onDragFinished: { ghost.Drag.active = false; ghost.names = []; ghost.lead = "" }
      }

      DropArea {
        id: drops
        anchors.fill: parent
        z: -1
        property string into: "\n"
        function target(x, y) {
          var name = panel.nameAt(x, y), item = name ? root.itemOf(name) : null
          return item && item.kind === "folder" && ghost.names.indexOf(name) < 0 ? name : "\n"
        }
        onEntered: function(drag) { drag.accepted = drag.hasUrls }
        onPositionChanged: function(drag) { into = target(drag.x, drag.y) }
        onExited: into = "\n"
        onDropped: function(drop) {
          var inside = target(drop.x, drop.y)
          into = "\n"
          if (ghost.lead !== "" && inside === "\n") {
            var was = panel.at[ghost.lead], spot = ghost.Drag.hotSpot
            var to = { c: Math.round((drop.x - spot.x - panel.edge) / panel.cellW), r: Math.round((drop.y - spot.y - panel.edge) / panel.cellH) }
            if (was) panel.put(Places.move(panel.at, ghost.names, to.c - was.c, to.r - was.r, panel.cols, panel.rows))
            drop.accept(Qt.MoveAction)
            panel.wake()
            return
          }
          var urls = []
          for (var i = 0; i < drop.urls.length; i++) urls.push(String(drop.urls[i]))
          // Never "moved": whoever gave it would delete its own.
          drop.accept(Qt.CopyAction)
          if (urls.length && root.folder) menu.forDrop(drop.x, drop.y, urls, inside === "\n" ? "" : root.itemOf(inside).path)
        }
      }

      // ---- the keyboard

      Item {
        id: keys
        focus: true
        readonly property bool here: {
          var mine = Window.active, menus = column.Window.active      // both are read, so that either one says when it changes
          return mine || menus
        }
        onHereChanged: Qt.callLater(settled)
        function settled() {
          if (!here && waking.running && panel.hold === WlrKeyboardFocus.Exclusive) return           // it is on its way
          waking.stop()
          panel.hold = here ? WlrKeyboardFocus.OnDemand : WlrKeyboardFocus.None
          if (here) { menu.left = false; return }
          // A menu that closes takes the keyboard with it.
          if (menu.left) { menu.left = false; panel.wake(); return }
          menu.open = false
          if (panel.editing !== "") panel.endEdit(true)
        }
        Keys.onPressed: function(event) {
          event.accepted = true
          if (menu.open) { menu.typed(event); return }
          var arrow = { [Qt.Key_Left]: [-1, 0], [Qt.Key_Right]: [1, 0], [Qt.Key_Up]: [0, -1], [Qt.Key_Down]: [0, 1] }[event.key]
          var enter = event.key === Qt.Key_Return || event.key === Qt.Key_Enter, ctrl = (event.modifiers & Qt.ControlModifier) !== 0
          if (arrow) {
            var next = panel.current !== "" ? Places.neighbor(panel.at, panel.current, arrow[0], arrow[1]) : Places.first(panel.at)
            if (next !== null) panel.pick([next])
          } else if (enter) panel.openPicked()
          else if (event.key === Qt.Key_Escape) panel.pick([])
          else if (event.key === Qt.Key_F2) { if (panel.pickedItems.length === 1) panel.edit(panel.pickedItems[0].name) }
          else if (event.key === Qt.Key_Delete && !(event.modifiers & Qt.ShiftModifier)) panel.trash(panel.pickedItems)
          else if (ctrl && event.key === Qt.Key_A) panel.pick(panel.names)
          else if (ctrl && event.key === Qt.Key_C) panel.copy(panel.pickedItems)
          else if (ctrl && event.key === Qt.Key_V) panel.paste(panel.at[panel.current] || { c: 0, r: 0 })
          else event.accepted = false
        }
      }

      // ---- the menu

      PopupWindow {
        id: menu
        property bool open: false
        property var rows: []
        property int lit: -1
        property int serial: 0

        function show(x, y, list) {
          rows = list.filter(function(row) { return row !== null })
          lit = -1
          left = false
          anchor.rect.x = Math.round(x)
          anchor.rect.y = Math.round(y)
          open = true
        }
        function step(by) {
          var i = lit
          do { i = (i < 0 ? (by > 0 ? 0 : rows.length - 1) : (i + by + rows.length) % rows.length) } while (rows[i].line)
          lit = i
        }
        function typed(event) {
          event.accepted = true
          if (event.key === Qt.Key_Escape) leave()
          else if (event.key === Qt.Key_Down || event.key === Qt.Key_Tab) step(1)
          else if (event.key === Qt.Key_Up || event.key === Qt.Key_Backtab) step(-1)
          else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) press()
        }
        property bool left: false
        // The keyboard goes with the menu, and while the pointer rests nobody is told. So it is taken back.
        function leave() { left = true; open = false; regain.restart() }
        Timer {
          id: regain
          interval: 60
          onTriggered: {
            if (!menu.left) return
            menu.left = false
            panel.hold = WlrKeyboardFocus.Exclusive
            waking.wait(120)
          }
        }
        function press() { if (lit >= 0) { var row = rows[lit]; leave(); row.run() } }

        function forPicked(x, y) {
          // The menu is about these, whatever is picked by the time a row is chosen.
          var list = panel.pickedItems, one = list.length === 1 ? list[0] : null
          if (list.length === 0) return
          var file = one && (one.kind === "file" || one.kind === "untrusted")
          show(x, y, [
            { text: "open", run: function() { root.open(list) } },
            file ? { text: "openWith", more: true, run: function() { menu.forApps(x, y, one) } } : null,
            one && one.kind === "untrusted" ? { text: "allow", run: function() { root.run(["allow", one.path]) } } : null,
            { line: true },
            one ? { text: "rename", run: function() { panel.edit(one.name) } } : null,
            { text: "copy", run: function() { panel.copy(list) } },
            { text: "trash", run: function() { panel.trash(list) } }
          ])
        }
        function forApps(x, y, item) {
          var mine = ++serial
          root.run(["apps", item.path], function(all) {
            if (mine !== menu.serial) return
            var apps = all.slice(0, 12)
            menu.show(x, y, apps.length === 0 ? [{ text: "noApps", run: function() {} }] : apps.map(function(app) {
              return { name: app.name, run: function() { Util.execArgv(["uwsm-app", "--", root.helper, "with", app.id, item.path]) } }
            }))
          })
        }
        function forDrop(x, y, urls, into) {
          function doing(how) {
            return function() {
              var was = panel.hand
              root.run(["take", how, into || root.folder], function(names) {
                if (!into) { panel.settleAt(names, panel.cellAt(x, y)); panel.pickNew(names, was) }
              }, JSON.stringify(urls))
            }
          }
          panel.wake()
          show(x, y, [{ text: "moveHere", run: doing("move") }, { text: "copyHere", run: doing("copy") }, { text: "linkHere", run: doing("link") }])
        }
        function forDesktop(x, y) {
          spot = Qt.point(x, y)
          clipboard.running = true
        }
        property point spot: Qt.point(0, 0)
        function forDesktopWith(files) {
          var x = spot.x, y = spot.y, cell = panel.cellAt(x, y), here = root.folder !== ""
          show(x, y, [
            here ? { text: "newFolder", run: function() { panel.newFolder(cell) } } : null,
            here && files ? { text: "paste", run: function() { panel.paste(cell) } } : null,
            here ? { text: "openFolder", run: function() { root.open([{ path: root.folder, kind: "folder" }]) } } : null,
            here ? { text: "terminal", run: function() { Util.execArgv(["uwsm-app", "--", "xdg-terminal-exec", "--dir=" + root.folder]) } } : null,
            here ? { line: true } : null,
            here ? { text: "icons", mark: root.shown, run: function() { root.show(!root.shown) } } : null,
            here && root.shown ? { text: "arrange", run: function() { root.keep(Places.map()) } } : null,
            { line: true },
            { text: "background", run: function() { root.chooseBackground() } },
            { text: "menu", run: function() { Util.execArgv(["entropy-menu"]) } }
          ])
        }

        visible: open
        color: "transparent"
        implicitWidth: Hud.cw * rows.reduce(function(most, row) {
          return Math.max(most, (row.name || (row.text ? strings.t(row.text) : "")).length)
        }, 14) + Hud.cw * 8
        implicitHeight: column.implicitHeight + Style.space(6) * 2
        anchor {
          window: panel
          rect.width: 1
          rect.height: 1
          edges: Edges.Top | Edges.Left
          gravity: Edges.Bottom | Edges.Right
          adjustment: PopupAdjustment.Flip | PopupAdjustment.Slide
        }

        Scrap {
          anchors.fill: parent
          floating: true
          restless: false
          shown: menu.open
          seed: menu.rows.length + 3
          // While the menu is open the keyboard is its own.
          focus: true
          Keys.onPressed: function(event) { menu.typed(event) }
          Column {
            id: column
            x: Style.space(6)
            y: Style.space(6)
            width: parent.width - 2 * x
            Repeater {
              model: menu.rows
              Item {
                id: row
                required property var modelData
                required property int index
                width: column.width
                height: modelData.line ? Hud.ch / 2 : Hud.row
                Dashes { visible: !!row.modelData.line; width: parent.width; anchors.verticalCenter: parent.verticalCenter; seed: row.index + 9 }
                Choice {
                  visible: !row.modelData.line
                  width: parent.width
                  label: !row.modelData.name
                  text: row.modelData.name || (row.modelData.text ? strings.t(row.modelData.text) : "")
                  value: row.modelData.more ? "›" : row.modelData.mark === undefined ? "" : row.modelData.mark ? "[x]" : "[ ]"
                  lit: menu.lit === row.index
                  onPointed: menu.lit = row.index
                  onClicked: { menu.lit = row.index; menu.press() }
                }
              }
            }
          }
        }
      }
      Process {
        id: clipboard
        command: ["timeout", "1", "wl-paste", "-l"]
        stdout: StdioCollector { id: kinds }
        onExited: menu.forDesktopWith(kinds.text.split("\n").indexOf("text/uri-list") >= 0)
      }

      // A copy that takes longer says so.
      Scrap {
        id: busy
        property bool long: false
        visible: long && root.jobs > 0
        restless: false
        x: panel.width - width - Hud.cw * 2
        y: panel.height - height - Hud.cw * 2
        width: working.width + Hud.cw * 2
        height: Hud.row
        Status { id: working; x: Hud.cw; anchors.verticalCenter: parent.verticalCenter; is: "busy" }
        Timer { interval: 700; running: root.jobs > 0; onTriggered: busy.long = true; onRunningChanged: if (!running) busy.long = false }
      }
    }
  }

  function chooseBackground() {
    var payload = JSON.stringify({ source: "backgrounds" })
    if (!shell || !shell.summon("entropy.image-picker", payload)) Util.execArgv(["entropy-shell", "shell", "summon", "entropy.image-picker", payload])
  }
}
