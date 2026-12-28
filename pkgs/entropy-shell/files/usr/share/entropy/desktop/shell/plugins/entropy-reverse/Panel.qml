import QtQuick
import QtQuick.Controls
import Quickshell
import Quickshell.Io
import qs.Ui
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import "../entropy-gpu/kit"
import "Model.js" as Model

// Go back in time: the checkpoints as a log on the left, what changed since the
// chosen one on the right, and the way back. Everything is read from
// `entropy reverse` when the popup opens.
Panel {
  id: root
  moduleName: "entropy.reverse"
  ipcTarget: "entropy.reverse"

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  readonly property string home: Quickshell.env("HOME") || ""

  property var listing: null          // Model.list, once read
  property var rows: []             // the timeline, day headings included
  property string selected: ""      // checkpoint id
  property var found: ({})          // what changed, by checkpoint id, or {error}
  property var asked: null          // the restore waiting for a yes: {key, point}
  property string note: ""          // how the last action went
  property bool noteFailed: false
  property var undoArgs: null       // what takes the last going back back
  readonly property bool undoable: undoArgs !== null
  property string hereDir: ""       // the focused terminal's folder, for a mark

  readonly property var points: listing ? listing.points : []
  readonly property var point: {
    for (var i = 0; i < points.length; i++) if (points[i].id === selected) return points[i]
    return null
  }
  readonly property var diff: point ? (found[point.id] || null) : null
  readonly property var locale: Qt.locale(Commons.I18n.formatLocale)

  function num(value, decimals) { return Commons.I18n.formatNumber(value, decimals || 0) }

  function tilde(path) {
    return home && (path === home || path.indexOf(home + "/") === 0) ? "~" + path.slice(home.length) : path
  }

  function dayName(day) {
    var today = new Date()
    today.setHours(0, 0, 0, 0)
    var yesterday = new Date(today)
    yesterday.setDate(yesterday.getDate() - 1)
    if (day === today.getTime()) return strings.t("today")
    if (day === yesterday.getTime()) return strings.t("yesterday")
    var date = new Date(day)
    return date.toLocaleDateString(locale, date.getFullYear() === today.getFullYear() ? "dddd d MMMM" : "d MMMM yyyy")
  }

  function clock(time) { return new Date(time * 1000).toLocaleTimeString(locale, "HH:mm") }
  function moment(p) { return strings.t("at").arg(dayName(Model.day(p.time))).arg(clock(p.time)) }

  function projectName(p) {
    if (p.system) return strings.t("system")
    if (!p.path || p.path === home) return strings.t("home")
    return p.path.replace(/\/+$/, "").split("/").pop()
  }

  function place(p) {
    if (p.path && p.path !== home) return tilde(p.path)
    return strings.t(p.system ? "wholeSystem" : "wholeHome")
  }

  // ---- Reading.

  Command {
    id: lister
    strings: strings
    onFinished: function(key, ok) {
      var next = ok ? Model.list(output) : null
      if (!next) {
        // Say why, rather than leave an old list looking current.
        root.listing = null
        root.rows = []
        root.selected = ""
        if (ok) { failed = true; message = strings.t("badList") }
        return
      }
      root.listing = next
      root.rows = Model.rows(next.points)
      root.found = ({})
      if (!root.point) root.selected = next.points.length ? next.points[0].id : ""
      settle.restart()
    }
  }

  function reload() { lister.run("list", ["reverse", "list", "--json"], 60) }

  // What changed, for the checkpoint the selection has come to rest on.
  Timer {
    id: settle
    interval: 200
    onTriggered: root.compare()
  }

  function compare() {
    if (!opened || differ.running) return
    var next = point && !found[point.id] ? point : nextToCount()
    if (!next) return
    var args = ["reverse", "changes", next.id]
    // Its own folder, when it has one: that is what going back would touch.
    if (!next.system && next.path) args.push(next.path)
    began = Date.now()
    differ.run(next.id, args.concat(["--json"]), 180)
  }

  // A row on screen that has a folder of its own, which is quick to compare. One
  // slow answer and the rest wait until someone chooses them.
  property var onScreen: []
  property real began: 0
  property bool slow: false

  function nextToCount() {
    if (slow) return null
    for (var i = 0; i < onScreen.length; i++) {
      var p = onScreen[i]
      if (!found[p.id] && !p.system && p.path && p.path !== home && p.path !== "/home") return p
    }
    return null
  }

  Command {
    id: differ
    strings: strings
    onFinished: function(key, ok) {
      if (Date.now() - root.began > 4000) root.slow = true
      var result = ok ? Model.changes(output) : null
      var next = Object.assign({}, root.found)
      next[key] = result || { error: ok ? strings.t("badChanges") : message }
      root.found = next
      root.compare()   // the selection may have moved on meanwhile
    }
  }

  onSelectedChanged: settle.restart()

  Process {
    id: here
    command: ["entropy-cmd-terminal-cwd"]
    stdout: StdioCollector { waitForEnd: true; onStreamFinished: root.hereDir = text.trim() }
  }

  // ---- Acting.

  Command {
    id: action
    strings: strings
    onFinished: function(key, ok) {
      root.noteFailed = !ok
      root.note = root.outcome(key, ok, output, message)
      root.undoArgs = root.undoFor(key, ok, Model.json(output))
      if (!root.opened && !ok && root.note !== "")
        Quickshell.execDetached(["entropy-notification-send", "-u", "critical", strings.t("failedTitle"),
                                 root.note.replace(/[<>&]/g, " ")])
      root.reload()
      root.keepCursor()
    }
  }

  // A folder goes back to the checkpoint made just before, by name: plain
  // `undo` would rather cancel a system restore that waits for a restart.
  function undoFor(key, ok, result) {
    if (key === "system") return ok ? ["reverse", "undo", "--yes", "--json"] : null
    // Offered after a partial failure too: what did move can move back.
    if (key !== "back" || !result || result.done !== true || !result.undo || !result.path) return null
    return ["reverse", "folder", String(result.path), "--to", String(result.undo), "--yes", "--json"]
  }

  function outcome(key, ok, output, words) {
    if (key === "mark")
      return !ok ? words : hereProject ? strings.t("markedFor").arg(tilde(hereProject)) : strings.t("marked")
    var result = Model.json(output)
    if (result && Array.isArray(result.failed) && result.failed.length)
      return strings.t("doneFailed").arg(num(result.failed.length))
        .arg(Model.clean(tilde(String(result.failed[0].path))) + ", " + Model.clean(String(result.failed[0].why)))
    if (!ok) return words
    if (result && result.restart) return strings.t("doneSystem")
    if (result && result.done === false) return strings.t("doneSame")
    if (result && result.done === true)
      return strings.t("doneFiles").arg(num(result.changed)).arg(num(result.deleted)).arg(num(result.added))
    return words || strings.t("doneUndo")
  }

  readonly property string hereProject: hereDir && hereDir !== home && hereDir !== "/" ? hereDir : ""

  function start(key, args, seconds) {
    if (action.running) return
    note = ""
    noteFailed = false
    undoArgs = null
    action.run(key, args, seconds)
  }

  function mark() {
    var args = ["reverse", "mark", strings.t("markReason")]
    if (hereProject) args.push("--path", hereProject)
    start("mark", args, 150)
  }

  function undo() { if (undoArgs) start("undo", undoArgs, 0) }

  function confirmed() {
    var ask = asked
    asked = null
    if (!ask) return
    if (ask.key === "system") start("system", ["reverse", "system", ask.point.id, "--yes", "--json"], 0)
    else start("back", ["reverse", "folder", ask.point.path, "--to", ask.point.id, "--yes", "--json"], 0)
  }

  // What can be done with the chosen checkpoint. A whole home only goes back
  // from a terminal, which can ask twice.
  readonly property var choices: {
    if (!point) return []
    if (point.system) return ["system"]
    return point.path && point.path !== home && point.path !== "/home" ? ["back"] : ["terminal"]
  }

  function choose(key) {
    if (key === "undo") { undo(); return }
    if (action.running || choices.indexOf(key) < 0) return
    if (key === "terminal") {
      Quickshell.execDetached(["entropy-launch-tui", "entropy", "reverse"])
      close()
    } else {
      asked = { key: key, point: point }
    }
  }

  // ---- The keyboard: "mark" above, "list" on the left, or a button's name.

  property string cursor: "list"
  readonly property var buttons: choices.concat(undoable ? ["undo"] : [])

  function keepCursor() {
    if (cursor !== "list" && cursor !== "mark" && buttons.indexOf(cursor) < 0) cursor = "list"
  }
  onButtonsChanged: keepCursor()

  function step(dy) {
    var at = -1
    for (var i = 0; i < points.length; i++) if (points[i].id === selected) at = i
    if (at + dy < 0) { cursor = "mark"; return }
    if (points.length) selected = points[Math.min(points.length - 1, at + dy)].id
  }

  function move(dx, dy) {
    var at = buttons.indexOf(cursor)
    if (cursor === "mark") {
      if (dy > 0) cursor = "list"
    } else if (cursor === "list") {
      if (dy) step(dy)
      else if (dx > 0 && buttons.length) cursor = buttons[0]
    } else if (dx) {
      cursor = at + dx < 0 ? "list" : buttons[Math.min(buttons.length - 1, at + dx)]
    } else if (cursor === "undo" && dy < 0) {
      cursor = choices.length ? choices[0] : "list"
    } else {
      scrollFiles(dy)
    }
  }

  signal scrollFiles(int dy)

  function activate() {
    if (cursor === "mark") mark()
    else if (cursor === "list") { if (buttons.length) cursor = buttons[0] }
    else choose(cursor)
  }

  onOpenedChanged: {
    if (opened) {
      cursor = "list"
      asked = null
      selected = ""
      found = ({})
      onScreen = []
      slow = false
      here.running = true
      reload()
    } else {
      settle.stop()
      if (!action.running) { note = ""; noteFailed = false; undoArgs = null }
    }
  }

  // ---- The bar.

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: "\u{f045f}"
    active: action.running
    activeColor: Hud.hot
    tooltipText: strings.t("tooltip")
    onPressed: root.toggle()
    Accessible.role: Accessible.Button
    Accessible.name: strings.t("tooltip")
    Accessible.onPressAction: root.toggle()
  }

  // ---- The popup.

  component ActionButton: Button {
    required property string key
    hasCursor: root.cursor === key
    bordered: true
    foreground: Hud.text
    enabled: !action.running
    onHovered: function(on) { if (on) root.cursor = key }
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.focused: hasCursor
    Accessible.onPressAction: clicked()
  }

  // "[***   ] reading checkpoints"
  component Waiting: Row {
    property alias text: words.text
    spacing: Hud.cw
    Status { visible: root.opened }
    Line { id: words; label: true; color: Hud.pale }
    Accessible.role: Accessible.StaticText
    Accessible.name: text
  }

  KeyboardPanel {
    id: panel
    anchorItem: button
    owner: root
    bar: root.bar
    open: root.opened
    // A system restore may ask for the password in a window of its own.
    yielding: action.running && (action.key === "system" || action.key === "undo")
    focusTarget: panel.loadedContent
    contentWidth: panel.fittedContentWidth(Hud.cw * 84 + panel.padding * 2)
    contentHeight: panel.fittedContentHeight(Hud.row * (root.points.length ? 22 : 7))

    content: FocusScope {
      PanelKeyCatcher {
        id: catcher
        anchors.fill: parent
        focus: true
        blocked: root.asked !== null
        onMoveRequested: function(dx, dy) { root.move(dx, dy) }
        onActivateRequested: root.activate()
        onCloseRequested: root.close()
        onTabRequested: function(direction) { root.switchPanel(direction) }
        onTextKey: function(text) { if (text === "r") root.reload() }

        PanelHero {
          id: hero
          title: strings.t("title")
          meta: root.points.length ? strings.tn("count", root.points.length).arg(root.num(root.points.length)) : ""
          iconComponent: Component { Line { text: "\u{f045f}"; font.pixelSize: Hud.ch * 2 } }
          trailingControl: Component {
            ActionButton {
              key: "mark"
              text: action.key === "mark" ? strings.t("marking") : strings.t("mark")
              tooltipText: root.hereProject ? root.tilde(root.hereProject) : ""
              onClicked: root.mark()
            }
          }
        }

        PanelSeparator { id: rule; anchors.top: hero.bottom; anchors.topMargin: Hud.cw }

        // Bottom up: keys, the room the checkpoints take, how the last action
        // went, and between those and the header the two panes.
        Row {
          id: keyCaps
          anchors.bottom: parent.bottom
          spacing: Hud.cw * 2
          KeyCap {
            visible: root.points.length > 0
            key: strings.t("keyEnter")
            does: strings.t(root.cursor === "list" ? "doChoose" : root.cursor === "mark" ? "doMark" : root.cursor === "undo" ? "doUndo" : "doBack")
            onClicked: root.activate()
          }
          KeyCap { key: "r"; does: strings.t("reload"); onClicked: root.reload() }
          KeyCap { key: strings.t("keyEsc"); does: strings.t("close"); onClicked: root.close() }
        }

        Item {
          id: room
          anchors.bottom: keyCaps.top
          anchors.bottomMargin: Hud.cw / 2
          width: parent.width
          height: visible ? Hud.row : 0
          visible: root.listing !== null && root.points.length > 0
          Line { id: usedLabel; anchors.verticalCenter: parent.verticalCenter; label: true; color: Hud.dim; text: strings.t("homeUse") }
          Meter {
            id: usedMeter
            x: usedLabel.implicitWidth + Hud.cw
            anchors.verticalCenter: parent.verticalCenter
            cells: 10
            value: root.listing && root.listing.homeLimit ? root.listing.used / root.listing.homeLimit : 0
          }
          Line {
            id: usedText
            x: usedMeter.x + usedMeter.width + Hud.cw
            anchors.verticalCenter: parent.verticalCenter
            color: Hud.pale
            text: root.listing ? strings.t("usage").arg(root.num(root.listing.used, 1)).arg(root.num(root.listing.homeLimit)) : ""
          }
          Line {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            label: true
            color: Hud.dim
            text: root.listing ? strings.tn("kept", root.listing.systemCount).arg(root.num(root.listing.systemCount)) : ""
          }
        }

        Item {
          id: status
          anchors.bottom: room.top
          anchors.bottomMargin: visible ? Hud.cw / 2 : 0
          width: parent.width
          visible: action.running || root.note !== ""
          height: visible ? Math.max(Hud.row + Hud.cw, said.implicitHeight + Hud.cw) : 0

          Waiting {
            visible: action.running
            anchors.verticalCenter: parent.verticalCenter
            text: strings.t(action.key === "mark" ? "marking" : action.key === "undo" ? "undoing" : "working")
          }
          Status {
            visible: !action.running && root.note !== ""
            anchors.verticalCenter: parent.verticalCenter
            is: root.noteFailed ? "failed" : "ok"
          }
          Line {
            id: said
            visible: !action.running
            x: Hud.cw * 9
            width: parent.width - x - (undoButton.visible ? undoButton.width + Hud.cw : 0)
            anchors.verticalCenter: parent.verticalCenter
            text: root.note
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            maximumLineCount: 3
            color: Hud.pale
            Accessible.role: root.noteFailed ? Accessible.AlertMessage : Accessible.StaticText
            Accessible.name: text
          }
          ActionButton {
            id: undoButton
            key: "undo"
            visible: root.undoable && !action.running
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: strings.t("undo")
            onClicked: root.choose(key)
          }
        }

        Item {
          id: body
          anchors.top: rule.bottom
          anchors.topMargin: Hud.cw
          anchors.bottom: status.top
          anchors.bottomMargin: Hud.cw
          width: parent.width

          // No list yet: reading it, or why it could not be read; or an empty one.
          Column {
            width: parent.width
            spacing: Hud.cw
            visible: root.points.length === 0

            Waiting { visible: lister.running; text: strings.t("loading") }
            Item {
              visible: lister.failed
              width: parent.width
              implicitHeight: why.implicitHeight
              Status { is: "failed" }
              Line {
                id: why
                x: Hud.cw * 9
                width: parent.width - x
                text: lister.message
                color: Hud.pale
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
              }
            }
            ActionButton {
              key: "retry"
              visible: lister.failed
              text: strings.t("retry")
              onClicked: root.reload()
            }
            Line {
              visible: root.listing !== null && !lister.running && !lister.failed
              label: true
              text: strings.t("empty")
              color: Hud.pale
            }
          }

          // ---- The log.
          Item {
            id: log
            width: Hud.cw * 41
            height: parent.height
            visible: root.points.length > 0

            Item {
              id: logHead
              width: parent.width
              height: Hud.row
              PanelSectionHeader { anchors.verticalCenter: parent.verticalCenter; text: strings.t("checkpoints") }
              Line { anchors.right: parent.right; anchors.rightMargin: Hud.cw; anchors.verticalCenter: parent.verticalCenter; label: true; color: Hud.dim; text: strings.t("filesColumn") }
            }

            ListView {
              id: timeline
              anchors.top: logHead.bottom
              width: parent.width
              // Whole rows only; the line under them says how many are left.
              height: Math.max(0, Math.floor((log.height - logHead.height - Hud.ch) / Hud.row)) * Hud.row
              clip: true
              boundsBehavior: Flickable.StopAtBounds
              snapMode: ListView.SnapToItem
              pixelAligned: true
              model: root.rows

              function show() {
                for (var i = 0; i < root.rows.length; i++) {
                  var p = root.rows[i].point
                  if (!p || p.id !== root.selected) continue
                  if (i > 0 && !root.rows[i - 1].point) positionViewAtIndex(i - 1, ListView.Contain)
                  positionViewAtIndex(i, ListView.Contain)
                }
                look()
              }
              function look() {
                var first = Math.max(0, Math.round((contentY - originY) / Hud.row)), seen = []
                for (var i = first; i < Math.min(root.rows.length, first + height / Hud.row); i++)
                  if (root.rows[i].point) seen.push(root.rows[i].point)
                root.onScreen = seen
                settle.restart()
              }
              onMovementEnded: look()
              Connections {
                target: root
                function onSelectedChanged() { timeline.show() }
                function onRowsChanged() { Qt.callLater(timeline.show) }
              }

              delegate: Rectangle {
                id: entry
                required property var modelData
                readonly property var p: modelData.point
                readonly property bool chosen: p !== null && p.id === root.selected
                readonly property bool lit: chosen && root.cursor === "list"
                readonly property color ink: lit ? Hud.focusText : Hud.text
                readonly property var counted: p !== null ? root.found[p.id] : undefined

                width: timeline.width
                height: Hud.row
                color: lit ? Hud.focus : chosen ? Hud.well : "transparent"

                Accessible.role: p ? Accessible.ListItem : Accessible.Heading
                Accessible.name: p ? [root.moment(p), strings.t("kind." + p.kind), root.projectName(p)].join(", ") : root.dayName(modelData.day)
                Accessible.selected: chosen
                Accessible.onPressAction: if (p) root.selected = p.id

                Line {
                  visible: !entry.p
                  anchors.verticalCenter: parent.verticalCenter
                  x: Hud.cw * 2
                  label: true
                  color: Hud.dim
                  text: entry.p ? "" : root.dayName(entry.modelData.day)
                }
                Item {
                  visible: entry.p !== null
                  anchors.fill: parent
                  Line { visible: entry.chosen; x: Hud.cw / 2; anchors.verticalCenter: parent.verticalCenter; text: ">"; color: entry.ink }
                  Line { x: Hud.cw * 2; anchors.verticalCenter: parent.verticalCenter; text: entry.p ? root.clock(entry.p.time) : ""; color: entry.lit ? entry.ink : Hud.pale }
                  Line {
                    x: Hud.cw * 8
                    width: Hud.cw * 7
                    anchors.verticalCenter: parent.verticalCenter
                    label: true
                    text: entry.p ? strings.t("kind." + entry.p.kind) : ""
                    color: entry.lit ? entry.ink : Hud.dim
                  }
                  Line {
                    x: Hud.cw * 16
                    width: entry.width - x - Hud.cw * 7
                    anchors.verticalCenter: parent.verticalCenter
                    label: entry.p !== null && (entry.p.system || !entry.p.path || entry.p.path === root.home)
                    text: entry.p ? root.projectName(entry.p) : ""
                    color: entry.ink
                  }
                  Line {
                    anchors.right: parent.right
                    anchors.rightMargin: Hud.cw
                    anchors.verticalCenter: parent.verticalCenter
                    text: entry.counted && !entry.counted.error ? root.num(entry.counted.total) + (entry.counted.partial ? "+" : "") : ""
                    color: entry.lit ? entry.ink : Hud.pale
                  }
                }

                MouseArea {
                  anchors.fill: parent
                  enabled: entry.p !== null
                  hoverEnabled: true
                  cursorShape: Qt.PointingHandCursor
                  onClicked: { root.selected = entry.p.id; root.cursor = "list" }
                }
              }
            }

            // How many more are under the last row.
            Line {
              readonly property int under: {
                var from = Math.round((timeline.contentY - timeline.originY + timeline.height) / Hud.row), n = 0
                for (var i = from; i < root.rows.length; i++) if (root.rows[i].point) n++
                return n
              }
              visible: under > 0
              anchors.top: timeline.bottom
              anchors.right: parent.right
              anchors.rightMargin: Hud.cw
              color: Hud.dim
              text: "+" + under
            }
          }

          // ---- The chosen checkpoint.
          Item {
            visible: root.point !== null
            anchors.left: log.right
            anchors.leftMargin: Hud.cw * 3
            anchors.right: parent.right
            height: parent.height

            Column {
              id: about
              width: parent.width

              Item {
                width: parent.width
                height: Hud.row
                PanelSectionHeader { anchors.verticalCenter: parent.verticalCenter; text: root.point ? root.moment(root.point) : "" }
              }
              Line {
                width: parent.width
                text: root.point ? root.point.reason : ""
                color: Hud.pale
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                maximumLineCount: 2
              }
              Line {
                width: parent.width
                text: root.point ? root.place(root.point) : ""
                label: root.point !== null && (!root.point.path || root.point.path === root.home)
                color: Hud.dim
                elide: Text.ElideMiddle
              }
              Line { visible: root.point !== null && root.point.pinned; label: true; text: strings.t("pinned"); color: Hud.dim }
              Item { width: 1; height: Hud.cw }
              Item {
                width: parent.width
                height: Hud.row
                PanelSectionHeader { anchors.verticalCenter: parent.verticalCenter; text: strings.t("changed") }
                Line {
                  anchors.right: parent.right
                  anchors.verticalCenter: parent.verticalCenter
                  label: true
                  color: Hud.dim
                  text: root.diff && !root.diff.error && root.diff.total
                    ? strings.tn("files", root.diff.total).arg(root.num(root.diff.total)) : ""
                }
              }
            }

            Item {
              id: changes
              anchors.top: about.bottom
              anchors.bottom: choiceRow.top
              anchors.bottomMargin: Hud.cw
              width: parent.width

              Waiting { visible: root.point !== null && !root.diff; text: strings.t("comparing") }
              Line {
                width: parent.width
                visible: root.diff !== null && (!!root.diff.error || root.diff.total === 0)
                label: !root.diff || !root.diff.error
                text: !root.diff ? "" : root.diff.error || (strings.t("same") + (root.diff.partial ? " " + strings.t("partial") : ""))
                color: root.diff && root.diff.error ? Hud.pale : Hud.dim
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
              }

              ListView {
                id: files
                width: parent.width
                height: Math.max(0, Math.floor((changes.height - Hud.ch) / (Hud.ch + 2))) * (Hud.ch + 2)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                snapMode: ListView.SnapToItem
                pixelAligned: true
                model: root.diff && !root.diff.error ? root.diff.files : []

                Connections {
                  target: root
                  function onScrollFiles(dy) {
                    var end = Math.max(files.originY, files.originY + files.contentHeight - files.height)
                    files.contentY = Math.max(files.originY, Math.min(end, files.contentY + dy * (Hud.ch + 2) * 4))
                  }
                }

                delegate: Item {
                  required property var modelData
                  readonly property string name: {
                    var base = root.point && root.point.path ? root.point.path.replace(/\/+$/, "") + "/" : ""
                    return Model.clean(base && modelData.path.indexOf(base) === 0
                      ? modelData.path.slice(base.length) : root.tilde(modelData.path), 500)
                  }
                  width: files.width
                  height: Hud.ch + 2
                  Accessible.role: Accessible.ListItem
                  Accessible.name: name + ", " + strings.t("file." + modelData.kind)

                  Line {
                    text: modelData.kind === "added" ? "+" : modelData.kind === "deleted" ? "-" : "~"
                    color: modelData.kind === "deleted" ? Hud.bad : modelData.kind === "added" ? Hud.pale : Hud.dim
                  }
                  Line {
                    x: Hud.cw * 2
                    width: parent.width - x
                    text: parent.name
                    elide: Text.ElideMiddle
                  }
                }
              }

              // What the list holds back: rows below, and what was not listed at all.
              Line {
                anchors.top: files.bottom
                width: parent.width
                label: true
                color: Hud.dim
                readonly property int rest: root.diff && !root.diff.error ? root.diff.total - root.diff.files.length : 0
                text: [files.count && files.contentY - files.originY < files.contentHeight - files.height - 1
                         ? "+" + Math.ceil((files.contentHeight - files.height - files.contentY + files.originY) / (Hud.ch + 2)) : "",
                       rest > 0 ? strings.t("more").arg(root.num(rest)) : "",
                       root.diff && root.diff.partial && root.diff.total ? strings.t("partial") : ""].filter(Boolean).join("  ")
              }
            }

            Row {
              id: choiceRow
              anchors.bottom: parent.bottom
              spacing: Hud.cw

              Repeater {
                model: root.choices

                ActionButton {
                  required property string modelData
                  key: modelData
                  text: strings.t(modelData === "system" ? "takeSystem" : modelData === "back" ? "takeFolder" : "terminal")
                  onClicked: root.choose(key)
                }
              }
            }
          }
        }
      }

      ConfirmDialog {
        id: dialog
        anchors.fill: parent
        opened: root.asked !== null
        cancelText: strings.t("cancel")
        confirmText: strings.t("confirm")
        message: !root.asked ? "" : root.asked.key === "system"
          ? strings.t("confirmSystem").arg(root.moment(root.asked.point))
          : strings.t("confirmFolder").arg(root.tilde(root.asked.point.path)).arg(root.moment(root.asked.point))
        onCanceled: root.asked = null
        onConfirmed: root.confirmed()
        // Starts on Cancel, and takes the keys while it is up.
        onOpenedChanged: {
          if (opened) { selectedIndex = 0; forceActiveFocus() }
          else catcher.forceActiveFocus()
        }
        Keys.onPressed: function(event) {
          if (event.key === Qt.Key_Space) {
            if (selectedIndex === 0) canceled()
            else confirmed()
            event.accepted = true
          } else {
            event.accepted = handleKey(event)
          }
        }
        Accessible.role: Accessible.Dialog
        Accessible.name: message
      }
    }
  }
}
