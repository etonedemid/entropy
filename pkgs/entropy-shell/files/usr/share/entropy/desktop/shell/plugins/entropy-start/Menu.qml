import QtQuick
import Quickshell
import Quickshell.Hyprland
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import qs.Hud
import "Search.js" as Search
// The taskbar already knows the pins and which icon stands for which program.
import "../entropy-tasks/Model.js" as Tasks

// What stands inside the start menu: the prompt, the programs at the left, places, system and leave at the right.
// Nothing here runs while the menu is closed.
Item {
  id: menu

  property QtObject bar: null
  property var words: null
  property bool shown: false
  signal dismissed()
  readonly property alias prompt: input

  readonly property var apps: bar && bar.shell ? bar.shell.appLibrary : null
  readonly property string home: Quickshell.env("HOME")
  readonly property string runtimeDir: Quickshell.env("XDG_RUNTIME_DIR")
  readonly property int sideWidth: Hud.cw * 23
  readonly property int bodyTop: Hud.row + Hud.cw + 6
  readonly property int bodyHeight: Math.floor((height - bodyTop - 44) / Hud.row) * Hud.row

  property var taskbar: null
  property var all: []               // every program, by name
  property var pinned: []            // the ones on the bar, in its order
  property var rows: []              // the left column: { head }, { gap } or { entry, letter }
  property int at: -1                // the cursor's row on the left
  property int column: 0
  property int sideAt: 0             // and among the things at the right
  property var context: null         // the program whose own menu is open
  property var contextItems: []
  property int contextAt: 0
  property string pending: ""        // "logout", "restart" or "off", waiting for a yes
  property string warning: ""

  // What the last look found: the folders that are there, whether sleep is off, whether an update runs.
  property var found: ["", "", "", "", ""]
  property bool noSleep: false
  property bool updating: false
  property bool nvidia: false      // only an NVIDIA card has a panel to open

  readonly property var places: ["home", "downloads", "documents", "pictures", "projects"]
    .map(function(id, i) { return { id: "place." + id, path: menu.found[i] || "" } })
    .filter(function(place) { return place.path !== "" })

  readonly property var side: [{ head: "section.places" }].concat(places,
    [{ gap: true }, { head: "section.system" }],
    (nvidia ? ["settings", "gpu", "checkpoints", "update", "about"] : ["settings", "checkpoints", "update", "about"]).map(function(id) { return { id: "system." + id } }),
    [{ gap: true }, { head: "section.leave" }],
    (noSleep ? ["lock", "logout", "restart", "off"] : ["lock", "sleep", "logout", "restart", "off"]).map(function(id) { return { id: "leave." + id } }))
  readonly property var choices: side.filter(function(row) { return !!row.id }).map(function(row) { return row.id })

  // ------------------------------------------------------------- the list

  function findTaskbar() {
    var list = bar && typeof bar.moduleWidgets === "function" ? bar.moduleWidgets("entropy.tasks") : []
    return list.length ? list[0] : null
  }

  function refresh(keep) {
    var entry = keep && rows[at] ? rows[at].entry : null
    var y = list.contentY
    nvidia = readJson(gpuFile).present === true
    taskbar = findTaskbar()
    all = apps ? apps.sortedEntries("").map(function(row) { return row.entry }) : []
    pinned = taskbar ? taskbar.items.filter(function(item) { return item.pinned && item.entry })
      .map(function(item) { return item.entry }) : []
    rebuild()
    if (!entry) return
    for (var i = 0; i < rows.length; i++)
      if (rows[i].entry && rows[i].entry.id === entry.id) { at = i; break }
    list.forceLayout()
    list.contentY = Math.max(0, Math.min(y, list.contentHeight - list.height))
  }

  function rebuild() {
    var query = input.text.trim()
    var out = []
    if (query !== "") {
      var set = {}
      pinned.forEach(function(entry) { set[entry.id] = true })
      var hits = apps ? Search.rank(query, function(q) { return apps.sortedEntries(q) }, all, set) : []
      if (hits.length) out.push({ head: "section.found" })
      hits.forEach(function(entry) { out.push({ entry: entry, letter: "" }) })
      var pages = words ? Search.pages(query, function(id) { return words.t("page." + id) }) : []
      if (pages.length) {
        if (hits.length) out.push({ gap: true })
        out.push({ head: "section.system" })
        pages.forEach(function(page) {
          out.push({ entry: { id: "page." + page[0], name: words.t("page." + page[0]), page: page[0], mark: page[1], actions: [] }, letter: "" })
        })
      }
    } else {
      if (pinned.length) {
        out.push({ head: "section.pinned" })
        pinned.forEach(function(entry) { out.push({ entry: entry, letter: "" }) })
        out.push({ gap: true })
      }
      if (all.length) out.push({ head: "section.all" })
      var last = ""
      all.forEach(function(entry) {
        var mark = Search.letter(entry.name)
        out.push({ entry: entry, letter: mark !== last ? mark : "" })
        last = mark
      })
    }
    context = null
    rows = out
    at = step(-1, 1)
    list.positionViewAtBeginning()
  }

  // The next program from a row, going down or up and around.
  function step(from, way) {
    for (var n = 1; n <= rows.length; n++) {
      var i = ((from + way * n) % rows.length + rows.length) % rows.length
      if (rows[i].entry) return i
    }
    return -1
  }

  // Keeps the cursor in sight, with the heading above it where there is one.
  function reveal(i) {
    if (i < 0) return
    list.forceLayout()
    if (i <= 1) { list.positionViewAtBeginning(); return }
    if (rows[i - 1].head) list.positionViewAtIndex(i - 1, ListView.Contain)
    list.positionViewAtIndex(i, ListView.Contain)
  }

  function moveTo(i) {
    if (i < 0) return
    gate.reset()
    at = i
    reveal(i)
  }

  function move(way) {
    if (column === 1) {
      gate.reset()
      sideAt = (sideAt + way + choices.length) % choices.length
    } else moveTo(step(at, way))
  }

  function page(way) {
    if (column === 1) { sideAt = way > 0 ? choices.length - 1 : 0; return }
    var i = at
    for (var n = 0; n < 10; n++) {
      var next = step(i, way)
      if (way > 0 ? next <= i : next >= i) break
      i = next
    }
    moveTo(i)
  }

  function jump(letter) {
    for (var i = 0; i < rows.length; i++) {
      if (rows[i].letter !== letter) continue
      gate.reset()
      column = 0
      at = i
      list.forceLayout()
      list.positionViewAtIndex(i, ListView.Beginning)
      return true
    }
    return false
  }

  function iconOf(entry) {
    if (!entry) return ""
    if (entry.page) return AppIcons.file(entry.mark)
    var name = Tasks.tableIcon(AppIcons.table, [entry.id, entry.startupClass])
    if (name) return AppIcons.file(name)
    var path = entry.icon && apps ? String(apps.iconSource(entry.icon)) : ""
    return path !== "" && path.indexOf("application-x-executable") < 0 ? path : AppIcons.file("window")
  }


  // ------------------------------------------------------------- doing

  // Where a page of the desktop opens: its panel on the bar, or its part of the menu.
  function openPage(page) {
    var panels = { displays: "entropy.monitor", sound: "entropy.audio", network: "entropy.network", bluetooth: "entropy.bluetooth" }
    if (panels[page]) return panelOr(panels[page], "entropy-shell shell toggle " + panels[page])
    dismissed()
    Util.execDetached({ settings: "entropy-menu summon settings", appearance: "entropy-menu summon look",
      keyboard: "entropy-setup-keyboard", defaults: "entropy-menu summon settings.defaults",
      region: "entropy-menu summon settings.region", keys: "entropy-menu-keybindings",
      update: "entropy-shell shell summon entropy.update" }[page])
  }

  function launch(entry) {
    if (entry && entry.page) return openPage(entry.page)
    if (!entry || !apps) return
    dismissed()
    apps.launch(entry.id, apps.entryName(entry))
  }

  function runAction(action) {
    dismissed()
    Util.execArgv(["uwsm-app", "--"].concat(Array.from(action.command)))
  }

  function running(entry) {
    return !!taskbar && taskbar.items.some(function(item) {
      return item.entry && item.entry.id === entry.id && item.windows.length > 0
    })
  }

  function onBar(entry) {
    return pinned.some(function(other) { return other.id === entry.id })
  }

  function pin(entry, wanted) {
    if (taskbar) taskbar.savePins(Tasks.withPin(taskbar.pins, entry.id, wanted))
  }

  function openContext(i) {
    var entry = rows[i] ? rows[i].entry : null
    if (!entry || entry.page) return
    column = 0
    at = i
    var fresh = Tasks.newWindowAction(entry.actions)
    var again = running(entry)
    var items = [{ text: words.t(again ? "menu.again" : "menu.open"), ours: true,
                   run: function() { if (again && fresh) menu.runAction(fresh); else menu.launch(entry) } }]
    if (taskbar) {
      var has = onBar(entry)
      items.push({ text: words.t(has ? "menu.unpin" : "menu.pin"), ours: true,
                   run: function() { menu.context = null; menu.pin(entry, !has) } })
    }
    var own = Array.from(entry.actions || []).filter(function(action) { return action !== fresh && action.name })
    own.slice(0, 12).forEach(function(action, n) {
      items.push({ text: String(action.name), first: n === 0, run: function() { menu.runAction(action) } })
    })
    list.forceLayout()
    var item = list.itemAtIndex(i)
    box.wantY = item ? item.mapToItem(menu, 0, 0).y + Hud.row : bodyTop
    contextItems = items
    contextAt = 0
    context = entry
  }

  function panelOr(id, command) {
    var widgets = bar && typeof bar.moduleWidgets === "function" ? bar.moduleWidgets(id) : []
    var widget = widgets.length ? widgets[0] : null
    dismissed()
    if (widget && widget.visible && typeof widget.open === "function") Qt.callLater(function() { widget.open() })
    else Util.execDetached(command)
  }

  function act(id) {
    var place = places.filter(function(p) { return p.id === id })[0]
    if (place) {
      dismissed()
      Util.execArgv(["uwsm-app", "--", "xdg-open", place.path])
      return
    }
    if (id === "system.gpu") return panelOr("entropy.gpu", "entropy-launch-floating-terminal-with-presentation 'entropy gpu'")
    if (id === "system.checkpoints") return panelOr("entropy.reverse", "uwsm-app -- xdg-terminal-exec entropy reverse")
    if (id === "leave.logout" || id === "leave.restart" || id === "leave.off") return leave(id.slice(6))
    var command = {
      "system.settings": "entropy-menu summon settings",
      "system.about": "entropy-shell shell summon entropy.about",
      "system.update": "entropy-shell shell summon entropy.update",
      "leave.lock": "entropy-system-lock",
      "leave.sleep": "systemctl suspend"
    }[id]
    if (!command) return
    dismissed()
    Util.execDetached(command)
  }

  // ------------------------------------------------------------- leaving

  function readJson(file) {
    file.reload()
    try { return JSON.parse(file.text()) } catch (e) { return ({}) }
  }
  FileView { id: agentsFile; path: menu.runtimeDir + "/entropy/agents.json"; blockLoading: true; preload: false; printErrors: false }
  FileView { id: gpuFile; path: menu.runtimeDir + "/entropy/gpu.json"; blockLoading: true; preload: false; printErrors: false }

  // What restarting or turning off would cut short, in sentences. Nothing to lose, nothing to ask.
  function atStake() {
    var out = []
    var names = [], count = 0
    Hyprland.toplevels.values.forEach(function(toplevel) {
      var appId = toplevel.wayland ? String(toplevel.wayland.appId || "") : ""
      if (!appId) return
      count++
      var entry = DesktopEntries.heuristicLookup(appId)
      var name = entry ? String(entry.name) : appId
      if (names.indexOf(name) < 0) names.push(name)
    })
    var busy = (readJson(agentsFile).sessions || []).filter(function(s) { return s.state === "working" || s.state === "waiting" }).length
    if (updating) out.push(words.t("lost.update"))
    if (busy) out.push(words.tn("lost.agents", busy).arg(busy))
    var gpu = readJson(gpuFile)
    if (gpu.game && gpu.game.running) out.push(words.t("lost.game"))
    if (count) out.push(words.tn("lost.windows", count).arg(count)
      .arg(names.slice(0, 3).join(", ") + (names.length > 3 ? ", …" : "")))
    return out.join("\n")
  }

  function leave(what) {
    warning = atStake()
    if (warning === "") return go(what)
    confirm.selectedIndex = 0
    pending = what
  }

  function go(what) {
    pending = ""
    dismissed()
    // The goodbye begins at the click. entropy-system asks for it again and takes it back if the system stays on.
    var cover = bar && bar.shell ? bar.shell.shutdownCover : null
    if (cover && what !== "logout") cover.show(what !== "off")
    Util.execDetached("entropy-system " + (what === "off" ? "shutdown" : what === "logout" ? "logout" : "reboot"))
  }

  // ------------------------------------------------------------- opening

  function reset() {
    pending = ""
    context = null
    column = 0
    sideAt = 0
    gate.reset()
    if (input.text !== "") input.text = ""
    refresh(false)
    look.running = true
    input.forceActiveFocus()
  }

  onShownChanged: {
    if (shown) reset()
    else { pending = ""; context = null }
  }
  Component.onCompleted: {
    if (shown) reset()
    else look.running = true
  }

  Process {
    id: look
    command: ["bash", "-c",
      'for d in "$HOME" "$(xdg-user-dir DOWNLOAD)" "$(xdg-user-dir DOCUMENTS)" "$(xdg-user-dir PICTURES)" "$HOME/Projects"; do '
      + '[[ -d $d ]] && printf "%s\\n" "$d" || echo; done; '
      + 'if entropy-toggle-enabled suspend-off || entropy-sleep-disabled; then echo nosleep; else echo; fi; '
      + '[[ -e /var/lib/pacman/db.lck ]] && echo updating']
    stdout: StdioCollector {
      onStreamFinished: {
        var lines = text.split("\n")
        // A folder that is unset answers with the home folder.
        var next = lines.slice(0, 5).map(function(path, i) { return i && path === menu.home ? "" : path })
        if (next.join("\n") !== menu.found.join("\n")) menu.found = next
        menu.noSleep = lines[5] === "nosleep"
        menu.updating = lines[6] === "updating"
      }
    }
  }

  Connections {
    target: menu.apps
    function onAppsChanged() { if (menu.shown) menu.refresh(true) }
  }
  Connections {
    target: menu.taskbar
    ignoreUnknownSignals: true
    function onItemsChanged() { if (menu.shown) menu.refresh(true) }
  }

  PointerMoveGate { id: gate; referenceItem: menu }

  // ------------------------------------------------------------- drawing

  // A row either column can put its pale box on.
  component Pick: Rectangle {
    id: pick
    property bool lit: false
    signal entered()
    signal chosen(int button)
    height: Hud.row
    color: lit ? Hud.focus : "transparent"
    Line { visible: pick.lit; x: Hud.cw / 2; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: Hud.focusText }
    MouseArea {
      id: area
      anchors.fill: parent
      hoverEnabled: true
      acceptedButtons: Qt.LeftButton | Qt.RightButton
      cursorShape: Qt.PointingHandCursor
      onPositionChanged: function(mouse) { if (gate.moved(area, mouse)) pick.entered() }
      onClicked: function(mouse) { pick.chosen(mouse.button) }
    }
  }

  Line { text: ">"; color: Hud.hot; y: 4 }
  TextInput {
    id: input
    x: Hud.cw * 2
    y: 4
    width: parent.width - x
    height: Hud.ch
    clip: true
    color: Hud.pale
    font.family: Hud.family
    font.pixelSize: Hud.ch
    selectByMouse: true
    selectionColor: Hud.focus
    selectedTextColor: Hud.focusText
    cursorDelegate: Caret { visible: input.activeFocus; blinking: menu.shown && input.activeFocus }
    onTextChanged: {
      menu.column = 0
      menu.rebuild()
    }

    Line {
      visible: input.text === ""
      x: Hud.cw
      text: menu.words ? menu.words.t("search") : ""
      label: true
      color: Hud.dim
    }

    Keys.priority: Keys.BeforeItem
    Keys.onPressed: function(event) {
      var key = event.key
      var enter = key === Qt.Key_Return || key === Qt.Key_Enter
      if (menu.pending !== "") {
        confirm.handleKey(event)
      } else if (menu.context) {
        var n = menu.contextItems.length
        if (key === Qt.Key_Escape || key === Qt.Key_Left || key === Qt.Key_Menu) menu.context = null
        else if (key === Qt.Key_Up || key === Qt.Key_Backtab) menu.contextAt = (menu.contextAt + n - 1) % n
        else if (key === Qt.Key_Down || key === Qt.Key_Tab) menu.contextAt = (menu.contextAt + 1) % n
        else if (enter) menu.contextItems[menu.contextAt].run()
      } else if (key === Qt.Key_Escape) {
        if (input.text !== "") input.text = ""
        else menu.dismissed()
      } else if (key === Qt.Key_Up) menu.move(-1)
      else if (key === Qt.Key_Down) menu.move(1)
      else if (key === Qt.Key_PageUp) menu.page(-1)
      else if (key === Qt.Key_PageDown) menu.page(1)
      else if ((key === Qt.Key_Home || key === Qt.Key_End) && (input.text === "" || menu.column === 1)) {
        var down = key === Qt.Key_End
        if (menu.column === 1) menu.sideAt = down ? menu.choices.length - 1 : 0
        else menu.moveTo(down ? menu.step(menu.rows.length, -1) : menu.step(-1, 1))
      } else if (key === Qt.Key_Tab || key === Qt.Key_Backtab) menu.column = 1 - menu.column
      else if (key === Qt.Key_Right && menu.column === 0 && input.cursorPosition === input.text.length) menu.column = 1
      else if (key === Qt.Key_Left && menu.column === 1) menu.column = 0
      else if (key === Qt.Key_Menu || key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)) {
        if (menu.column === 0) { menu.reveal(menu.at); menu.openContext(menu.at) }
      } else if (enter) {
        if (menu.column === 1) menu.act(menu.choices[menu.sideAt])
        else if (menu.rows[menu.at]) menu.launch(menu.rows[menu.at].entry)
      } else if (input.text === "" && event.modifiers === Qt.ShiftModifier && event.text.length === 1
                 && menu.jump(event.text.toUpperCase())) {
      } else return
      event.accepted = true
    }
  }

  Dashes { y: Hud.row + 2; width: parent.width; keep: 0.9; seed: 21 }

  ListView {
    id: list
    y: menu.bodyTop
    width: parent.width - menu.sideWidth - Hud.cw * 2
    height: menu.bodyHeight
    clip: true
    interactive: false
    boundsBehavior: Flickable.StopAtBounds
    model: menu.rows

    // Always by whole rows, so the letters stay on their grid.
    WheelHandler {
      target: null
      property real turned: 0
      acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
      onWheel: function(event) {
        // A wheel's notch is three rows; a touchpad moves by what the fingers did.
        turned += Math.abs(event.angleDelta.y) >= 120 || !event.pixelDelta.y ? event.angleDelta.y / 120 * Hud.row * 3 : event.pixelDelta.y
        var by = Math.trunc(turned / Hud.row)
        if (!by) return
        turned -= by * Hud.row
        gate.reset()
        menu.context = null
        var bottom = Math.max(0, list.contentHeight - list.height)
        list.contentY = Math.max(0, Math.min(bottom, list.contentY - by * Hud.row))
      }
    }

    delegate: Item {
      id: slot
      required property int index
      required property var modelData
      width: list.width - Hud.cw
      height: Hud.row

      PanelSectionHeader {
        visible: !!slot.modelData.head
        anchors.verticalCenter: parent.verticalCenter
        text: slot.modelData.head ? menu.words.t(slot.modelData.head) : ""
      }

      Loader {
        active: !!slot.modelData.entry
        anchors.fill: parent
        sourceComponent: Pick {
          id: program
          readonly property var entry: slot.modelData.entry
          readonly property string kind: String(entry && entry.genericName || "")
          // While its own menu is open the pale box is there, and this row only keeps the pale letters.
          readonly property color ink: lit ? Hud.focusText : menu.context === entry ? Hud.pale : Hud.text
          lit: !menu.context && menu.column === 0 && menu.at === slot.index
          onEntered: if (!menu.context) { menu.column = 0; menu.at = slot.index }
          onChosen: function(button) {
            if (button === Qt.RightButton) menu.openContext(slot.index)
            else menu.launch(entry)
          }
          Line { x: Hud.cw * 2; anchors.verticalCenter: parent.verticalCenter; text: slot.modelData.letter; color: program.lit ? Hud.focusText : Hud.dim }
          MonoIcon { x: Hud.cw * 4; y: 2; size: 24; source: menu.iconOf(program.entry); color: program.ink }
          Line {
            id: title
            x: Hud.cw * 7
            width: Math.min(implicitWidth, parent.width - x - Hud.cw)
            anchors.verticalCenter: parent.verticalCenter
            text: String(program.entry && program.entry.name || "")
            label: !!(program.entry && program.entry.page)
            color: program.ink
          }
          // What kind of program it is, where there is room for all of it.
          Line {
            visible: program.lit && program.kind !== "" && program.kind !== title.text && title.x + title.width + Hud.cw * 2 + implicitWidth <= parent.width - Hud.cw
            anchors.right: parent.right
            anchors.rightMargin: Hud.cw
            anchors.verticalCenter: parent.verticalCenter
            text: program.kind
            color: Hud.focusText
          }
        }
      }
    }

    Line {
      visible: menu.rows.length === 0 && input.text !== ""
      x: Hud.cw * 2
      y: 4
      width: parent.width - x
      text: menu.words ? menu.words.t("none") : ""
      label: true
      color: Hud.dim
    }
  }

  // How far down the list is.
  Rectangle {
    visible: list.contentHeight > list.height
    x: list.width - Hud.px
    y: list.y
    width: Hud.px
    height: list.height
    color: Hud.faint
    Rectangle {
      width: parent.width
      height: Math.max(Hud.ch, Math.round(parent.height * list.height / Math.max(1, list.contentHeight)))
      y: Math.round((parent.height - height) * list.contentY / Math.max(1, list.contentHeight - list.height))
      color: Hud.text
    }
  }

  // A low screen (a small one, or one scaled up) has no room for all of it: then it moves by whole rows, keeping the
  // cursor in sight.
  Item {
    x: parent.width - width
    y: menu.bodyTop
    width: menu.sideWidth
    height: menu.bodyHeight
    clip: true
    WheelHandler {
      target: null
      acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
      onWheel: function(event) {
        gate.reset()
        menu.column = 1
        menu.sideAt = Math.max(0, Math.min(menu.choices.length - 1, menu.sideAt + (event.angleDelta.y < 0 ? 1 : -1)))
      }
    }
    Column {
      width: parent.width
      y: {
        if (menu.column !== 1) return 0
        var row = menu.side.findIndex(function(one) { return one.id === menu.choices[menu.sideAt] })
        return -Math.max(0, (row + 1) * Hud.row - menu.bodyHeight)
      }
      Repeater {
        model: menu.side
        Item {
          id: line
          required property var modelData
          readonly property int choice: modelData.id ? menu.choices.indexOf(modelData.id) : -2
          width: menu.sideWidth
          height: Hud.row
          PanelSectionHeader {
            visible: !!line.modelData.head
            anchors.verticalCenter: parent.verticalCenter
            text: line.modelData.head ? menu.words.t(line.modelData.head) : ""
          }
          Pick {
            id: entry
            visible: !!line.modelData.id
            width: parent.width
            lit: menu.column === 1 && menu.sideAt === line.choice
            onEntered: if (!menu.context) { menu.column = 1; menu.sideAt = line.choice }
            onChosen: function(button) { if (button === Qt.LeftButton) menu.act(line.modelData.id) }
            Line {
              x: Hud.cw * 2
              anchors.verticalCenter: parent.verticalCenter
              label: true
              text: line.modelData.id ? menu.words.t(line.modelData.id) : ""
              color: entry.lit ? Hud.focusText : Hud.text
            }
          }
        }
      }
    }
  }

  Dashes { y: menu.bodyTop + menu.bodyHeight + 8; width: parent.width; keep: 0.9; seed: 34 }

  Item {
    y: parent.height - Hud.ch - 2
    width: parent.width
    height: Hud.ch
    Line {
      width: Math.min(implicitWidth, parent.width - keys.width - Hud.cw * 2)
      text: Quickshell.env("USER")
      color: Hud.pale
    }
    Row {
      id: keys
      anchors.right: parent.right
      spacing: Hud.cw * 2
      KeyCap {
        visible: menu.column === 1 || menu.at >= 0
        key: "enter"
        does: menu.words ? menu.words.t("key.open") : ""
        onClicked: {
          if (menu.column === 1) menu.act(menu.choices[menu.sideAt])
          else if (menu.rows[menu.at]) menu.launch(menu.rows[menu.at].entry)
        }
      }
      KeyCap { visible: menu.column === 0 && menu.at >= 0; key: "menu"; does: menu.words ? menu.words.t("key.more") : ""; onClicked: menu.openContext(menu.at) }
      KeyCap { visible: input.text === ""; key: "shift a-z"; does: menu.words ? menu.words.t("key.jump") : "" }
      KeyCap { key: "esc"; does: menu.words ? menu.words.t("key.close") : ""; onClicked: menu.dismissed() }
    }
  }

  // A program's own menu: open, the bar, and what its desktop file offers.
  MouseArea {
    visible: !!menu.context
    anchors.fill: parent
    acceptedButtons: Qt.AllButtons
    onClicked: menu.context = null
    onWheel: function(wheel) { menu.context = null }
  }
  Scrap {
    id: box
    property real wantY: 0
    readonly property int longest: menu.contextItems.reduce(function(n, item) { return Math.max(n, item.text.length) }, menu.context ? String(menu.context.name).length : 0)
    visible: !!menu.context
    shown: visible
    restless: false
    floating: true
    seed: 57
    border.width: Hud.px
    border.color: Hud.dim
    tag: menu.context ? String(menu.context.name) : ""
    tagLower: false
    x: Hud.cw * 7
    y: Math.max(menu.bodyTop, Math.min(wantY + Hud.cw, menu.bodyTop + menu.bodyHeight - height))
    width: Math.min(menu.width - x, Math.max(Hud.cw * 26, Hud.cw * (longest + 6)))
    height: entries.height + Hud.cw * 2
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
    Column {
      id: entries
      x: Hud.px
      y: Hud.cw + Hud.px * 2
      width: parent.width - Hud.px * 2
      Repeater {
        model: menu.contextItems
        Column {
          id: one
          required property int index
          required property var modelData
          width: entries.width
          Item {
            visible: !!one.modelData.first
            width: parent.width
            height: Hud.cw
            Dashes { x: Hud.cw * 2; y: 4; width: parent.width - x * 2; keep: 0.8 }
          }
          Pick {
            id: choice
            width: parent.width
            lit: menu.contextAt === one.index
            onEntered: menu.contextAt = one.index
            onChosen: function(button) { if (button === Qt.LeftButton) one.modelData.run() }
            Line {
              x: Hud.cw * 2
              width: parent.width - x - Hud.cw
              anchors.verticalCenter: parent.verticalCenter
              label: !!one.modelData.ours
              text: one.modelData.text
              color: choice.lit ? Hud.focusText : Hud.text
            }
          }
        }
      }
    }
  }

  ConfirmDialog {
    id: confirm
    anchors.fill: parent
    opened: menu.pending !== ""
    message: menu.warning
    cancelText: Commons.I18n.t("common.cancel")
    confirmText: menu.words && menu.pending !== "" ? menu.words.t("leave." + menu.pending) : ""
    onCanceled: menu.pending = ""
    onConfirmed: menu.go(menu.pending)
  }
}
