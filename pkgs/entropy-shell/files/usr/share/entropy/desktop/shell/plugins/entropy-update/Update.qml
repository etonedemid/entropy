import QtQuick
import Quickshell
import Quickshell.Hyprland
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import qs.Hud
import "../entropy-gpu/kit"
import "Model.js" as Model

// The updater: what is new, the update while it runs, and how it ended. The work is done by entropy-updater, which goes on
// without this window; everything shown comes from its file. Scraps of the log stand over a galaxy that gathers its stars.
Item {
  id: root

  property var shell: null
  property bool closingFromHost: false
  property var service: null               // the bar's own reader, when it is there
  readonly property var reader: service && service.reader ? service.reader : own.item
  readonly property var update: reader ? reader.update : Model.empty()
  readonly property string state_: update.state
  readonly property bool busy: Model.busy(update)
  readonly property bool over: Model.over(update)
  readonly property int fresh: Model.count(update)
  readonly property bool owed: Model.owed(update)
  readonly property var wrong: !busy && !over && state_ !== "looking" ? update.error : null      // of the last look, or what is owed
  readonly property var locale: Qt.locale(Commons.I18n.formatLocale)

  Loader { id: own; active: window.visible && !root.service; sourceComponent: Component { Reader {} } }
  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  function open(payloadJson) {
    service = shell && typeof shell.firstPartyServiceFor === "function" ? shell.firstPartyServiceFor("entropy.system-update") : null
    if (service && !service.reader) service = null
    // Mapping it again brings a window that is behind others to the front.
    if (window.visible) { closingFromHost = true; window.visible = false; closingFromHost = false }
    else { if (back !== "done") back = ""; asked = false; at = -1 }
    window.visible = true
    if (service) service.shown(true)
    zone = "foot"
    light(false)
    if (state_ === "none") Qt.callLater(function() { if (root.state_ === "none") root.tell("look") })
    Qt.callLater(function() { keys.forceActiveFocus() })
  }

  function close() {
    if (service) service.shown(false)
    // Nothing is left to say about an update that ended well.
    if (window.visible && state_ === "done" && !needs && !rows.length) tell("forget")
    closingFromHost = true
    window.visible = false
    closingFromHost = false
  }

  function requestClose() {
    if (shell && typeof shell.hide === "function") shell.hide("entropy.update")
    else close()
  }

  function tell(word, more) { if (reader) reader.tell(word, more) }

  // ---- The words.

  function num(v, decimals) { return Commons.I18n.formatNumber(v, decimals || 0) }
  // Where the terminal's size() changes the unit, this does.
  function amount(bytes, unit) {
    var units = ["kb", "mb", "gb", "tb"], u = unit === undefined ? 0 : unit, v = bytes / Math.pow(1024, u + 1)
    if (unit === undefined) while (v >= 1000 && u < 3) { v /= 1024; u++ }
    return { value: num(v, u > 1 ? 1 : 0), name: strings.t("size." + units[u]), unit: u }
  }
  function size(bytes) { if (!(bytes > 0)) return ""; var a = amount(bytes); return a.value + " " + a.name }
  function when(seconds) {
    if (!(seconds > 0)) return ""
    var d = new Date(seconds * 1000)
    return d.toLocaleString(locale, d.toDateString() === new Date().toDateString() ? "HH:mm" : "d MMMM, HH:mm")
  }
  function said(key, values) { return Model.fill(strings.t(key), values) }

  readonly property var working: Model.working(update)
  readonly property string needs: back === "done" ? "restart" : !update.after ? "" : update.after.restart.length ? "restart" : update.after.login.length ? "login" : ""
  readonly property bool begun: { var s = Model.step(update, "install"); return !!s && s.state !== "waiting" }     // the system itself was touched

  readonly property int undone: update.after ? update.after.trouble.length : 0      // what did not finish
  readonly property string title: back === "busy" ? strings.t("goingBack") : back === "done" ? strings.t("title.back")
    : Model.part(update) ? strings.t("title.again")
    : busy ? said("title.running", [num(Math.floor((reader ? reader.share : 0) * 100))])
    : state_ === "done" ? strings.t(undone ? "title.partly" : "title.done")
    : state_ === "stopped" ? strings.t("title.stopped")
    : state_ === "failed" ? strings.t(begun ? "title.half" : "title.failed")
    : owed ? strings.t("title.half")
    : fresh ? Model.fill(strings.tn("title.new", fresh), [num(fresh)])
    : strings.t(wrong ? "title.unknown" : state_ === "ready" ? "title.current" : state_ === "looking" || reader && reader.telling ? "title.looking" : "title.none")
  readonly property string lead: back === "busy" ? "" : back === "done" ? strings.t("after.restart")
    : state_ === "asking" ? strings.t("asking")
    : busy ? (working ? working.now : "")
    : state_ === "done" ? (needs || !undone ? strings.t("after." + (needs || "none")) : "")
    : over ? "" : wrong ? wrong.text : update.bytes > 0 ? said("download", [size(update.bytes)]) : ""
  readonly property string note: busy ? (state_ === "asking" && working ? working.now : "")
    : back === "done" ? "" : over ? when(update.ended) : wrong && wrong.hint ? wrong.hint : update.checked ? said(update.unreached ? "unreached" : "looked", [when(update.checked)]) : ""
  readonly property bool noteOurs: !busy
  // What stays as it is, in a line of `room` letters.
  function kept(room) {
    var rest = room - said("others", [""]).length
    return !busy && !over && update.others.length && rest > 5 ? [said("others", [Model.wrap(update.others, rest - 2, 1)[0]])] : []
  }

  // ---- What can be picked: a row, or a button at the foot.

  readonly property int cells: window.low ? 59 : 66          // of a row
  readonly property var rows: back === "done" ? [] : state_ === "done" || !over && !busy ? Model.rows(update, cells - 2, strings) : []
  readonly property var picks: { var all = []; rows.forEach(function(r, i) { if (Model.pickable(r)) all.push(i) }); return all }
  property string zone: "foot"
  property int at: -1
  property string button: "close"
  property bool asked: false
  property real changed: 0                 // when the buttons became others
  property string back: ""                 // "busy", "done", or why going back did not work
  readonly property var row: zone === "rows" && at >= 0 && at < rows.length ? rows[at] : null

  readonly property var buttons: {
    if (back === "busy") return ["close"]
    if (back === "done") return ["restart", "close"]
    if (busy) return update.stoppable ? ["stop", "close"] : ["close"]
    if (state_ === "looking") return ["stop", "close"]
    if (state_ === "done") return (needs ? [needs] : rows.length ? ["look"] : []).concat(undone && update.log ? ["log"] : [], update.checkpoint ? ["back"] : [], ["close"])
    if (over) return ["again"].concat(["list"], update.log && update.tail.length ? ["log"] : [], begun && update.checkpoint ? ["back"] : [], ["close"])
    return (fresh || owed ? ["update"] : []).concat(["look"], owed && update.checkpoint ? ["back"] : [], ["close"])
  }
  // What Enter presses. When a screen comes by itself, somebody may be typing: then it is the one that does nothing.
  function light(alone) { button = busy || state_ === "done" || state_ === "looking" || alone && state_ !== "ready" ? "close" : buttons[0] }
  onState_Changed: { changed = Date.now(); zone = "foot"; at = -1; if (back !== "busy") back = ""; list.positionViewAtBeginning(); Qt.callLater(light, true) }
  onOwedChanged: Qt.callLater(light, true)
  onFreshChanged: if (state_ === "ready") { changed = Date.now(); Qt.callLater(light, true) }
  onButtonsChanged: if (buttons.indexOf(button) < 0) light(true)
  onRowsChanged: if (at >= 0 && !Model.pickable(rows[at])) { at = -1; zone = "foot" }

  function openLog(path) { Quickshell.execDetached(["entropy-launch-tui", "--title=" + strings.t("log"), "less", "-R", "+G", "--", path]) }
  function press(id) {
    // The second half of a double click on "update" is not meant for "stop", which stands there then.
    if (buttons.indexOf(id) < 0 || Date.now() - changed < 400) return
    if (id === "close") requestClose()
    else if (id === "update") tell("start")
    else if (id === "again") tell(update.steps.length ? "start" : "look")
    else if (id === "look" || id === "stop") tell(id)
    else if (id === "list") tell("forget")
    else if (id === "log") openLog(update.log)
    else if (id === "restart") Quickshell.execDetached(["entropy-system", "reboot"])
    else if (id === "login") Quickshell.execDetached(["entropy-system", "logout"])
    else if (id === "back") { confirm.selectedIndex = 0; asked = true }
  }

  function goTo(i) {
    if (i < 0 || i >= rows.length) return
    gate.reset()
    zone = "rows"; at = i
    // The heading above the first of a group comes along.
    if (i > 0 && rows[i - 1].kind === "head") list.positionViewAtIndex(i - 1, ListView.Contain)
    // And what is said below a name.
    for (var n = i + 1; n < rows.length && rows[n].kind === "why"; n++) list.positionViewAtIndex(n, ListView.Contain)
    list.positionViewAtIndex(i, ListView.Contain)
  }
  function move(way, by) {
    if (!picks.length) { list.scroll(way * (by || 1)); return }
    var n = picks.indexOf(at)
    if (zone !== "rows") { goTo(n < 0 ? picks[way > 0 ? 0 : picks.length - 1] : at); return }
    goTo(picks[Math.max(0, Math.min(picks.length - 1, n + way * (by || 1)))])
  }
  function side(way, around) {
    var n = buttons.indexOf(button)
    if (zone === "rows") { zone = "foot"; if (around) button = buttons[way > 0 ? 0 : buttons.length - 1]; return }
    if (around && (n + way < 0 || n + way >= buttons.length)) {
      if (picks.length) move(way); else button = buttons[(n + way + buttons.length) % buttons.length]
      return
    }
    button = buttons[Math.max(0, Math.min(buttons.length - 1, n + way))]
  }
  function enter() {
    if (zone === "foot") press(button)
    else if (row && row.kind === "trouble") Model.logged(row.of) ? openLog(Model.LOG) : tell("again", row.of.id)
    else zone = "foot"
  }

  Command {
    id: reverse
    strings: strings
    onFinished: function(key, ok) { root.back = ok ? "done" : Model.why(message); root.light(true) }
  }

  // ---- The window.

  component Press: Rectangle {
    id: press
    required property string modelData
    readonly property bool lit: root.zone === "foot" && root.button === modelData
    readonly property bool danger: modelData === "back"
    implicitWidth: word.implicitWidth + Hud.cw * 4
    implicitHeight: Hud.row
    color: !lit ? Hud.box : danger ? Hud.hot : Hud.focus
    border.width: lit ? 0 : 1
    border.color: Hud.dim
    readonly property color ink: !lit ? Hud.text : danger ? Hud.hotText : Hud.focusText
    Line { visible: press.lit; x: Hud.cw / 2; y: 4; text: ">"; color: press.ink }
    Line { id: word; x: Hud.cw * 2; y: 4; label: true; text: strings.t("do." + (press.modelData === "look" && root.state_ === "none" ? "first" : press.modelData)); color: press.ink }
    MouseArea {
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onPositionChanged: { root.zone = "foot"; root.button = press.modelData }
      onClicked: root.press(press.modelData)
    }
    Accessible.role: Accessible.Button
    Accessible.name: word.text
    Accessible.focused: lit
    Accessible.onPressAction: root.press(modelData)
  }

  FloatingWindow {
    id: window
    visible: false
    title: strings.t("title")
    color: Hud.box
    // A low screen (540 logical pixels on a doubled 1080p one) gets smaller letters in the title and smaller squares.
    readonly property bool low: !!screen && (screen.height < 740 || screen.width < 1160)
    readonly property int edge: low ? Hud.cw : Hud.ch           // above the title and below the buttons
    readonly property int body: edge + Hud.ch * (low ? 3 : 5)   // the first line under the title; all lines stand on whole rows from there
    readonly property int lines: low ? 15 : 23                  // as many as fit above the buttons
    readonly property int foot: implicitHeight - edge - Hud.row
    readonly property int scrapWidth: Hud.cw * (root.cells + 2)

    // One size only, which also makes Hyprland float it.
    implicitWidth: Hud.cw * (low ? 92 : 112)
    implicitHeight: Hud.ch * (low ? 22 : 33)
    minimumSize: Qt.size(implicitWidth, implicitHeight)
    maximumSize: Qt.size(implicitWidth, implicitHeight)

    // On a workspace that is not shown, or put away, nothing may run.
    readonly property bool watched: visible && !Hyprland.toplevels.values.some(function(t) {
      return t.wayland && t.wayland.appId === "org.quickshell" && t.title === window.title && t.workspace && !t.workspace.active
    })

    onVisibleChanged: if (!visible && !root.closingFromHost) root.requestClose()

    Rectangle {
      id: page
      anchors.fill: parent
      color: Hud.box

      Item {
        id: keys
        anchors.fill: parent
        focus: true
        Keys.onPressed: function(event) {
          event.accepted = true
          var k = event.key
          if (confirm.handleKey(event)) return
          if (k === Qt.Key_Escape) root.requestClose()
          else if (k === Qt.Key_Return || k === Qt.Key_Enter || k === Qt.Key_Space) { if (!event.isAutoRepeat) root.enter() }
          else if (k === Qt.Key_Tab || k === Qt.Key_Backtab) root.side(k === Qt.Key_Tab ? 1 : -1, true)
          else if (k === Qt.Key_Right || k === Qt.Key_Left) root.side(k === Qt.Key_Right ? 1 : -1, false)
          else if (k === Qt.Key_Down || k === Qt.Key_Up) root.move(k === Qt.Key_Down ? 1 : -1)
          else if (k === Qt.Key_PageDown || k === Qt.Key_PageUp) root.move(k === Qt.Key_PageDown ? 1 : -1, Math.max(1, Math.floor(list.height / Hud.ch) - 2))
          else if (k === Qt.Key_Home || k === Qt.Key_End) { root.goTo(root.picks.length ? root.picks[k === Qt.Key_Home ? 0 : root.picks.length - 1] : -1); if (k === Qt.Key_Home) list.positionViewAtBeginning() }
          else event.accepted = false
        }

        Gathering {
          id: sky
          anchors.fill: parent
          sq: Math.max(1, Math.round(Hud.ch / 5) - (window.low ? 1 : 0))
          cx: Math.round(window.width * (window.low ? 0.743 : 0.72))
          cy: Math.round(window.height / 2)
          free: Qt.rect(Hud.cw * 2 + window.scrapWidth, Hud.cw * 2, width - window.scrapWidth - Hud.cw * 4, height - Hud.cw * 4)
          live: window.watched
          covers: [ground, beside, listing, steps, words, buttonRow, sorry].filter(function(i) { return i.visible }).map(function(i) { return Qt.rect(i.x, i.y, i.width, i.height) })
          share: root.busy || root.over ? (root.reader ? root.reader.share : 0) : root.update.checked ? 1 : 0
          progress: Model.progress(root.update)
          lit: root.row && root.row.kind === "package" ? root.row.at : -1
          onPointed: function(at) {
            for (var i = 0; i < root.rows.length; i++) if (root.rows[i].kind === "package" && root.rows[i].at === at) { root.goTo(i); return }
          }
          // The last stars still have to fall when the list is already empty.
          readonly property var now: root.update.packages.concat(root.update.aur)
          onNowChanged: if (now.length || root.state_ !== "done") packages = now
        }

        // No dust of the galaxy above the scraps.
        Rectangle { id: ground; visible: listing.visible || steps.visible || words.visible; y: head.y; width: Hud.cw + window.scrapWidth; height: window.body - Hud.cw - y; color: Hud.box }

        // The title, and beside it what it means.
        TitleBox { id: head; x: Hud.cw * 2; y: window.edge; times: window.low ? 2 : 4; text: root.title }
        Rectangle {
          id: beside
          readonly property int room: window.width - x - Hud.cw * 4
          x: head.x + head.width
          y: window.low ? head.y : head.y + head.height - facts.height
          // To the end of a square of the galaxy, and down to the scraps.
          width: sky.x0 + Math.ceil((x + facts.width + Hud.cw * 3 - sky.x0) / sky.sq) * sky.sq - x
          height: window.body - Hud.cw - y
          color: Hud.box
          Column {
            id: facts
            x: Hud.cw * 2
            Line { id: leading; visible: text !== ""; width: Math.min(implicitWidth, beside.room); color: Hud.pale; text: root.lead; wrapMode: root.wrong ? Text.Wrap : Text.NoWrap; maximumLineCount: root.wrong ? 2 : 1 }
            Row {
              id: work
              visible: root.state_ === "looking" || root.back === "busy"
              spacing: Hud.cw
              Status { is: "busy"; visible: window.watched }
              Line { visible: root.fresh > 0 && root.back !== "busy"; label: true; color: Hud.dim; text: strings.t("title.looking") }
            }
            Line { visible: !work.visible && text !== "" && !(window.low && leading.lineCount > 1 && root.rows.length); width: Math.min(implicitWidth, beside.room); label: root.noteOurs; color: Hud.dim; text: root.note }
            Repeater {
              model: root.rows.length ? [] : root.kept(Math.floor(beside.room / Hud.cw))
              Line { required property string modelData; width: Math.min(implicitWidth, beside.room); color: Hud.dim; text: modelData }
            }
          }
        }

        // ---- The list: what is new, or what is left to do.
        Scrap {
          id: listing
          visible: root.rows.length > 0
          x: Hud.cw
          y: window.body - Hud.cw
          width: window.scrapWidth
          // Under the list, after an empty line: the row under the cursor, and how many are below.
          readonly property bool more: root.state_ !== "done" || root.rows.length > window.lines
          readonly property int most: window.lines - (more ? 2 : 0)
          readonly property var wide: Model.columns(root.update, root.cells)
          height: (Math.min(root.rows.length, most) + (more ? 2 : 0)) * Hud.ch + Hud.cw * 2
          seed: 5
          shown: window.visible && visible
          restless: false

          ListView {
            id: list
            x: Hud.cw
            y: Hud.cw
            width: parent.width - Hud.cw * 2
            height: Math.min(root.rows.length, listing.most) * Hud.ch
            clip: true
            interactive: false
            reuseItems: true
            cacheBuffer: Hud.ch * 12
            boundsBehavior: Flickable.StopAtBounds
            model: root.rows
            readonly property int first: Math.round((contentY - originY) / Hud.ch)
            // Whole rows only: a cut letter is no letter.
            function scroll(by) { contentY = originY + Math.max(0, Math.min(root.rows.length - height / Hud.ch, first + by)) * Hud.ch }
            delegate: Rectangle {
              id: entry
              required property var modelData
              required property int index
              readonly property var of: modelData.of || ({})
              readonly property bool on: root.zone === "rows" && root.at === index
              readonly property bool package_: modelData.kind === "package"
              readonly property bool trouble: modelData.kind === "trouble"
              readonly property int then: width - Hud.cw * (9 + listing.wide.to)
              readonly property int now: then - Hud.cw * (2 + listing.wide.from)
              width: ListView.view ? ListView.view.width : 0
              height: Hud.ch
              color: on ? Hud.focus : "transparent"

              Line { visible: entry.modelData.kind === "head"; label: true; color: Hud.hot; text: visible ? "$ " + strings.t("part." + entry.modelData.head) : "" }
              Line { visible: entry.modelData.kind === "head" && root.state_ !== "done"; anchors.right: parent.right; anchors.rightMargin: Hud.cw; color: Hud.dim; text: visible ? root.num(entry.modelData.count) : "" }
              Line { visible: entry.modelData.kind === "words"; x: Hud.cw * 2; width: parent.width - x; color: Hud.pale; text: visible ? entry.modelData.text : "" }

              Line { visible: entry.on; x: Hud.cw / 2; text: ">"; color: Hud.focusText }
              Line { visible: entry.package_; x: Hud.cw * 2; width: Hud.cw * listing.wide.name; color: entry.on ? Hud.focusText : Hud.text; text: entry.of.name || "" }
              Line { visible: entry.package_; x: entry.now; width: Hud.cw * listing.wide.from; label: !entry.of.from; color: entry.on ? Hud.focusText : Hud.dim; text: !entry.package_ ? "" : entry.of.from || strings.t("absent") }
              Line { visible: entry.package_; x: entry.then; width: Hud.cw * listing.wide.to; color: entry.on ? Hud.focusText : Hud.pale; text: entry.of.to || "" }
              Line { visible: entry.package_; anchors.right: parent.right; anchors.rightMargin: Hud.cw; color: entry.on ? Hud.focusText : Hud.dim; text: entry.package_ ? root.size(entry.of.bytes) : "" }

              Line { visible: entry.trouble; x: Hud.cw * 2; width: again.x - x - Hud.cw; color: entry.on ? Hud.focusText : Hud.pale; text: visible ? entry.modelData.text : "" }
              Line { visible: entry.trouble && text !== ""; x: Hud.cw * entry.modelData.column; width: again.x - x - Hud.cw; color: entry.on ? Hud.focusText : Hud.dim; text: entry.trouble ? entry.modelData.command : "" }
              Line { visible: entry.modelData.kind === "why"; x: Hud.cw * (entry.modelData.name ? 2 : 4); width: parent.width - x; color: entry.modelData.name ? Hud.pale : entry.modelData.command ? Hud.dim : Hud.text; text: visible ? entry.modelData.text : "" }
              Line { id: again; visible: entry.trouble; anchors.right: parent.right; anchors.rightMargin: Hud.cw; label: true; color: entry.on ? Hud.focusText : Hud.text; text: visible ? strings.t(Model.logged(entry.of) ? "do.log" : "do.again") : "" }

              Accessible.role: Accessible.ListItem
              Accessible.name: package_ ? of.name + " " + of.from + " " + of.to : trouble ? Model.named(of, strings) + ", " + strings.t(Model.logged(of) ? "do.log" : "do.again") : modelData.text || ""
              Accessible.focused: on
            }
          }
          MouseArea {
            id: pointer
            anchors.fill: list
            hoverEnabled: true
            cursorShape: containsMouse && root.row && root.row.kind === "trouble" ? Qt.PointingHandCursor : Qt.ArrowCursor
            function rowAt(y) { return Model.owner(root.rows, Math.floor((y + list.contentY - list.originY) / Hud.ch)) }
            onPositionChanged: function(mouse) {
              var i = rowAt(mouse.y)
              if (gate.moved(pointer, mouse) && Model.pickable(root.rows[i])) { root.zone = "rows"; root.at = i }
            }
            onClicked: function(mouse) {
              var i = rowAt(mouse.y)
              if (!Model.pickable(root.rows[i])) return
              root.zone = "rows"; root.at = i
              if (root.rows[i].kind === "trouble") root.enter()
            }
            // A notch is three rows, a touchpad's pixels add up.
            WheelHandler {
              property real rest: 0
              acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
              onWheel: function(event) {
                var notches = event.angleDelta.y / 120
                rest -= Math.abs(notches) >= 1 || !event.pixelDelta.y ? notches * 3 : event.pixelDelta.y * Style.touchpadScrollFactor / Hud.ch
                var by = Math.trunc(rest)
                if (!by) return
                rest -= by
                list.scroll(by)
                // The cursor goes with the pointer, to the next row that can be picked.
                gate.reset()
                var i = pointer.rowAt(pointer.mouseY)
                for (var n = 0; n < 4; n++) for (var k = -1; k < 2; k += 2) if (Model.pickable(root.rows[i + k * n])) { root.zone = "rows"; root.at = i + k * n; return }
              }
            }
          }
          PointerMoveGate { id: gate; referenceItem: list }

          // The row under the cursor in full, since names and versions are cut above.
          Line {
            visible: listing.more
            x: Hud.cw
            y: parent.height - Hud.cw - Hud.ch
            width: below.x - x - Hud.cw
            readonly property var of: root.row && root.row.kind === "package" ? root.row.of : null
            color: of ? Hud.text : Hud.dim
            text: of ? (of.repository ? of.repository + "/" : "") + of.name + "  " + (of.from ? of.from + " > " : "") + of.to : root.kept(Math.floor(width / Hud.cw)).join("")
          }
          Line {
            id: below
            readonly property int rest: { var end = list.first + listing.most; return root.rows.length > end ? root.rows.reduce(function(n, r, i) { return n + (i >= end && r.kind !== "gap" && r.kind !== "head" && r.kind !== "why" ? 1 : 0) }, 0) : 0 }
            visible: listing.more
            anchors.right: parent.right
            anchors.rightMargin: Hud.cw * 2
            y: parent.height - Hud.cw - Hud.ch
            color: Hud.dim
            text: rest ? "+" + root.num(rest) : ""
          }
        }

        // ---- The log: a line for each step, and what the programs say.
        Scrap {
          id: steps
          // None when the password was not given, and on a low screen only the one that failed.
          readonly property var lines: root.busy ? root.update.steps
            : window.low || !root.update.steps.some(function(s) { return s.state === "ok" }) ? root.update.steps.filter(function(s) { return s.state === "failed" }) : root.update.steps
          visible: (root.busy || root.over && root.state_ !== "done" && root.back !== "done") && lines.length > 0
          x: Hud.cw
          y: window.body - Hud.cw
          width: window.scrapWidth
          height: lines.length * Hud.ch + Hud.cw * 2
          seed: 7
          shown: window.visible && visible
          restless: false

          Column {
            x: Hud.cw
            y: Hud.cw
            width: parent.width - Hud.cw * 2
            Repeater {
              model: steps.lines.length
              Item {
                id: step
                required property int index
                readonly property var of: steps.lines[index] || ({ id: "look", state: "waiting", at: 0, of: 0, unit: "" })
                readonly property bool busy: of.state === "busy"
                width: parent.width
                height: Hud.ch
                readonly property bool stopped: root.state_ === "stopped" && !!root.update.error && root.update.error.step === of.id
                Status { visible: !step.stopped && step.of.state !== "waiting" && (!step.busy || window.watched); is: step.of.state === "skipped" ? "skip" : step.of.state }
                Line { visible: step.stopped; text: "[ STOP ]"; color: Hud.pale }
                Line {
                  x: Hud.cw * 9
                  width: Hud.cw * 22
                  label: true
                  color: step.busy || step.stopped || step.of.state === "failed" ? Hud.pale : step.of.state === "ok" ? Hud.text : Hud.dim
                  text: strings.t("step." + step.of.id)
                }
                Meter { id: meter; visible: step.busy && step.of.of > 0; x: Hud.cw * 32; cells: window.low ? 8 : 12; value: step.of.of > 0 ? step.of.at / step.of.of : 0 }
                Line {
                  x: meter.visible ? meter.x + meter.width + Hud.cw : Hud.cw * 32
                  width: parent.width - x
                  color: step.busy ? Hud.pale : Hud.dim
                  text: {
                    var s = step.of
                    if (s.id === "mark") return root.update.checkpoint
                    if (!(s.of > 0) || s.state === "waiting" || s.state === "skipped") return ""
                    if (s.unit === "bytes") {
                      var all = root.amount(s.of)
                      return s.state === "ok" ? all.value + " " + all.name : root.said("of", [root.amount(s.at, all.unit).value, all.value]) + " " + all.name
                    }
                    return s.state === "ok" ? root.num(s.of) : root.said("of", [root.num(s.at), root.num(s.of)])
                  }
                }
              }
            }
          }
        }

        Scrap {
          id: words
          readonly property var error: root.over && root.state_ !== "done" && root.back !== "done" ? root.update.error : null
          visible: (root.busy || !!error) && (error || root.update.tail.length > 0)
          x: Hud.cw
          y: steps.visible ? steps.y + steps.height : window.body - Hud.cw
          width: window.scrapWidth
          readonly property int room: window.lines - (y + Hud.cw - window.body) / Hud.ch - (error ? why.height / Hud.ch + 1 : 0) - 1     // for lines of the log
          readonly property var tail: { var all = Model.fold(root.update.tail, root.cells - 1); return all.slice(Math.max(0, all.length - Math.max(0, room))) }
          height: (error ? why.height + (tail.length ? Hud.ch : 0) : 0) + (tail.length ? Hud.ch * (1 + tail.length) : 0) + Hud.cw * 2
          seed: 9
          shown: window.visible && visible
          restless: false

          Column {
            id: why
            x: Hud.cw
            y: Hud.cw
            width: parent.width - Hud.cw * 3
            visible: !!words.error
            Line { width: parent.width; visible: text !== ""; color: Hud.pale; text: words.error ? words.error.text : ""; wrapMode: Text.Wrap; maximumLineCount: 4 }
            Line { width: parent.width; visible: text !== ""; color: Hud.text; text: words.error ? words.error.hint : ""; wrapMode: Text.Wrap; maximumLineCount: 3 }
          }
          Column {
            visible: words.tail.length > 0
            x: Hud.cw
            y: Hud.cw + (words.error ? why.height + Hud.ch : 0)
            width: parent.width - Hud.cw * 2
            Item {
              width: parent.width
              height: Hud.ch
              Line { id: logName; label: true; color: Hud.hot; text: "$ " + strings.t("log") }
              Line { anchors.right: parent.right; anchors.rightMargin: Hud.cw; width: Math.min(implicitWidth, parent.width - logName.width - Hud.cw * 3); color: Hud.dim; text: root.update.log }
            }
            Repeater {
              model: words.tail.length
              Line { required property int index; width: parent.width; color: Hud.dim; text: words.tail[index] || "" }
            }
          }
        }

        // ---- The foot.
        Row {
          id: buttonRow
          x: Hud.cw * 2
          y: window.foot
          spacing: Hud.cw * 2
          Repeater { model: root.buttons; Press {} }
        }
        Rectangle {
          id: sorry
          visible: refusal.text !== ""
          x: buttonRow.x + buttonRow.width + Hud.cw
          y: window.foot + 4 + Hud.ch - height
          width: refusal.width + Hud.cw * 2
          height: refusal.height
          color: Hud.box
          Line {
            id: refusal
            x: Hud.cw
            width: Math.min(implicitWidth, window.width - parent.x - Hud.cw * 3)
            wrapMode: Text.Wrap
            maximumLineCount: 2
            color: Hud.pale
            text: root.back === "busy" ? "" : root.back !== "" && root.back !== "done" ? root.back
              : !root.reader || root.reader.said === "" ? "" : root.reader.said === "?" ? strings.t("silent") : root.reader.said
          }
        }

        ConfirmDialog {
          id: confirm
          anchors.fill: parent
          z: 10
          opened: root.asked && root.update.checkpoint !== ""
          message: strings.t("ask.back")
          confirmText: strings.t("ask.yes")
          onCanceled: root.asked = false
          onConfirmed: {
            root.asked = false
            root.back = "busy"
            reverse.run("system", ["reverse", "system", root.update.checkpoint, "--yes", "--json"], 0)
          }
        }
      }
    }
  }
}
