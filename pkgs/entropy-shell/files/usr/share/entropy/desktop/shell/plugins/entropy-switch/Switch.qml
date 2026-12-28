import QtQuick
import Quickshell
import Quickshell.Hyprland
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import qs.Hud
import "../entropy-tasks"

// Alt + Tab, and the menu of a window. Hyprland's side (/usr/share/entropy/hypr/32-switcher.lua) hears the keys, keeps the
// list and does what a row says; this draws, and is told what by events. Nothing runs here while neither is open.
Item {
  id: root

  property var shell: null

  function open(payloadJson) {}
  function close() { closeMenu() }

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }
  Programs { id: programs }

  function tell(lua) { Hyprland.dispatch("function() entropy.windows." + lua + " end") }

  Connections {
    target: Hyprland
    function onRawEvent(event) {
      if (event.name !== "custom") return
      var word = String(event.data).split(" ")
      if (word[0] !== "entropy-switch") return
      if (word[1] === "show") {
        root.closeMenu()
        root.addresses = (word[3] || "").split(",")
        root.at = Number(word[2]) - 1
        root.listOpen = true
      } else if (word[1] === "at") root.at = Number(word[2]) - 1
      else if (word[1] === "hide") root.listOpen = false
      else if (word[1] === "menu") root.openMenu(word.slice(2))
    }
  }

  function toplevelOf(address) {
    var key = String(address).replace(/^0x/, ""), list = Hyprland.toplevels.values
    for (var i = 0; i < list.length; i++) if (String(list[i].address) === key) return list[i]
    return null
  }

  function appIdOf(toplevel) { return toplevel && toplevel.wayland ? String(toplevel.wayland.appId || "") : "" }

  // As on the title bar: "Home — Dolphin" beside the name Dolphin is one Dolphin too many.
  function titleFor(title, name) {
    title = String(title || "").replace(/\s+/g, " ").trim()
    if (title === name) return ""
    var ends = [" \u2014 ", " \u2013 ", " - "]
    for (var i = 0; i < ends.length; i++) {
      var end = ends[i] + name
      if (title.length > end.length && title.slice(-end.length) === end) return title.slice(0, -end.length)
    }
    return title
  }

  // ---------------------------------------------------------------------------------------------------------- Alt + Tab

  property bool listOpen: false
  property var addresses: []
  property int at: 0
  readonly property int cellsForName: {
    var most = 4
    for (var i = 0; i < rows.length; i++) most = Math.max(most, rows[i].name.length)
    return Math.min(22, most)
  }
  readonly property var rows: listOpen ? addresses.map(function(address) {
    var toplevel = root.toplevelOf(address), id = root.appIdOf(toplevel), entry = programs.entryOf(id)
    return {
      toplevel: toplevel,
      name: programs.nameOf(entry, id, toplevel ? toplevel.title : ""),
      icon: programs.iconOf(entry, id)
    }
  }) : []

  OverlayWindow {
    id: listWindow
    shown: root.listOpen
    shownKeyboardFocus: 0
    mask: Region { item: list }

    Scrap {
      id: list
      readonly property int most: Math.max(3, Math.floor((listWindow.height * 0.8 - 2 * Hud.pad) / Hud.row))
      readonly property int count: Math.min(most, root.rows.length)
      // The rows on show move only as far as the cursor needs.
      property int first: 0
      function follow() {
        first = Math.max(0, Math.min(first, root.rows.length - count))
        if (root.at < first) first = root.at
        else if (root.at >= first + count) first = root.at - count + 1
      }
      onCountChanged: { first = 0; follow() }
      Connections {
        target: root
        function onAtChanged() { list.follow() }
      }

      floating: true
      restless: false
      shown: root.listOpen
      width: Hud.cw * Math.min(96, Math.floor(listWindow.width / Hud.cw) - 8)
      height: count * Hud.row + 2 * Hud.pad
      x: Math.round((listWindow.width - width) / 2)
      y: Math.round((listWindow.height - height) / 2)

      PointerMoveGate { id: gate; referenceItem: list }

      Repeater {
        model: root.listOpen ? list.count : 0

        Rectangle {
          id: row
          required property int index
          readonly property int number: list.first + index
          readonly property var it: root.rows[number] || ({ toplevel: null, name: "", icon: "" })
          readonly property bool lit: number === root.at
          readonly property var space: it.toplevel ? it.toplevel.workspace : null
          readonly property bool away: !!space && String(space.name) === "special:minimized"
          readonly property color ink: lit ? Hud.focusText : away ? Hud.dim : Hud.text

          y: Hud.pad + index * Hud.row
          width: list.width
          height: Hud.row
          color: lit ? Hud.focus : "transparent"

          Line { visible: row.lit; x: Hud.cw; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: row.ink }
          MonoIcon { x: Hud.cw * 3; y: Math.round((parent.height - size) / 2); source: row.it.icon; size: 24; color: row.ink }
          Line {
            id: name
            x: Hud.cw * 7
            width: Hud.cw * root.cellsForName
            anchors.verticalCenter: parent.verticalCenter
            text: row.it.name
            color: row.lit || row.away ? row.ink : Hud.pale
          }
          Line {
            x: name.x + name.width + Hud.cw * 2
            width: (note.visible ? note.x : parent.width) - x - Hud.cw * 2
            anchors.verticalCenter: parent.verticalCenter
            text: root.titleFor(row.it.toplevel ? row.it.toplevel.title : "", row.it.name)
            color: row.ink
          }
          Line {
            id: note
            visible: row.away
            label: true
            x: parent.width - width - Hud.cw * 2
            anchors.verticalCenter: parent.verticalCenter
            text: strings.t("minimized")
            color: row.ink
          }
          MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onPositionChanged: function(mouse) { if (gate.moved(row, mouse) && !row.lit) root.tell("switch_to(" + (row.number + 1) + ")") }
            onClicked: root.tell("switch_to(" + (row.number + 1) + "); entropy.windows.switch_end()")
          }
        }
      }
    }
  }

  // ------------------------------------------------------------------------------------------------------ the window menu

  property bool menuOpen: false
  property string menuAddress: ""
  property var menuState: []
  property point menuPlace: Qt.point(0, 0)
  property int menuSpace: 0                 // the window's workspace, 1 to 10
  property int menuAt: -1
  property int menuSlot: 1                  // the workspace under the cursor, in that row
  property string menuName: ""

  function has(what) { return menuState.indexOf(what) >= 0 }

  readonly property var menuRows: [
    has("minimized") ? { act: "restore", text: "menu.restore", key: "" } : { act: "minimize", text: "menu.minimize", key: "super pgdn" },
    { act: "maximize", text: "menu.maximize", mark: has("max"), key: "super pgup" },
    { act: "full", text: "menu.full", mark: has("full"), key: "super f" },
    null,
    { act: "above", text: "menu.above", mark: has("above"), key: "" },
    { act: "everywhere", text: "menu.everywhere", mark: has("everywhere"), key: "" },
    { act: "to", text: "menu.to", key: "" },
    { act: "tile", text: "menu.tile", mark: has("tiled"), key: "super alt l" },
    null,
    { act: "close", text: "menu.close", key: "alt f4" },
    { act: "kill", text: "menu.kill", key: "", danger: true }
  ].filter(function(row) { return !row || row.act !== "above" || root.has("floats") })

  function openMenu(word) {
    if (menuOpen && menuAddress === word[0]) { closeMenu(); return }
    var toplevel = toplevelOf(word[0]), id = appIdOf(toplevel)
    menuAddress = word[0]
    menuPlace = Qt.point(Number(word[1]), Number(word[2]))
    menuSpace = Number(word[3])
    menuSlot = menuSpace >= 1 && menuSpace <= 5 ? menuSpace : 1
    menuState = (word[4] || "").split(",")
    menuName = programs.nameOf(programs.entryOf(id), id, toplevel ? toplevel.title : "")
    menuAt = -1
    menuGate.reset()
    menuOpen = true
  }
  function closeMenu() { menuOpen = false }

  function choose(row, slot) {
    if (!row || !/^0x[0-9a-f]+$/i.test(menuAddress)) return
    var address = menuAddress
    closeMenu()
    tell("act(\"" + address + "\", \"" + row.act + "\"" + (row.act === "to" ? ", " + slot : "") + ")")
  }

  function step(by) {
    var n = menuRows.length, to = menuAt < 0 && by < 0 ? 0 : menuAt
    do { to = (to + by + n) % n } while (!menuRows[to])
    menuGate.reset()
    menuAt = to
  }

  OverlayWindow {
    id: menuWindow
    shown: root.menuOpen
    onShownChanged: if (shown) Qt.callLater(function() { keys.forceActiveFocus() })

    MouseArea {
      anchors.fill: parent
      acceptedButtons: Qt.AllButtons
      onPressed: root.closeMenu()
    }

    Item {
      id: keys
      focus: true
      Keys.onPressed: function(event) {
        var row = root.menuRows[root.menuAt]
        event.accepted = true
        if (event.key === Qt.Key_Escape) root.closeMenu()
        else if (event.key === Qt.Key_Down || event.key === Qt.Key_Tab) root.step(1)
        else if (event.key === Qt.Key_Up || event.key === Qt.Key_Backtab) root.step(-1)
        else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) root.choose(row, root.menuSlot)
        else if (event.key >= Qt.Key_1 && event.key <= Qt.Key_5) root.choose({ act: "to" }, event.key - Qt.Key_0)
        else if (row && row.act === "to" && event.key === Qt.Key_Left) root.menuSlot = Math.max(1, root.menuSlot - 1)
        else if (row && row.act === "to" && event.key === Qt.Key_Right) root.menuSlot = Math.min(5, root.menuSlot + 1)
        else event.accepted = false
      }
    }

    Scrap {
      id: card
      readonly property real originX: menuWindow.screen ? menuWindow.screen.x : 0
      readonly property real originY: menuWindow.screen ? menuWindow.screen.y : 0
      floating: true
      restless: false
      shown: root.menuOpen
      tag: root.has("named") ? root.menuName : ""      // its title bar is not beside it
      width: Hud.cw * 36
      height: column.implicitHeight + Hud.ch
      x: Math.round(Math.max(0, Math.min(root.menuPlace.x - originX, menuWindow.width - width)))
      // Opened from the bar it stands on that place, else it hangs from it. Its name lies over its top edge, half a row high.
      y: Math.round(Math.max(Hud.ch / 2 + 1, Math.min(root.menuPlace.y - originY + (root.has("named") ? -height : Hud.ch / 2), menuWindow.height - height)))

      PointerMoveGate { id: menuGate; referenceItem: card }
      MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }

      Column {
        id: column
        y: Hud.ch - 4
        width: parent.width

        Repeater {
          model: root.menuRows

          Item {
            id: entry
            required property int index
            required property var modelData
            readonly property bool line: !modelData
            readonly property bool to: !line && modelData.act === "to"
            readonly property bool lit: root.menuAt === index && !line
            readonly property bool danger: !line && !!modelData.danger
            readonly property color ink: lit && !to ? (danger ? Hud.hotText : Hud.focusText) : Hud.text
            width: column.width
            height: line ? Hud.ch / 2 : Hud.row

            Dashes { visible: entry.line; width: parent.width; y: Hud.ch / 4; seed: entry.index + 3; color: Hud.faint }
            Rectangle { visible: entry.lit && !entry.to; anchors.fill: parent; color: entry.danger ? Hud.hot : Hud.focus }
            Line { visible: entry.lit; x: Hud.cw / 2; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: entry.ink }
            Line {
              visible: !entry.line
              x: Hud.cw * 2
              anchors.verticalCenter: parent.verticalCenter
              label: true
              text: entry.line ? "" : (entry.modelData.mark === undefined ? "" : entry.modelData.mark ? "[x] " : "[ ] ") + strings.t(entry.modelData.text)
              color: entry.to && entry.lit ? Hud.pale : entry.ink
            }
            Line {
              visible: !entry.line && !entry.to
              anchors.right: parent.right
              anchors.rightMargin: Hud.cw
              anchors.verticalCenter: parent.verticalCenter
              text: entry.line ? "" : entry.modelData.key
              color: entry.lit ? entry.ink : Hud.dim
            }

            MouseArea {
              anchors.fill: parent
              enabled: !entry.line && !entry.to
              hoverEnabled: true
              cursorShape: Qt.PointingHandCursor
              onPositionChanged: function(mouse) { if (menuGate.moved(entry, mouse)) root.menuAt = entry.index }
              onClicked: root.choose(entry.modelData, 0)
            }

            Row {
              visible: entry.to
              anchors.right: parent.right
              Repeater {
                model: entry.to ? 5 : 0
                Rectangle {
                  id: slot
                  required property int index
                  readonly property bool pointed: entry.lit && root.menuSlot === index + 1
                  width: Hud.cw * 3
                  height: Hud.row
                  color: pointed ? Hud.focus : "transparent"
                  // Where it is now: boxed like a key.
                  Rectangle { visible: root.menuSpace === slot.index + 1 && !slot.pointed; anchors.fill: parent; anchors.margins: 3; color: "transparent"; border.width: 1; border.color: Hud.dim }
                  Line { x: Hud.cw; anchors.verticalCenter: parent.verticalCenter; text: String(slot.index + 1); color: slot.pointed ? Hud.focusText : Hud.text }
                  MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onPositionChanged: function(mouse) { if (menuGate.moved(slot, mouse)) { root.menuAt = entry.index; root.menuSlot = slot.index + 1 } }
                    onClicked: root.choose(entry.modelData, slot.index + 1)
                  }
                }
              }
            }
          }
        }
      }
    }
  }
}
