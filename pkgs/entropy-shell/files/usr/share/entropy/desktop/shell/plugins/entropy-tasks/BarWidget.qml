import QtQuick
import Quickshell
import Quickshell.Hyprland
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import qs.Hud
import "Model.js" as Model

// Icon-only taskbar: pinned apps first, then whatever else runs, one entry per
// app. It follows Hyprland's own window objects, so nothing here polls.
BarWidget {
  id: root
  moduleName: "entropy.tasks"

  // Cells narrow as apps pile up, so the row stays clear of the bar's center.
  // `start` is where the row begins along the bar, measured when it changes.
  property real start: 0
  readonly property real room: (vertical ? Screen.height : Screen.width) / 2 - start - Style.space(40)
  readonly property real cell: Math.max(26, Math.min(Hud.cw * 4, Math.floor(room / Math.max(1, items.length))))
  readonly property real iconExtent: 24           // the icons are drawn on 24 by 24 pixels
  function measure() {
    var at = root.mapToItem(null, 0, 0)
    start = vertical ? at.y : at.x
  }
  onItemsChanged: settle.restart()
  // The widgets before this one settle their widths a moment after they load.
  Timer { id: settle; interval: 300; running: true; onTriggered: root.measure() }
  readonly property color foreground: bar ? bar.barForeground : Commons.Color.foreground
  readonly property color urgent: bar ? bar.urgent : Commons.Color.urgent

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  Programs { id: programs }

  // Pins are this widget's own setting. A saved order shows at once, before
  // shell.json comes back around.
  property var pendingPins: null
  property var dragPins: null
  readonly property var pins: pendingPins || (settings && Array.isArray(settings.pinned) ? settings.pinned : Model.DEFAULT_PINS)
  onSettingsChanged: pendingPins = null

  readonly property var entryIndex: programs.index

  // Titles are left out on purpose: a terminal with a spinner in its title
  // would rebuild the whole bar many times a second.
  readonly property var windows: {
    var out = []
    var list = Hyprland.toplevels.values
    for (var i = 0; i < list.length; i++) {
      var toplevel = list[i]
      var handle = toplevel.wayland
      if (!handle || !handle.appId) continue
      // A dialog belongs to its parent's window.
      if (handle.parent && handle.parent.appId === handle.appId) continue
      var workspace = toplevel.workspace
      out.push({
        key: String(toplevel.address),
        appId: String(handle.appId),
        // One that is put away can still be the last that had the focus.
        focused: toplevel.activated && !(workspace && workspace.name === Model.MINIMIZED),
        urgent: toplevel.urgent,
        workspaceId: workspace ? workspace.id : 0,
        workspaceName: workspace ? String(workspace.name) : "",
        toplevel: toplevel
      })
    }
    return out
  }

  property var items: []
  property var order: []
  property int pinnedShown: 0

  function rebuild() {
    var next = Model.buildItems(dragPins || pins, windows, entryIndex, order)
    order = next.map(function(item) { return item.key })
    pinnedShown = next.filter(function(item) { return item.pinned }).length
    items = next
    if (menuOpen && !itemFor(menuKey)) menuOpen = false
    if (hoverIndex >= next.length) hoverIndex = -1
  }

  onWindowsChanged: rebuild()
  onEntryIndexChanged: rebuild()
  onPinsChanged: rebuild()
  onDragPinsChanged: rebuild()
  Component.onCompleted: rebuild()

  function itemFor(key) {
    for (var i = 0; i < items.length; i++) if (items[i].key === key) return items[i]
    return null
  }

  // When each window last had the focus, to bring back the one used last.
  property var lastUse: ({})
  property int useCount: 0

  Connections {
    target: Hyprland
    function onActiveToplevelChanged() {
      if (Hyprland.activeToplevel) root.lastUse[String(Hyprland.activeToplevel.address)] = ++root.useCount
    }
  }

  function savePins(next) {
    var entry = { id: moduleName }
    for (var key in settings) entry[key] = settings[key]
    entry.pinned = next
    pendingPins = next
    if (bar && bar.shell && typeof bar.shell.updateEntryInline === "function")
      bar.shell.updateEntryInline(moduleName, entry)
  }

  function nameOf(item) {
    var first = item.windows[0]
    return programs.nameOf(item.entry, item.appId, first ? first.toplevel.title : "")
  }

  // ------------------------------------------------------------- actions

  property string launched: ""

  Timer { id: launchGuard; interval: 1500; onTriggered: root.launched = "" }

  function launch(item) {
    if (!item || !item.entry) return
    var id = String(item.entry.id)
    var library = bar && bar.shell ? bar.shell.appLibrary : null
    if (library) library.launch(id, item.entry.name)
    else Util.execArgv(["uwsm-app", "--", "gtk-launch", "--", id + ".desktop"])
  }

  function newWindow(item) {
    if (!item || !item.entry) return
    var action = Model.newWindowAction(item.entry.actions)
    if (action) Util.execArgv(["uwsm-app", "--"].concat(Array.from(action.command)))
    else launch(item)
  }

  // Hyprland's side of it: /usr/share/entropy/hypr/20-windows.lua and 32-switcher.lua.
  function tell(what, window, more) {
    if (!window || !/^[0-9a-f]+$/i.test(window.key)) return
    Hyprland.dispatch("function() entropy.windows." + what + "(hl.get_window(\"address:0x" + window.key + "\")" + (more || "") + ") end")
  }

  function focusWindow(window) { tell("focus", window) }

  // A click: starts it, brings its window here, puts the window in front away; several windows are listed.
  function activate(index) {
    var item = items[index]
    if (!item) return
    var windows = item.windows
    if (windows.length === 0) {
      if (launched === item.key) return
      launched = item.key
      launchGuard.restart()
      launch(item)
    } else if (windows.length > 1) openMenu(index, true)
    else tell(windows[0].focused ? "minimize" : "focus", windows[0])
  }

  // The wheel goes through a program's windows.
  function cycle(item, step) {
    var here = Hyprland.focusedWorkspace ? Hyprland.focusedWorkspace.id : 0
    focusWindow(Model.pickWindow(item.windows, step, lastUse, here))
  }

  function closeWindows(list) {
    for (var i = 0; i < list.length; i++)
      if (list[i].toplevel.wayland) list[i].toplevel.wayland.close()
  }

  // ------------------------------------------------------------- drawing

  implicitWidth: vertical ? barSize : items.length * cell
  implicitHeight: vertical ? items.length * cell : barSize

  property int hoverIndex: -1
  property string dragKey: ""
  property real dragAt: 0

  Repeater {
    id: cells
    model: root.items.length

    delegate: Item {
      id: slot
      required property int index

      readonly property var item: root.items[index] || ({ key: "", appId: "", entry: null, windows: [], pinned: false })
      readonly property bool running: item.windows.some(function(w) { return w.workspaceName !== Model.MINIMIZED })
      readonly property bool focused: item.windows.some(function(w) { return w.focused })
      readonly property bool wanted: item.windows.some(function(w) { return w.urgent })
      readonly property bool dragged: root.dragKey !== "" && item.key === root.dragKey
      readonly property bool hovered: root.hoverIndex === index
      // The bar's tooltip asks its target this.
      readonly property bool tooltipHovered: hovered && !root.menuOpen && root.dragKey === ""
      readonly property bool tooltipAsIs: true // names and titles
      readonly property var art: programs.iconOf(item.entry, item.appId)

      x: root.vertical ? 0 : index * root.cell
      y: root.vertical ? index * root.cell : 0
      width: root.vertical ? root.barSize : root.cell
      height: root.vertical ? root.cell : root.barSize
      z: dragged ? 1 : 0

      readonly property bool pointed: hovered || dragged
      // An app that wants something blinks like a cursor.
      property bool lit: true
      Timer { interval: 530; repeat: true; running: slot.wanted; onTriggered: slot.lit = !slot.lit; onRunningChanged: slot.lit = true }

      // Pale: it has the focus. Red: its menu is open, or it wants something. An outline: the pointer is on it.
      readonly property bool hot: root.menuOpen && root.menuKey === item.key || wanted && lit && !focused
      Rectangle {
        visible: slot.pointed || slot.focused || slot.hot
        anchors.centerIn: picture
        width: root.vertical ? Hud.row : root.cell
        height: root.vertical ? root.cell : Hud.row
        color: slot.hot ? Hud.hot : slot.focused ? Hud.focus : "transparent"
        border.width: slot.hot || slot.focused ? 0 : Hud.px
        border.color: Hud.dim
      }

      Item {
        id: picture
        width: root.iconExtent
        height: root.iconExtent
        x: Math.round((parent.width - width) / 2) + (slot.dragged && !root.vertical ? root.dragAt - slot.x - slot.width / 2 : 0)
        y: Math.round((parent.height - height) / 2) + (slot.dragged && root.vertical ? root.dragAt - slot.y - slot.height / 2 : 0)

        MonoIcon {
          source: slot.art
          size: root.iconExtent
          color: slot.hot ? Hud.hotText : slot.focused ? Hud.focusText : slot.pointed ? Hud.pale : slot.running ? root.foreground : Hud.dim
        }
      }

      // One dash per window along the edge of the scrap. The focused one is pale; a minimized one is dim and broken in two.
      Grid {
        id: marks
        columns: root.vertical ? 1 : 8
        spacing: Hud.px
        x: root.vertical ? Hud.px : Math.round((parent.width - width) / 2)
        y: root.vertical ? Math.round((parent.height - height) / 2) : Math.round(parent.height / 2) + Hud.row / 2

        Repeater {
          model: Math.min(4, slot.item.windows.length)

          Rectangle {
            required property int index
            readonly property var w: slot.item.windows.length > 4
              ? Model.cycleOrder(slot.item.windows).sort(function(a, b) { return (b.focused ? 1 : 0) - (a.focused ? 1 : 0) })[index]
              : slot.item.windows[index]
            readonly property bool current: !!w && w.focused
            readonly property bool away: !!w && w.workspaceName === Model.MINIMIZED
            width: root.vertical ? Hud.px : Hud.cw - Hud.px
            height: root.vertical ? Hud.cw - Hud.px : Hud.px
            color: away ? Hud.dim : current ? Hud.pale : root.foreground
            Rectangle {
              visible: parent.away
              anchors.centerIn: parent
              width: Hud.px * 2
              height: Hud.px * 2
              color: Hud.box
            }
          }
        }
      }
    }
  }

  // --------------------------------------------------------------- input

  // The bar lays its own left-button area over every widget, to drag widgets
  // around. This one sits above it, in the bar's slot, so that dragging an icon
  // moves the icon. Without such a slot it stays on the widget itself.
  readonly property Item slotItem: {
    var p = root.parent
    while (p && p.widgetHolder === undefined) p = p.parent
    return p
  }

  function indexAt(x, y) {
    var i = Math.floor((vertical ? y : x) / cell)
    return i >= 0 && i < items.length ? i : -1
  }

  function tooltipFor(item) {
    if (item.windows.length === 0) return nameOf(item)
    var list = Model.cycleOrder(item.windows)
    var lines = list.slice(0, 5).map(function(w) { return Model.shorten(w.toplevel.title, 70) || nameOf(item) })
    if (list.length > 5) lines.push(strings.t("menu.more").arg(list.length - 5))
    return lines.join("\n")
  }

  function hover(index) {
    if (index === hoverIndex) return
    var previous = cells.itemAt(hoverIndex)
    hoverIndex = index
    if (!bar) return
    if (previous) bar.hideTooltip(previous)
    var next = cells.itemAt(index)
    if (next && !menuOpen && dragKey === "") bar.showTooltip(next, tooltipFor(next.item))
  }

  MouseArea {
    id: gestures
    parent: root.slotItem || root
    anchors.fill: parent
    z: 1
    visible: root.visible
    hoverEnabled: true
    acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
    cursorShape: root.hoverIndex >= 0 ? Qt.PointingHandCursor : Qt.ArrowCursor

    property string pressKey: ""
    property real pressAt: 0
    property real scrolled: 0

    onPositionChanged: function(mouse) {
      var at = root.vertical ? mouse.y : mouse.x
      if (pressed && (mouse.buttons & Qt.LeftButton) && pressKey !== "") {
        var item = root.itemFor(pressKey)
        if (root.dragKey === "" && item && item.pinned && Math.abs(at - pressAt) > Style.space(6)) {
          root.dragKey = pressKey
          root.menuOpen = false
          if (root.bar) root.bar.hideTooltip(cells.itemAt(root.hoverIndex))
        }
        if (root.dragKey !== "") {
          root.dragAt = at
          var to = Math.max(0, Math.min(root.pinnedShown - 1, Math.floor(at / root.cell)))
          var shown = root.items.filter(function(it) { return it.pinned }).map(function(it) { return it.key })
          if (shown.indexOf(root.dragKey) !== to)
            root.dragPins = Model.movePin(root.dragPins || root.pins, shown, root.dragKey, to)
          return
        }
      }
      root.hover(root.indexAt(mouse.x, mouse.y))
    }

    onExited: root.hover(-1)

    onPressed: function(mouse) {
      var index = root.indexAt(mouse.x, mouse.y)
      root.hover(index)
      pressKey = index >= 0 ? root.items[index].key : ""
      pressAt = root.vertical ? mouse.y : mouse.x
      if (root.bar) root.bar.hideTooltip(cells.itemAt(index))
    }

    onReleased: function(mouse) {
      var key = pressKey
      pressKey = ""
      if (root.dragKey !== "") {
        var next = root.dragPins
        root.dragKey = ""
        root.dragPins = null
        if (next) root.savePins(next)
        return
      }
      var index = root.indexAt(mouse.x, mouse.y)
      if (index < 0 || root.items[index].key !== key) return
      var item = root.items[index]
      if (mouse.button === Qt.RightButton) root.openMenu(index, false)
      else if (mouse.button === Qt.MiddleButton) { root.menuOpen = false; root.newWindow(item) }
      else {
        if (item.windows.length < 2) root.menuOpen = false
        root.activate(index)
      }
    }

    onCanceled: {
      pressKey = ""
      root.dragKey = ""
      root.dragPins = null
    }

    onWheel: function(wheel) {
      var index = root.indexAt(wheel.x, wheel.y)
      if (index < 0 || root.items[index].windows.length === 0) return
      // A touchpad sends many small steps; act once per wheel notch.
      scrolled += wheel.angleDelta.y || wheel.angleDelta.x
      if (Math.abs(scrolled) < 120) return
      var step = scrolled > 0 ? -1 : 1
      scrolled = 0
      root.cycle(root.items[index], step)
    }
  }

  // ---------------------------------------------------------------- menu

  property bool menuOpen: false
  property string menuKey: ""
  property bool menuList: false                   // only the windows, to pick one
  property Item menuAnchor: null
  readonly property var menuItem: items.length >= 0 ? itemFor(menuKey) : null

  // Not the widget itself, or the bar would mark the middle of the taskbar as
  // having a panel open.
  QtObject {
    id: menuOwner
    function close() { root.menuOpen = false }
  }

  function openMenu(index, list) {
    var key = items[index].key
    if (menuOpen && menuKey === key && menuList === list) {
      menuOpen = false
      return
    }
    menuOpen = false
    menuKey = key
    menuList = list
    menuAnchor = cells.itemAt(index)
    if (bar) bar.hideTooltip(menuAnchor)
    column.at = null
    menuOpen = true
  }

  // The menu its title bar has, at the icon in the bar.
  function windowMenu(window) {
    var screen = root.QsWindow.window ? root.QsWindow.window.screen : null
    var at = menuAnchor ? menuAnchor.mapToItem(null, 0, 0) : Qt.point(0, 0)
    if (screen) tell("menu", window, ", { x = " + Math.round(screen.x + at.x) + ", y = " + Math.round(screen.y + screen.height - root.barSize - menu.margin) + ", named = true }")
  }

  function workspaceLabel(window) {
    if (window.workspaceName === Model.MINIMIZED) return strings.t("workspace.minimized")
    if (window.workspaceId < 1) return strings.t("workspace.scratchpad")
    return String(window.workspaceId)
  }

  // The card itself never gets the keyboard, so the bar takes it while the menu is open.
  onMenuOpenChanged: {
    var window = root.QsWindow.window
    if (window) window.WlrLayershell.keyboardFocus = menuOpen ? WlrKeyboardFocus.OnDemand : WlrKeyboardFocus.None
    if (menuOpen) keys.forceActiveFocus()
  }
  Item {
    id: keys
    Keys.onPressed: function(event) {
      event.accepted = true
      if (event.key === Qt.Key_Escape) root.menuOpen = false
      else if (event.key === Qt.Key_Down || event.key === Qt.Key_Tab) column.step(1)
      else if (event.key === Qt.Key_Up || event.key === Qt.Key_Backtab) column.step(-1)
      else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) { if (column.at) column.at.triggered() }
      else event.accepted = false
    }
  }

  PopupCard {
    id: menu
    anchorItem: root.menuAnchor || root
    bar: root.bar
    owner: menuOwner
    open: root.menuOpen
    padding: Style.space(6)
    contentWidth: menu.fittedContentWidth(Hud.cw * (root.menuItem && root.menuItem.windows.length ? 52 : 30))
    contentHeight: menu.fittedContentHeight(column.implicitHeight)

    Column {
      id: column
      width: parent.width

      readonly property var item: root.menuItem
      readonly property var list: item ? Model.cycleOrder(item.windows) : []
      // What does not fit above the bar is only counted; Alt + Tab has them all.
      readonly property int most: Math.max(4, Math.floor(menu.availableCardHeight / Hud.row) - 8)

      // The row the arrows are on. The pointer takes the box back when it moves to a row.
      property Item at: null
      function step(by) {
        var rows = children.filter(function(child) { return child.visible && typeof child.triggered === "function" })
        rows.sort(function(a, b) { return a.y - b.y })
        if (rows.length === 0) return
        var i = rows.indexOf(at)
        at = rows[i < 0 ? (by > 0 ? 0 : rows.length - 1) : (i + by + rows.length) % rows.length]
      }

      Repeater {
        model: column.list.slice(0, column.most)

        Rectangle {
          id: row
          required property var modelData
          readonly property bool away: modelData.workspaceName === Model.MINIMIZED
          readonly property bool lit: column.at ? column.at === row : over.containsMouse
          signal triggered()
          onTriggered: { root.menuOpen = false; root.focusWindow(modelData) }
          readonly property color ink: lit ? Hud.focusText : modelData.focused ? Hud.pale : away ? Hud.dim : Hud.text
          width: column.width
          height: Hud.row
          color: lit ? Hud.focus : "transparent"

          Line { visible: row.lit; x: Hud.cw / 2; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: row.ink }
          Line {
            x: Hud.cw * 2
            width: where.x - x - Hud.cw
            anchors.verticalCenter: parent.verticalCenter
            text: Model.shorten(row.modelData.toplevel.title, 120) || root.nameOf(column.item)
            color: row.ink
          }
          Line {
            id: where
            x: parent.width - width - Hud.cw
            anchors.verticalCenter: parent.verticalCenter
            label: true
            text: root.workspaceLabel(row.modelData)
            color: row.lit ? Hud.focusText : Hud.dim
          }
          // Middle click closes that one window, right click opens its menu.
          MouseArea {
            id: over
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
            onPositionChanged: column.at = null
            onClicked: function(mouse) {
              if (mouse.button === Qt.MiddleButton) { root.closeWindows([row.modelData]); return }
              if (mouse.button === Qt.LeftButton) { row.triggered(); return }
              root.menuOpen = false
              root.windowMenu(row.modelData)
            }
          }
        }
      }

      Line {
        visible: column.list.length > column.most
        x: Hud.cw * 2
        height: Hud.row
        verticalAlignment: Text.AlignVCenter
        label: true
        text: strings.t("menu.more").arg(column.list.length - column.most)
        color: Hud.dim
      }

      PanelSeparator { visible: !root.menuList && column.list.length > 0; width: parent.width }

      PopupMenuRow {
        highlighted: column.at === this
        visible: !root.menuList && column.list.length === 1
        text: strings.t("menu.windowMenu")
        submenu: true
        onTriggered: { var window = column.list[0]; root.menuOpen = false; root.windowMenu(window) }
      }

      PopupMenuRow {
        highlighted: column.at === this
        visible: !root.menuList && !!column.item && !!column.item.entry
        text: strings.t(column.list.length > 0 ? "menu.newWindow" : "menu.open")
        onTriggered: { root.menuOpen = false; root.newWindow(column.item) }
      }

      PopupMenuRow {
        highlighted: column.at === this
        visible: !root.menuList && !!column.item && !!column.item.entry
        text: strings.t(column.item && column.item.pinned ? "menu.unpin" : "menu.pin")
        onTriggered: {
          var item = column.item
          root.menuOpen = false
          root.savePins(Model.withPin(root.pins, item.entry.id, !item.pinned))
        }
      }

      PopupMenuRow {
        highlighted: column.at === this
        visible: !root.menuList && column.list.length > 0
        text: strings.t(column.list.length > 1 ? "menu.closeAll" : "menu.close")
        onTriggered: { var list = column.list; root.menuOpen = false; root.closeWindows(list) }
      }
    }
  }
}
